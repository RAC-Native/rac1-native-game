// The movie hardware stand-in on the Wii U: the engine's rac/ps2/movie_hw.cpp in its built-in decoder's form (PSS demux, MPEG-2 pictures by
// mpeg2_dec, SPU2 ADPCM sound; see movie_hw.h), compiled in its place (ports/wiiu/game/CMakeLists.txt). The pictures and the samples are the
// same; what differs is what lies in memory while a movie plays. The engine's keeps the whole movie: one block as large as its file (up to
// 50 MB) and its whole sound at 48 kHz (190 KB a second, in a vector that doubles), and the console's memory, in pieces after an evening's
// play, did not have such a block any more: Novalis' last movie ended the game (2026-12-29). Here the file is read a few seconds ahead of the
// pictures, in pieces of 256 KB used again, each given back once decoded, and the sound in pieces of half a second.
#include <rac/ps2/movie_hw.h>
#include <rac/core/env.h>
#include <rac/platform/platform.h>
#include <rac/ps2/mpeg2_dec.h>

#include <rac/ps2/ns.h>  // (the game's disc: its functions declared below)
#include <rac/ps2/load_prof.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#if defined(__WIIU__)
#include <coreinit/thread.h>
#endif

namespace RAC_PS2_NS {

// (the game's disc, runtime/kernel/disc.h: defined by the game)
bool disc_open(const std::string& path = "");
bool disc_is_open();
bool disc_read(uint32_t lba, uint32_t sectors, void* dst);

namespace {

constexpr size_t kChunk = 256 * 1024;                  // bytes of the file read at a time
constexpr size_t kPieceBytes = kChunk + 72 * 1024;     // the most pictures' bytes a reading gives: its own and the packet cut at the end of the one before
constexpr size_t kAhead = 8 * 1024 * 1024;             // pictures' bytes read and not taken by the decoder: the loader waits past it
constexpr size_t kTracksSeen = 4 * 1024 * 1024;        // the tracks are interleaved: one not seen by then is not in the file (the credits have one track)
constexpr size_t kSoundFrames = 24000;                 // sample frames a piece of the sound holds

// a piece of n Ts: one that was used (`used`, null when there is none), else a new one. With no memory for that the next one used is waited for,
// up to 3 s (a movie plays on with the few it has); null: none came, or `stop`
template <class T, class Used>
std::unique_ptr<T[]> piece_get(size_t n, const std::atomic<bool>& stop, Used&& used) {
    for (int tries = 0;; ++tries) {
        if (std::unique_ptr<T[]> p = used()) return p;
        if (T* p = new (std::nothrow) T[n]) return std::unique_ptr<T[]>(p);
        if (stop.load() || tries >= 60) return nullptr;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

struct Movie {
    bool open = false;
    // the video elementary stream (PES 0xe0 payloads): what a reading of the file gave, a piece each, from the loader to the decoder (lk)
    struct Piece {
        std::unique_ptr<uint8_t[]> d;
        size_t n = 0;
    };
    std::deque<Piece> pieces;
    std::vector<std::unique_ptr<uint8_t[]>> spare;  // (pieces decoded: the loader's next ones)
    std::atomic<size_t> queued{0};                  // the bytes in `pieces`
    size_t video_len = 0;                           // the bytes demultiplexed so far (the loader's; read once it is done)
    // the decoder's own bytes: those before video_pos are decoded; the next piece is put after the rest of them (the game's thread)
    std::vector<uint8_t> window;
    size_t video_pos = 0;
    bool fed = false;  // (nothing comes after the window's bytes)
    bool video_ended = false;
    int width = 0, height = 0;
    double fps = 30.0;
    // the chosen track, 48 kHz stereo (g_audio_lock), decoded so far and not yet played: pieces of kSoundFrames, the first one's first frame
    // the track's sound_base-th
    std::deque<std::unique_ptr<int16_t[]>> sound;
    std::vector<std::unique_ptr<int16_t[]>> sound_spare;
    size_t sound_base = 0;
    std::atomic<size_t> sound_total{0};   // sample frames decoded
    std::atomic<size_t> sound_wanted{0};  // ... that a take waits for: read on for it, however far the pictures are
    size_t audio_pos = 0;                 // sample frames played
    bool audio_taken = false;             // (rac2's: the host took some: movie_hw_audio_seconds is the sound's clock)
    // the file's loader: the rest of the file read, demultiplexed and its sound decoded on a worker thread after
    // the open; `video_done` / `audio_done`: all of it there (what a read of the whole file at the open gave)
    std::thread loader;
    std::atomic<bool> stop{false}, video_done{false}, audio_done{false};
    std::mutex lk;  // (with cv: the video's progress; with cv_room: the loader's turn to read)
    std::condition_variable cv, cv_room;
    const int16_t* frame_at(size_t i) const { return sound[(i - sound_base) / kSoundFrames].get() + (i - sound_base) % kSoundFrames * 2; }
    // the loader's turn: too few pictures ahead, or a sound that is waited for
    bool wants_more() const { return queued.load() < kAhead || sound_wanted.load() > sound_total.load(); }
    void end_loader() {
        if (!loader.joinable()) return;
        {
            std::scoped_lock lock(lk);
            stop.store(true);
        }
        cv_room.notify_all();
        loader.join();
    }
    ~Movie() { end_loader(); }  // (rac2's: the program ending during a movie: its loader stopped, not left running)
    ::rac::ps2::mpeg2::Decoder mpeg2_dec;
};

bool g_enabled = true;
bool g_end_silent = false;  // (movie_hw_set_end_silent)
std::mutex g_audio_lock;
std::condition_variable g_audio_cv;  // (the sound decoded further, or all of it)
std::vector<uint8_t> g_shown;
int g_shown_w = 0, g_shown_h = 0;

uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }

// The PSS's packets: MPEG-2 program stream packs (0x1ba), system headers (0x1bb), PES packets
// with a 16-bit length. Video 0xe0 to `video`; private stream 1 (0xbd) payloads start with
// 0xff 0xa1 0x00 <track>, each track a "SShd" header then "SSbd" and its ADPCM data.
// As the file's bytes come: `step` takes the packets whose bytes are all in the first `avail` bytes of `d` and
// stops at the first that is not (more to come); with `complete` the file's end is `avail` and the rest is taken as a demux
// of the whole file takes it (cut at the end). The packets and their payloads are those of a demux of the whole file.
struct Demux {
    size_t i = 0;
    bool ended = false;  // the program end, or the file's end
    template <class Video, class Track>
    void step(const uint8_t* d, size_t avail, bool complete, Video&& video, Track&& track_data) {
        while (!ended) {
            auto more = [&](size_t need) {  // false: wait for the bytes up to `need` (the file's end then ends)
                if (need <= avail) return true;
                if (complete) ended = true;
                return false;
            };
            if (!more(i + 4)) return;
            if (!(d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1)) {
                ++i;
                continue;
            }
            const uint8_t id = d[i + 3];
            if (id == 0xba) {  // pack header (MPEG-2: 14 bytes + stuffing)
                if (!more(i + 14)) return;
                const size_t pack_len = 14 + (d[i + 13] & 7);
                if (!more(i + pack_len)) return;
                i += pack_len;
                continue;
            }
            if (id == 0xb9) {  // program end
                ended = true;
                return;
            }
            if (!more(i + 6)) return;
            const size_t len = (size_t(d[i + 4]) << 8) | d[i + 5];
            if (!complete && std::max(i + 6 + len, i + 9) > avail) return;  // (the bytes the packet's parse reads: wait for them)
            const size_t end = std::min(avail, i + 6 + len);
            if (id == 0xe0 || id == 0xbd) {
                const size_t hl = i + 8 < avail ? d[i + 8] : 0;
                const size_t p = i + 9 + hl;
                if (p < end) {
                    if (id == 0xe0) {
                        video(d + p, end - p);
                    } else if (end - p > 4) {
                        const int track = d[p + 3];
                        if (track >= 0 && track < 16) track_data(track, d + p + 4, end - (p + 4));
                    }
                }
            }
            i = end;
        }
    }
};

// A track's "SShd" (size 0x18: type 0x10 ADPCM, rate, channels, interleave) and "SSbd" (size),
// then the data: `interleave` bytes of each channel in turn.
// Decoded as the track's bytes come: `step` decodes the interleave units all there, `complete` (the whole track
// there) the rest; the samples handed to `out` are those of a decode of the whole track (the resampling to 48 kHz of a
// sample waits for the one after it, the last ones for the track's end).
struct TrackDecoder {
    int phase = 0;  // 0 the header not there yet, 1 decoding, 2 done (or not decodable)
    uint32_t rate = 0, chans = 0, inter = 0, body_size = 0;
    size_t b = 0, off = 0, out_i = 0;
    int32_t h[2][2] = {};
    std::vector<int16_t> pcm;  // at the track's rate (rate != 48000)
    // `t`: the track's bytes so far; `out(samples, n)`: n stereo frames more of the 48 kHz track
    template <class Out>
    void step(std::vector<uint8_t>& t, bool complete, Out&& out) {
        if (phase == 0) {
            if (t.size() < 0x28) {
                if (complete) phase = 2;
                return;
            }
            if (std::memcmp(t.data(), "SShd", 4) != 0) {
                phase = 2;
                return;
            }
            const uint32_t hsize = le32(&t[4]);
            const uint32_t type = le32(&t[8]);
            rate = le32(&t[12]);
            chans = le32(&t[16]);
            inter = le32(&t[20]);
            b = 8 + hsize;
            if (b + 8 > t.size()) {
                if (complete) phase = 2;
                return;
            }
            if (std::memcmp(&t[b], "SSbd", 4) != 0) {
                phase = 2;
                return;
            }
            if (type != 0x10 || chans < 1 || chans > 2 || inter == 0 || (inter % 16) != 0) {
                std::fprintf(stderr, "[movie] sound track type %#x %u ch, interleave %#x: not decoded\n", type, chans, inter);
                phase = 2;
                return;
            }
            body_size = le32(&t[b + 4]);
            t.erase(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(b + 8));
            phase = 1;
        }
        if (phase != 1) return;
        const uint8_t* p = t.data();
        const size_t rem = off < body_size ? static_cast<size_t>(body_size) - off : 0;
        const size_t n = std::min<size_t>(rem, t.size());
        const size_t per = inter * chans;
        const size_t samples_per = inter / 16 * 28;
        int16_t blk[28];
        std::vector<int16_t> o48;
        size_t consumed = 0;
        for (; consumed + per <= n; consumed += per) {
            std::vector<int16_t>& out_ = rate == 48000 ? o48 : pcm;
            const size_t base = out_.size();
            out_.resize(base + samples_per * 2);
            for (uint32_t c = 0; c < chans; ++c) {
                for (size_t k = 0; k < inter / 16; ++k) {
                    spu2_adpcm_block(p + consumed + c * inter + k * 16, blk, h[c][0], h[c][1]);
                    for (int s = 0; s < 28; ++s) {
                        const size_t o = base + (k * 28 + static_cast<size_t>(s)) * 2;
                        out_[o + c] = blk[s];
                        if (chans == 1) out_[o + 1] = blk[s];
                    }
                }
            }
        }
        if (consumed > 0) {
            t.erase(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(consumed));
            off += consumed;
        }
        if (rate == 48000) {
            if (!o48.empty()) out(o48.data(), o48.size() / 2);
        } else if (rate != 0) {  // the SPU2 plays the stream at its rate: to the host's 48 kHz (linear)
            const size_t in = pcm.size() / 2;
            std::vector<int16_t> o;
            for (;; ++out_i) {
                const double x = static_cast<double>(out_i) * rate / 48000.0;
                if (complete) {
                    if (out_i >= in * 48000 / rate) break;
                } else if (static_cast<size_t>(x) + 1 >= in) {
                    break;  // (the sample after it not decoded yet)
                }
                const size_t a = std::min(static_cast<size_t>(x), in - 1), bb = std::min(a + 1, in - 1);
                const double tt = x - static_cast<double>(a);
                for (size_t c = 0; c < 2; ++c) o.push_back(static_cast<int16_t>(pcm[a * 2 + c] + (pcm[bb * 2 + c] - pcm[a * 2 + c]) * tt));
            }
            if (!o.empty()) out(o.data(), o.size() / 2);
        }
        if (complete) phase = 2;
    }
};

// The IPU's colour conversion (ITU-R BT.601, studio range) of a 4:2:0 picture, alpha 0x80 (the
// IPU's RGB32 output with its alpha threshold off).
void csc(const uint8_t* y, int ys, const uint8_t* cb, int cbs, const uint8_t* cr, int crs, int w, int h, std::vector<uint8_t>& out) {
    out.resize(static_cast<size_t>(w) * h * 4);
    for (int j = 0; j < h; ++j) {
        for (int i = 0; i < w; ++i) {
            const int Y = (y[j * ys + i] - 16) * 149;
            const int U = cb[(j >> 1) * cbs + (i >> 1)] - 128;
            const int V = cr[(j >> 1) * crs + (i >> 1)] - 128;
            const int r = (Y + 204 * V + 64) >> 7;
            const int g = (Y - 50 * U - 104 * V + 64) >> 7;
            const int b = (Y + 258 * U + 64) >> 7;
            uint8_t* o = &out[(static_cast<size_t>(j) * w + i) * 4];
            o[0] = static_cast<uint8_t>(std::clamp(r, 0, 255));
            o[1] = static_cast<uint8_t>(std::clamp(g, 0, 255));
            o[2] = static_cast<uint8_t>(std::clamp(b, 0, 255));
            o[3] = 0x80;
        }
    }
}

}  // namespace

void spu2_adpcm_block(const uint8_t* block, int16_t* out, int32_t& h1, int32_t& h2) {
    static const int32_t f[5][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    if (g_end_silent && block[1] == 0x07) {  // (rac2's: flags 7, "end": the stream's closing padding, 0x77 nibbles, never sounded)
        std::fill(out, out + 28, int16_t{0});
        h1 = h2 = 0;
        return;
    }
    const int shift = block[0] & 0xf;
    const int filter = std::min(block[0] >> 4, 4);
    for (int i = 0; i < 28; ++i) {
        const int nib = (block[2 + i / 2] >> ((i & 1) * 4)) & 0xf;
        int32_t s = static_cast<int16_t>(static_cast<uint16_t>(nib << 12)) >> std::min(shift, 12);
        s += (h1 * f[filter][0] + h2 * f[filter][1] + 32) >> 6;
        s = std::clamp(s, -32768, 32767);
        h2 = h1;
        h1 = s;
        out[i] = static_cast<int16_t>(s);
    }
}

void movie_hw_enable(bool on) { g_enabled = on; }
bool movie_hw_enabled() { return g_enabled; }

bool movie_hw_available() {
    return g_enabled;
}

// The file's reading, its demultiplexing and its sound's decoding, in steps: the open runs it until the video's
// start is there (its first picture's header), a worker thread after it (load_rest). Before, the open read the whole file,
// demultiplexed it and decoded the whole sound track (0.1 .. 0.45 s on the game's thread). The pictures and samples handed
// to the game are the same: movie_hw_next_picture and movie_hw_audio_take wait for the bytes they need.
// The sound from another file (movie_hw_open's `audio`: the same movie of another release's disc): read and demultiplexed
// beside the movie's own file, its tracks taken instead of the movie's, its pictures dropped.
struct AudioFile {
    uint32_t lba = 0, bytes = 0;  // (bytes 0: none, the movie's own sound)
    std::vector<uint8_t> d;       // its bytes read and not demultiplexed yet
    size_t got = 0;
    Demux dx;
    bool complete(bool ok) const { return got >= bytes || !ok; }
};
struct Load {
    uint32_t lba = 0, bytes = 0;
    int track = 0;
    std::vector<uint8_t> d;  // the file's bytes read and not demultiplexed yet
    size_t got = 0;          // bytes read
    Demux dx;
    AudioFile audio;
    std::vector<std::vector<uint8_t>> tracks;
    int chosen = -1;  // the sound track decoded (the asked one when it has data, else the first that has; decided when known)
    TrackDecoder dec;
    bool ok = true;  // the disc read
    bool complete() const { return (got >= bytes && audio.complete(ok)) || !ok; }
};
Load g_load;
Movie g_movie;  // (after g_load and the sound's lock: made last, it goes first, and its loader, which uses them, is stopped before them)

// the next kChunk bytes of a file after those of `d` (sector `lba`, `bytes` in all, `got` read so far); false: the disc read failed
bool read_on(std::vector<uint8_t>& d, uint32_t lba, uint32_t bytes, size_t& got) {
    const size_t whole = (static_cast<size_t>(bytes) + 2047) / 2048 * 2048;
    const size_t n = std::min<size_t>(kChunk, whole - got), old = d.size();
    d.resize(old + n);
    if (!disc_read(lba + static_cast<uint32_t>(got / 2048), static_cast<uint32_t>(n / 2048), d.data() + old)) {
        d.resize(old);
        return false;
    }
    got += n;
    if (got > bytes) d.resize(d.size() - (got - bytes));  // (the last sector's end is not the file's)
    return true;
}
// no memory to read on (the loader's): the movie ends with what is there of it, as after a failed read of the disc
void give_up(Load& L, Movie& m) {
    if (m.stop.load() || m.video_done.load()) return;
    std::printf("[movie] sector %u: no memory left at byte %zu of %u: it ends there\n", L.lba, L.got, L.bytes);
    L.ok = false;
    {
        std::scoped_lock lock(m.lk);
        m.video_done.store(true, std::memory_order_release);
    }
    {
        std::scoped_lock lock(g_audio_lock);
        m.audio_done.store(true, std::memory_order_release);
    }
    g_audio_cv.notify_all();
    m.cv.notify_all();
}
// what the demultiplexing has taken dropped
void taken(std::vector<uint8_t>& d, Demux& dx) {
    const size_t n = std::min(dx.i, d.size());
    d.erase(d.begin(), d.begin() + static_cast<std::ptrdiff_t>(n));
    dx.i -= n;
}

// `frames` sample frames more of the sound (the loader's; g_audio_lock not held); false: no memory for them
bool sound_add(Movie& m, const int16_t* pcm, size_t frames) {
    const auto used = [&m] {
        std::scoped_lock lock(g_audio_lock);
        std::unique_ptr<int16_t[]> p;
        if (!m.sound_spare.empty()) {
            p = std::move(m.sound_spare.back());
            m.sound_spare.pop_back();
        }
        return p;
    };
    while (frames != 0) {
        const size_t total = m.sound_total.load();  // (this thread's to change, as the pieces' number)
        std::unique_ptr<int16_t[]> p;
        if (total % kSoundFrames == 0 && (p = piece_get<int16_t>(kSoundFrames * 2, m.stop, used)) == nullptr) return false;  // (the last piece full)
        std::scoped_lock lock(g_audio_lock);
        if (p != nullptr) m.sound.push_back(std::move(p));
        const size_t at = total - m.sound_base - (m.sound.size() - 1) * kSoundFrames;  // (the frames in the last piece)
        const size_t n = std::min(frames, kSoundFrames - at);
        std::memcpy(m.sound.back().get() + at * 2, pcm, n * 4);
        m.sound_total.store(total + n);
        pcm += n * 2;
        frames -= n;
    }
    return true;
}

// orig: (host) the next part of the file read and demultiplexed, the sound decoded as far as it goes
void load_step(Load& L, Movie& m) {
    // (the movie's own file not read further than kAhead when it is another file's sound that is waited for)
    AudioFile& A = L.audio;
    const bool read_video = A.bytes == 0 || m.queued.load() < kAhead || A.complete(L.ok);
    if (L.got < L.bytes && L.ok && read_video) L.ok = read_on(L.d, L.lba, L.bytes, L.got);
    if (A.bytes != 0 && A.got < A.bytes && L.ok) L.ok = read_on(A.d, A.lba, A.bytes, A.got);
    const bool complete = L.got >= L.bytes || !L.ok;
    auto track = [&L](int t, const uint8_t* p, size_t n) {
        if (L.tracks.size() <= static_cast<size_t>(t)) L.tracks.resize(static_cast<size_t>(t) + 1);
        if (L.chosen >= 0 && t != L.chosen) return;
        L.tracks[static_cast<size_t>(t)].insert(L.tracks[static_cast<size_t>(t)].end(), p, p + n);
    };
    Movie::Piece piece;
    piece.d = piece_get<uint8_t>(kPieceBytes, m.stop, [&m] {
        std::scoped_lock lock(m.lk);
        std::unique_ptr<uint8_t[]> p;
        if (!m.spare.empty()) {
            p = std::move(m.spare.back());
            m.spare.pop_back();
        }
        return p;
    });
    if (piece.d == nullptr) return give_up(L, m);  // (or closed meanwhile)
    L.dx.step(L.d.data(), L.d.size(), complete,
              [&](const uint8_t* p, size_t n) {
                  n = std::min(n, kPieceBytes - piece.n);  // (never more: a reading's bytes and a packet's)
                  std::memcpy(piece.d.get() + piece.n, p, n);
                  piece.n += n;
              },
              [&](int t, const uint8_t* p, size_t n) {
                  if (A.bytes == 0) track(t, p, n);
              });
    taken(L.d, L.dx);
    m.video_len += piece.n;
    {
        std::scoped_lock lock(m.lk);
        if (piece.n != 0) {
            m.queued.fetch_add(piece.n);
            m.pieces.push_back(std::move(piece));
        } else {
            m.spare.push_back(std::move(piece.d));
        }
    }
    bool audio_ended = true;
    if (A.bytes != 0) {
        const bool a_complete = A.complete(L.ok);
        A.dx.step(A.d.data(), A.d.size(), a_complete, [](const uint8_t*, size_t) {}, track);
        audio_ended = a_complete && A.dx.ended;
        taken(A.d, A.dx);
    }
    const bool all = complete && L.dx.ended && audio_ended;  // (the demux's end is the file's: every track is whole)
    if (L.chosen < 0) {
        if (static_cast<size_t>(L.track) < L.tracks.size() && !L.tracks[static_cast<size_t>(L.track)].empty()) L.chosen = L.track;
        else if (all || L.got >= kTracksSeen)
            for (size_t k = 0; L.chosen < 0 && k < L.tracks.size(); ++k)
                if (!L.tracks[k].empty()) L.chosen = static_cast<int>(k);
        if (L.chosen >= 0) {
            for (size_t k = 0; k < L.tracks.size(); ++k) {
                if (static_cast<int>(k) != L.chosen) {
                    L.tracks[k].clear();
                    L.tracks[k].shrink_to_fit();
                }
            }
        }
    }
    bool heard = true;
    if (L.chosen >= 0)
        L.dec.step(L.tracks[static_cast<size_t>(L.chosen)], all, [&](const int16_t* pcm, size_t frames) { heard = heard && sound_add(m, pcm, frames); });
    if (!heard) return give_up(L, m);
    if (all) {
        const size_t num_tracks = L.tracks.size();
        L.d.clear();
        L.d.shrink_to_fit();
        L.audio.d.clear();
        L.audio.d.shrink_to_fit();
        L.tracks.clear();
        L.tracks.shrink_to_fit();
        m.video_done.store(true, std::memory_order_release);
        {
            std::scoped_lock lock(g_audio_lock);
            m.audio_done.store(true, std::memory_order_release);
            std::printf("[movie] sector %u read: video %zu bytes, %zu sound tracks, track %d %.1f s\n", L.lba, m.video_len, num_tracks, L.chosen,
                        static_cast<double>(m.sound_total.load()) / 48000.0);
        }
    }
    g_audio_cv.notify_all();
    {
        std::scoped_lock lock(m.lk);
    }
    m.cv.notify_all();
}

// orig: (host) the rest of the file (the worker thread)
void load_rest(Movie& m) {
    ::rac::platform::place_thread(::rac::platform::ThreadKind::Other);  // (its cores, <PREFIX>PERF_AFFINITY)
#if defined(__WIIU__)
    if (OSThread* self = OSGetCurrentThread()) {
        const char* const io = std::getenv(RAC_ENV("WIIU_IO_CORE"));  // (the streams' too: snd989_stream.cpp)
        const int core = io != nullptr ? std::atoi(io) : 2;
        OSSetThreadAffinity(self, static_cast<OSThreadAttributes>(OS_THREAD_ATTRIB_AFFINITY_CPU0 << (core >= 0 && core <= 2 ? core : 2)));
        OSSetThreadPriority(self, 24);
    }
#endif
    while (!m.stop.load(std::memory_order_relaxed) && !m.video_done.load(std::memory_order_relaxed)) {
        if (!m.wants_more()) {
            std::unique_lock lock(m.lk);
            m.cv_room.wait(lock, [&m] { return m.stop.load() || m.wants_more(); });
            continue;
        }
        try {
            load_step(g_load, m);
        } catch (const std::bad_alloc&) {
            give_up(g_load, m);
        }
    }
}

// the next piece put in the decoder's window, waited for; false: there is none, the file ended
bool feed(Movie& m) {
    Movie::Piece piece;
    {
        std::unique_lock lock(m.lk);
        m.cv.wait(lock, [&m] { return !m.pieces.empty() || m.video_done.load(); });
        if (m.pieces.empty()) {
            m.fed = true;
            return false;
        }
        piece = std::move(m.pieces.front());
        m.pieces.pop_front();
    }
    m.window.erase(m.window.begin(), m.window.begin() + static_cast<std::ptrdiff_t>(std::min(m.video_pos, m.window.size())));
    m.video_pos = 0;
    m.window.insert(m.window.end(), piece.d.get(), piece.d.get() + piece.n);
    {
        std::scoped_lock lock(m.lk);
        m.queued.fetch_sub(piece.n);
        m.spare.push_back(std::move(piece.d));
    }
    m.cv_room.notify_all();
    return true;
}

void movie_hw_set_end_silent(bool on) { g_end_silent = on; }

bool movie_hw_open(uint32_t lba, uint32_t bytes, int track, uint32_t audio_lba, uint32_t audio_bytes, int audio_track) {
    LoadProf prof_all("movie_hw_open");
    movie_hw_close();
    if (!movie_hw_available()) {
        return false;
    }
    if (bytes == 0) return false;
    if (!disc_is_open() && !disc_open()) return false;
    Movie& m = g_movie;
    Load& L = g_load;
    L = Load{};
    L.lba = lba;
    L.bytes = bytes;
    L.track = track;
    try {
        L.d.reserve(kPieceBytes);
        if (audio_bytes != 0) {
            L.audio.lba = audio_lba;
            L.audio.bytes = audio_bytes;
            L.audio.d.reserve(kPieceBytes);
            if (audio_track >= 0) L.track = track = audio_track;
            std::printf("[movie] its sound from sector %#x (%u bytes), track %d\n", audio_lba, audio_bytes, track);
        }
        m.window.reserve(3 * kPieceBytes);
    } catch (const std::bad_alloc&) {
        std::printf("[movie] sector %u: no memory for it, not played\n", lba);
        g_load = Load{};
        return false;
    }
    m.stop.store(false);
    m.video_done.store(false);
    m.audio_done.store(false);
    // the start: until the video's first bytes are there and its sequence header (12-bit width / height, frame rate code)
    // found, or the whole file read (as a demux of the whole file would see them)
    bool header = false;
#if defined(__WIIU__)
    constexpr size_t kMinPrebuffer = 512 * 1024;
#else
    constexpr size_t kMinPrebuffer = 12;
#endif
    for (;;) {
        try {
            load_step(L, m);
        } catch (const std::bad_alloc&) {
            give_up(L, m);
        }
        if (!L.ok) return false;  // (the disc read failed: the open of the whole file failed; or no memory)
        while (!m.pieces.empty()) feed(m);  // (no loader yet: at once)
        const size_t vl = m.window.size();
        for (size_t i = 0; !header && i + 8 < vl; ++i) {
            if (m.window[i] == 0 && m.window[i + 1] == 0 && m.window[i + 2] == 1 && m.window[i + 3] == 0xb3) {
                const uint32_t v = be32(&m.window[i + 4]);
                m.width = static_cast<int>(v >> 20);
                m.height = static_cast<int>((v >> 8) & 0xfff);
                static const double rates[16] = {30, 23.976, 24, 25, 29.97, 30, 50, 59.94, 60, 30, 30, 30, 30, 30, 30, 30};
                m.fps = rates[v & 0xf];
                header = true;
            }
        }
        if (m.video_done.load()) break;
        if (vl >= kMinPrebuffer && header) break;
    }
    if (m.window.size() < 12) return false;
    m.mpeg2_dec.reset();
    m.video_ended = false;
    m.open = true;
    if (!m.video_done.load()) m.loader = std::thread([&m] { load_rest(m); });
    std::printf("[movie] sector %u, %u bytes: %d x %d, %.2f fps (%s, the rest read as it plays)\n",
                lba, bytes, m.width, m.height, m.fps, "builtin-mpeg2");
    return true;
}

// orig: (host) the file's last sectors demultiplexed (from the first pack at a sector's start), the last GOP header of
// their video; more of the file when they hold none
int32_t movie_hw_last_time_code(uint32_t lba, uint32_t bytes) {
    if (!disc_is_open() && !disc_open()) return -1;
    const uint32_t sectors = (bytes + 2047) / 2048;
    for (uint32_t tail : {64u, 256u, 1024u, 4096u}) {
        const uint32_t first = sectors > tail ? sectors - tail : 0;
        std::vector<uint8_t> d(static_cast<size_t>(sectors - first) * 2048);
        if (d.empty() || !disc_read(lba + first, sectors - first, d.data())) return -1;
        d.resize(std::min<size_t>(d.size(), bytes - static_cast<size_t>(first) * 2048));
        size_t start = 0;
        while (start + 4 <= d.size() && !(d[start] == 0 && d[start + 1] == 0 && d[start + 2] == 1 && d[start + 3] == 0xba)) start += 2048;
        if (start + 4 > d.size()) {
            if (first == 0) return -1;
            continue;
        }
        std::vector<uint8_t> video;
        Demux dx;
        dx.step(d.data() + start, d.size() - start, true, [&video](const uint8_t* p, size_t n) { video.insert(video.end(), p, p + n); },
                [](int, const uint8_t*, size_t) {});
        for (size_t i = video.size() >= 8 ? video.size() - 8 : 0;; --i) {
            if (video.size() >= 8 && video[i] == 0 && video[i + 1] == 0 && video[i + 2] == 1 && video[i + 3] == 0xb8)
                return static_cast<int32_t>(be32(&video[i + 4]) >> 7);
            if (i == 0) break;
        }
        if (first == 0) return -1;
    }
    return -1;
}

bool movie_hw_is_open() { return g_movie.open; }
int movie_hw_width() { return g_movie.width; }
int movie_hw_height() { return g_movie.height; }
double movie_hw_fps() { return g_movie.fps; }
bool movie_hw_video_ended() { return !g_movie.open || g_movie.video_ended; }

bool movie_hw_next_picture(std::vector<uint8_t>& rgba, bool render_rgba) {
    Movie& m = g_movie;
    if (!m.open || m.video_ended) return false;
    while (!m.video_ended) {
        int out_w = m.width, out_h = m.height;
        int res = -1;
        try {
            res = m.mpeg2_dec.next_picture(m.window.data(), m.window.size(), m.fed, m.video_pos, rgba, out_w, out_h, render_rgba);
            if (res == 0) feed(m);  // (more bytes: the next piece, or none)
        } catch (const std::bad_alloc&) {
            std::printf("[movie] sector %u: no memory left for its pictures: it ends there\n", g_load.lba);
        }
        if (res == 1) {
            if (out_w > 0 && out_h > 0) {
                m.width = out_w;
                m.height = out_h;
            }
            return true;
        }
        if (res < 0) m.video_ended = true;
    }
    return false;
}

float g_movie_volume = std::getenv(RAC_ENV("MOVIE_VOLUME")) != nullptr ? static_cast<float>(std::atof(std::getenv(RAC_ENV("MOVIE_VOLUME")))) : 1.0f;

int movie_hw_audio_take(int16_t* dst, int frames) {
    std::unique_lock lock(g_audio_lock);
    Movie& m = g_movie;
    if (!m.open) return 0;
    // the samples decoded that far, or all of them (the loader decodes as it reads)
    const size_t want = m.audio_pos + static_cast<size_t>(std::max(frames, 0));
    auto there = [&m, want] { return m.audio_done.load() || m.sound_total.load() >= want; };
    if (!there()) {
        lock.unlock();
        {
            std::scoped_lock room(m.lk);
            m.sound_wanted.store(want);
        }
        m.cv_room.notify_all();
        lock.lock();
        g_audio_cv.wait(lock, there);
    }
    const size_t total = m.sound_total.load();
    int i = 0;
    m.audio_taken = true;
    for (; i < frames && m.audio_pos < total; ++i, ++m.audio_pos) {
        const int16_t* const s = m.frame_at(m.audio_pos);
        dst[i * 2] = s[0];
        dst[i * 2 + 1] = s[1];
    }
    while (m.audio_pos >= m.sound_base + kSoundFrames && !m.sound.empty()) {  // (played: the loader's again)
        m.sound_spare.push_back(std::move(m.sound.front()));
        m.sound.pop_front();
        m.sound_base += kSoundFrames;
    }
    return i;
}

void movie_hw_audio_add(int16_t* out, const int16_t* src, int frames, float gain_left, float gain_right) {
    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < 2; ++c) {
            const float g = (c == 0 ? gain_left : gain_right) * g_movie_volume;
            const int v = out[i * 2 + c] + static_cast<int>(std::lround(static_cast<float>(src[i * 2 + c]) * g));
            out[i * 2 + c] = static_cast<int16_t>(std::clamp(v, -32768, 32767));
        }
    }
}

void movie_hw_audio_add_f(float* out, int channels, const int16_t* src, int frames, float gain_left, float gain_right) {
    const float gl = gain_left * g_movie_volume, gr = gain_right * g_movie_volume;
    for (int i = 0; i < frames; ++i) {
        out[i * channels] += static_cast<float>(src[i * 2]) * gl;
        out[i * channels + 1] += static_cast<float>(src[i * 2 + 1]) * gr;
    }
}

// orig: (host)
void movie_hw_audio_mix(int16_t* out, int frames, float gain_left, float gain_right) {
    std::vector<int16_t> src(static_cast<size_t>(frames) * 2);
    movie_hw_audio_add(out, src.data(), movie_hw_audio_take(src.data(), frames), gain_left, gain_right);
}

// orig: (host)
int movie_hw_audio_queued() {
    std::scoped_lock lock(g_audio_lock);
    const Movie& m = g_movie;
    return m.open ? static_cast<int>(m.sound_total.load() - std::min(m.sound_total.load(), m.audio_pos)) : 0;
}

void movie_hw_close() {
    Movie& m = g_movie;
    m.end_loader();  // (the file's loader stopped first)
    m.mpeg2_dec.reset();
    g_load = Load{};
    std::scoped_lock lock(g_audio_lock);
    m.open = false;
    m.pieces.clear();
    m.spare.clear();
    m.spare.shrink_to_fit();
    m.queued.store(0);
    m.video_len = 0;
    m.window.clear();
    m.window.shrink_to_fit();
    m.video_pos = 0;
    m.fed = false;
    m.video_ended = false;
    m.sound.clear();
    m.sound_spare.clear();
    m.sound_spare.shrink_to_fit();
    m.sound_base = 0;
    m.sound_total.store(0);
    m.sound_wanted.store(0);
    m.audio_pos = 0;
    m.audio_taken = false;
}

namespace {
// orig: (host) a whole PSS file demultiplexed: its sound tracks' bytes by number
std::vector<std::vector<uint8_t>> file_tracks(const uint8_t* pss, size_t bytes) {
    std::vector<std::vector<uint8_t>> tracks;
    Demux dx;
    dx.step(pss, bytes, true, [](const uint8_t*, size_t) {}, [&tracks](int t, const uint8_t* p, size_t n) {
        if (tracks.size() <= static_cast<size_t>(t)) tracks.resize(static_cast<size_t>(t) + 1);
        tracks[static_cast<size_t>(t)].insert(tracks[static_cast<size_t>(t)].end(), p, p + n);
    });
    return tracks;
}
}  // namespace

// orig: (host)
std::vector<int> movie_hw_file_tracks(const uint8_t* pss, size_t bytes) {
    std::vector<int> out;
    const auto tracks = file_tracks(pss, bytes);
    for (size_t k = 0; k < tracks.size(); ++k)
        if (!tracks[k].empty()) out.push_back(static_cast<int>(k));
    return out;
}

// orig: (host)
bool movie_hw_file_track(const uint8_t* pss, size_t bytes, int track, std::vector<int16_t>& pcm48) {
    pcm48.clear();
    auto tracks = file_tracks(pss, bytes);  // (not const: the decoder drops what it has decoded)
    if (track < 0 || static_cast<size_t>(track) >= tracks.size() || tracks[static_cast<size_t>(track)].empty()) return false;
    TrackDecoder dec;
    dec.step(tracks[static_cast<size_t>(track)], true, [&pcm48](const int16_t* pcm, size_t frames) { pcm48.insert(pcm48.end(), pcm, pcm + frames * 2); });
    return !pcm48.empty();
}

// orig: (host, rac2's)
double movie_hw_audio_seconds() {
    std::scoped_lock lock(g_audio_lock);
    const Movie& m = g_movie;
    return m.open && m.audio_taken ? static_cast<double>(m.audio_pos) / 48000.0 : -1.0;
}

namespace {
std::mutex g_shown_lock;  // (rac2's: the picture set on the game's thread, copied on the host's)
uint64_t g_shown_serial = 0;
}  // namespace

void movie_hw_show(const std::vector<uint8_t>& rgba, int w, int h) {
    std::scoped_lock lock(g_shown_lock);
    g_shown = rgba;
    g_shown_w = w;
    g_shown_h = h;
    ++g_shown_serial;
}

void movie_hw_show_swap(std::vector<uint8_t>& rgba, int w, int h) {
    std::scoped_lock lock(g_shown_lock);
    g_shown.swap(rgba);
    g_shown_w = w;
    g_shown_h = h;
    ++g_shown_serial;
}

const std::vector<uint8_t>* movie_hw_shown(int& w, int& h) {
    if (g_shown.empty()) return nullptr;
    w = g_shown_w;
    h = g_shown_h;
    return &g_shown;
}

// orig: (host, rac2's)
bool movie_hw_shown(std::vector<uint32_t>& rgba, int& w, int& h, uint64_t& serial) {
    std::scoped_lock lock(g_shown_lock);
    if (g_shown.empty()) return false;
    if (serial != g_shown_serial) {
        rgba.resize(g_shown.size() / 4);
        std::memcpy(rgba.data(), g_shown.data(), rgba.size() * 4);
        serial = g_shown_serial;
    }
    w = g_shown_w;
    h = g_shown_h;
    return true;
}

// orig: (host, rac1's Wii U)
uint64_t movie_hw_shown_serial() { return g_shown_serial; }

void movie_hw_show_clear() {
    std::scoped_lock lock(g_shown_lock);
    g_shown.clear();
    g_shown.shrink_to_fit();
    g_shown_w = g_shown_h = 0;
    ++g_shown_serial;
}

}  // namespace RAC_PS2_NS
