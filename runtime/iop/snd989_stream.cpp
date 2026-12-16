// The IOP side of 989snd's VAG streams on the host (see snd989_stream.h). What the IRX does
// (989snd.irx from the ISO's globals/irx.bin, analysed by disassembly):
//   - 0x2a (0xacc -> 0xe1f0): `n` streams, a buffer of `size` bytes each (a multiple of 0x1000,
//     read in halves of size / 2), the reader threads; answers non-zero when up.
//   - 0x2c (0xb18 -> 0xeacc): play the VAG at sector loc (+ offset): a stream record (0x50 bytes)
//     with the handle 0x04000000 | index << 16 | serial, volume vol * 127 >> 10, the volume group;
//     flag 1 starts it paused, 4 loops it, `queue` != 0 appends it to that stream (the answer 1);
//     the reader reads the 0x30-byte "VAGp" header (big endian: +0xc the data size, +0x10 the
//     rate; the voice's pitch rate * 4096 / 48000) and the data after it.
//   - 0x2d pause (0xf5bc: the voices' volume and pitch to 0), 0x2e continue (0xf7ec), 0x2f stop
//     (0xfb30), also 0x15 on a stream handle; 0x21 on one sets its volume / pan (0x14354).
//   - 0x30 / 0x31 / 0x32 (0x1070c / 0x10860 / 0x107e0): played / total / left time in 1/1024 s.
//   - 0x4f (0x108f8): the record's flag 8 (its first buffer in, keyed on), -1 when no stream.
//   - 0x38 (0xda8 -> 0x10da0): a disc read for the game (sector, count, EE address) by the
//     reader, then the status word given by command 0 cleared and its error at +0x10 (0x9768).
// The host model: the disc read at once (the ISO), the SPU buffer of each stream a host array
// played by an SPU voice of OpenGOAL's synth (its ADPCM decoder, interpolation, envelope), the
// halves refilled when the voice has left them (the IRX's SPU interrupt), on the EE's thread.
// (host) A stereo VAG (a level mod's music, docs/mods.md: byte +0x1e of its header 2, the data of the left and the
// right channel interleaved in 0x800-byte chunks, +0xc one channel's size; the disc's VAGs all have 0 there) plays on
// two voices keyed on together, the left one's VOLL and the right one's VOLR set, as the IRX's stereo voices of the
// movie's sound (0xa2c0); everything else (volume, pan, group, pause, the queue, the times) is the stream's.
#include <runtime/iop/snd989_stream.h>

#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>

#include "game/sound/989snd/player.h"
#include "game/sound/989snd/util.h"
#include "game/sound/common/voice.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace rac1 {

extern bool g_snd989_trace;

namespace {
constexpr uint32_t kSector = 2048;

struct Part {
    uint32_t lsn = 0, offset = 0;
    bool loop = false;
};

// (host) a stereo VAG's interleave: each channel's data in chunks of a sector
constexpr uint32_t kStereoChunk = 0x800;

struct Stream {
    uint32_t handle = 0;  // 0: free
    uint16_t serial = 0;
    bool paused = false;        // the record's flag 2 (0x2c flag 1, 0x2d / 0x2e, 0x13 / 0x14)
    bool group_paused = false;  // paused by group mask (0x16 / 0x17)
    bool started = false;       // flag 8
    int32_t vol = 0, pan = 0, group = 0;
    std::deque<Part> queue;
    Part part;
    uint32_t rate = 0, pitch = 0, size = 0;  // the playing part's header
    int part_channels = 1;                   // (host) its channels (2: a stereo VAG)
    int channels = 1;                        // (host) the stream's voices: its first part's channels
    uint32_t cursor = 0;                     // its data bytes copied to the SPU buffer
    bool data_end = false;                   // the end block written
    std::vector<uint16_t> spu;               // the SPU buffer: two halves
    int half = 0;                            // the half the voice plays
    uint64_t played = 0;                     // ADPCM bytes played (whole halves)
    uint64_t copied = 0, decoded_samples = 0;
    std::shared_ptr<snd::Voice> voice;
    std::vector<uint16_t> spu2;           // (host) a stereo stream's right channel: its SPU buffer and voice
    std::shared_ptr<snd::Voice> voice2;
    bool reverb = false;  // (the play's flag 2)
};

}  // namespace

// One IOP's streams (ADR 0013: the game's, and the host's mirror on the audio thread).
struct Snd989Streams {
    bool mirror = false;  // the host's mirror: no EE writes, no log
    bool up = false;
    uint32_t size = 0;  // the buffer per stream
    std::vector<Stream> streams;
    uint32_t status_addr = 0;  // command 0: the EE word cleared when a game read is done
    std::array<int32_t, 16> master{};
    uint32_t cached = 0xffffffffu;  // disc_bytes' sector
    uint8_t sec[kSector];
    float dialog_gain = 1.0f;  // (host) the gain the dialogue streams' voices were last set with (snd989_dialog_gain)
    Snd989Streams() { master.fill(0x400); }
};

namespace {
// The instance the calls of this thread work on (set by the entry points below; the game's by default).
Snd989Streams& game_streams() {
    static Snd989Streams s;
    return s;
}
thread_local Snd989Streams* t_cur = nullptr;
Snd989Streams& st() { return t_cur != nullptr ? *t_cur : game_streams(); }
struct Use {
    Snd989Streams* prev;
    explicit Use(Snd989Streams* s) : prev(t_cur) { t_cur = s; }
    ~Use() { t_cur = prev; }
};
bool quiet() { return st().mirror; }

uint32_t be32(const uint8_t* p) { return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3]; }

// orig: (host) bytes of the disc from byte `pos`, read a sector at a time (the IRX: sceCdRead)
bool disc_bytes(uint64_t pos, uint8_t* dst, uint32_t n) {
    uint32_t& cached = st().cached;
    uint8_t* sec = st().sec;
    while (n != 0) {
        const uint32_t lba = static_cast<uint32_t>(pos / kSector), o = static_cast<uint32_t>(pos % kSector);
        if (lba != cached) {
            if (!disc_read(lba, 1, sec)) return false;
            cached = lba;
        }
        const uint32_t k = std::min(n, kSector - o);
        std::memcpy(dst, sec + o, k);
        dst += k;
        pos += k;
        n -= k;
    }
    return true;
}

// (host) the dialogue streams' gain (snd989_dialog_gain): 1 the game's own
std::atomic<float> g_dialog_gain{1.0f};

// The voice's volume pair: 989snd's snd_MakeVolume and the volume group's master volume, the
// formulas of OpenGOAL's VoiceManager::MakeVolume / AdjustVolToGroup (the SFX voices' too).
// orig: (host) OpenGOAL vagvoice.cpp, as 0xeacc's voices
snd::VolPair stream_volume(const Stream& s) {
    int32_t v = 127 * 258;
    v = v * s.vol / 0x7f;
    v = v * 127 / 0x7f;
    if (s.group == 2) {  // (host: the dialogue heard from where this machine's player stands, rac1's free mode F7)
        const float g = g_dialog_gain.load(std::memory_order_relaxed);
        if (g < 1.0f) v = static_cast<int32_t>(static_cast<float>(v) * (g > 0.0f ? g : 0.0f));
    }
    if (v == 0) return {0, 0};
    int pan = s.pan;
    while (pan >= 360) pan -= 360;
    while (pan < 0) pan += 360;
    pan = pan >= 270 ? pan - 270 : pan + 90;
    int32_t l, r;
    if (pan < 180) {
        l = snd::normalPanTable[pan].left * v / 0x3fff;
        r = snd::normalPanTable[pan].right * v / 0x3fff;
    } else {
        r = snd::normalPanTable[pan - 180].left * v / 0x3fff;
        l = snd::normalPanTable[pan - 180].right * v / 0x3fff;
    }
    auto group = [&](int32_t in) -> int16_t {
        int32_t x = in;
        if (s.group >= 15) return static_cast<int16_t>(x);
        if (x >= 0x7fff) x = 0x7ffe;
        x = x * st().master[static_cast<size_t>(s.group)] / 0x400;
        const int sign = x < 0 ? -1 : 1;
        return static_cast<int16_t>(x * x / 0x7ffe * sign);
    };
    return {static_cast<int16_t>(group(l) >> 1), static_cast<int16_t>(group(r) >> 1)};
}

// the voice's volume and pitch: 0 while paused (0xf5bc), else the stream's (0xf7ec)
// orig: (host) the IRX's sceSdSetParam of VOLL / VOLR / PITCH in 0xf5bc / 0xf7ec
void voice_apply(Stream& s) {
    if (!s.voice) return;
    if (s.paused || s.group_paused) {
        s.voice->SetVolume(0, 0);
        s.voice->SetPitch(0);
        if (s.voice2) {
            s.voice2->SetVolume(0, 0);
            s.voice2->SetPitch(0);
        }
        return;
    }
    const snd::VolPair v = stream_volume(s);
    if (s.voice2) {  // (host) stereo: the left voice on the left only, the right voice on the right only
        s.voice->SetVolume(static_cast<uint16_t>(v.left), 0);
        s.voice2->SetVolume(0, static_cast<uint16_t>(v.right));
    } else {
        s.voice->SetVolume(static_cast<uint16_t>(v.left), static_cast<uint16_t>(v.right));
    }
    // (host) in 5.1 / 7.1 the dialogue (group 2) on the centre speaker, its pan towards the front left / right; the
    // others (the music) on the front left / right
    s.voice->SetPlace(s.group == 2 ? snd::Voice::Place::Centre : snd::Voice::Place::Front, s.pan);
    s.voice->SetPitch(static_cast<uint16_t>(s.pitch));
    if (s.voice2) {
        s.voice2->SetPlace(s.group == 2 ? snd::Voice::Place::Centre : snd::Voice::Place::Front, s.pan);
        s.voice2->SetPitch(static_cast<uint16_t>(s.pitch));
    }
}

// The part's 0x30-byte header: "VAGp", big endian size (+0xc) and rate (+0x10); the pitch as
// the IRX computes it (rate << 12, times 0x057619f1, >> 42: rate * 4096 / 48000).
// orig: (host) the header parse of the reader 0x116e8 (0x11b0c..0x11bdc)
bool part_open(Stream& s, const Part& p) {
    uint8_t h[0x30];
    if (!disc_bytes(uint64_t{p.lsn} * kSector + p.offset, h, sizeof h) || std::memcmp(h, "VAGp", 4) != 0) {
        if (!quiet()) std::fprintf(stderr, "[989snd] stream: no VAGp header at sector 0x%x + %u\n", p.lsn, p.offset);
        return false;
    }
    s.part = p;
    s.size = be32(h + 0xc);
    s.rate = be32(h + 0x10);
    s.part_channels = h[0x1e] == 2 ? 2 : 1;
    s.pitch = static_cast<uint32_t>((uint64_t{s.rate << 12} * 0x057619f1u) >> 42);
    s.cursor = 0;
    if (!quiet()) {
        const uint64_t samples = uint64_t{s.size} / 16 * 28;
        std::fprintf(stderr, "[989snd] stream %08x: VAGp at sector 0x%x, %u bytes, %u Hz (pitch 0x%x), %llu samples (%.2f s)%s%s\n", s.handle,
                     p.lsn, s.size, s.rate, s.pitch, static_cast<unsigned long long>(samples),
                     s.rate != 0 ? static_cast<double>(samples) / s.rate : 0.0, p.loop ? ", looped" : "", s.part_channels == 2 ? ", stereo" : "");
    }
    return true;
}

// One half of the SPU buffer filled with the next 16-byte ADPCM blocks: a part's end goes on to
// its loop or the queued part; with none an end block (flag 1) stops the voice. The data blocks'
// own flags cleared; the buffer's first block loop start (4), its last loop end + repeat (3).
// (host) A stereo stream's right buffer filled the same, from the right channel (a mono part: its one channel on
// both; a stereo part on a mono stream: its left channel).
// orig: (host) the reader's SPU transfers (0x116e8 / 0x1295c) and the buffer loop of 0xeacc
void fill_half(Stream& s, int h) {
    const uint32_t words = static_cast<uint32_t>(s.spu.size()) / 2;
    uint16_t* dst = s.spu.data() + static_cast<size_t>(h) * words;
    uint16_t* dst2 = s.channels == 2 ? s.spu2.data() + static_cast<size_t>(h) * words : nullptr;
    uint8_t blk[16], blk2[16];
    // the byte of channel `c`'s data at its byte `x` (a stereo VAG: chunks of kStereoChunk, left then right)
    auto at = [&](uint32_t x, int c) {
        const uint64_t base = uint64_t{s.part.lsn} * kSector + s.part.offset + 0x30;
        if (s.part_channels != 2) return base + x;
        return base + uint64_t{x / kStereoChunk} * kStereoChunk * 2 + (c != 0 ? kStereoChunk : 0) + x % kStereoChunk;
    };
    for (uint32_t w = 0; w < words; w += 8) {
        bool end_block = false;
        if (s.data_end) {
            std::memset(blk, 0, sizeof blk);
        } else {
            while (s.cursor + 16 > s.size) {
                if (s.part.loop) {
                    s.cursor = 0;
                    if (s.size < 16) break;
                } else if (!s.queue.empty()) {
                    const Part next = s.queue.front();
                    s.queue.pop_front();
                    if (!part_open(s, next)) break;
                } else {
                    break;
                }
            }
            if (s.cursor + 16 > s.size || !disc_bytes(at(s.cursor, 0), blk, 16) ||
                (dst2 != nullptr && !disc_bytes(at(s.cursor, 1), blk2, 16))) {
                std::memset(blk, 0, sizeof blk);
                blk[1] = 1;
                s.data_end = true;
                end_block = true;
            } else {
                blk[1] = 0;
                blk2[1] = 0;
                s.cursor += 16;
                s.copied += 16;
            }
        }
        if (!end_block) {
            if (h == 0 && w == 0) blk[1] |= 4;
            if (h == 1 && w + 8 >= words) blk[1] |= 3;
        }
        std::memcpy(dst + w, blk, 16);
        if (dst2 != nullptr) {
            if (end_block || s.data_end) std::memcpy(blk2, blk, 16);  // (the end, or silence after it: the same)
            else blk2[1] = blk[1];
            std::memcpy(dst2 + w, blk2, 16);
        }
    }
}

// the stream record of a handle (0xcadc: type 4, index in bits 16..23, the record's handle equal)
// orig: (host) as the IRX's 0xcadc
Stream* find(uint32_t h) {
    if (!snd989_is_stream_handle(h)) return nullptr;
    const uint32_t i = (h >> 16) & 0xff;
    if (i >= st().streams.size()) return nullptr;
    Stream& s = st().streams[i];
    return s.handle == h ? &s : nullptr;
}

// the record freed, its voice stopped (the handle no longer found: 0x19 answers 0)
// orig: (host) the end of a stream in the IRX (0xfb30 / the reader at the data's end)
void stream_free(Stream& s, const char* why) {
    if (s.voice) s.voice->Stop();
    s.voice.reset();
    if (s.voice2) s.voice2->Stop();
    s.voice2.reset();
    if (s.handle != 0 && !quiet())
        std::fprintf(stderr, "[989snd] stream %08x freed (%s): %llu ADPCM bytes queued, %llu played\n", s.handle, why,
                     static_cast<unsigned long long>(s.copied), static_cast<unsigned long long>(s.played));
    s.handle = 0;
    s.queue.clear();
}

// the SPU buffer filled from the cursor on, and its voice started (a stereo stream's two: each allocated once the one
// before is submitted, its slot taken)
// orig: (host) the IRX's 0xeacc
void stream_start(snd::Player& p, Stream& s) {
    s.channels = s.part_channels;
    s.spu.assign(st().size / 2 / 2, 0);  // half the stream's buffer, in 16-bit words
    if (s.channels == 2) s.spu2.assign(s.spu.size(), 0);
    else s.spu2.clear();
    fill_half(s, 0);
    fill_half(s, 1);
    s.half = 0;
    for (int c = 0; c < s.channels; ++c) {
        std::shared_ptr<snd::Voice>& v = c == 0 ? s.voice : s.voice2;
        v = std::make_shared<snd::Voice>();
        v->SetAsdr1(0x000f);  // the IRX's stream voices (0xa3d8 / 0xa430)
        v->SetAsdr2(0x1fc0);
        v->SetSample(c == 0 ? s.spu.data() : s.spu2.data());
        v->SetReverb(s.reverb);           // (the record's 0x100: the voice's VMIXE, 0xef8c / 0x1372c)
        p.AllocVoice(*v, s.group, 0x7f);  // (its SPU2 voice, 0xe948: the group's range; its core)
        v->KeyOn();
        if (c + 1 == s.channels) voice_apply(s);
        std::shared_ptr<snd::Voice> submitted = v;
        p.SubmitVoice(submitted);
    }
    s.started = true;  // the first buffer is in (host: at once)
}

// 0x2c: play / queue
// orig: (host) the IRX's 0xeacc
int32_t stream_play(snd::Player& p, const uint32_t* args) {
    const uint32_t loc1 = args[0], loc2 = args[1], w2 = args[2], w3 = args[3];
    const int32_t group = static_cast<int32_t>(args[4]);
    const uint32_t queue = args[5], flags = args[6];
    const int32_t vol = static_cast<int16_t>(w2 >> 16), pan = static_cast<int16_t>(w3 >> 16);
    const Part part = {loc1, w2 & 0xffff, (flags & 4) != 0};
    if (!st().up) return 0;
    if (loc2 != 0 && !quiet()) std::fprintf(stderr, "[989snd] stream: a second channel (sector 0x%x) not played (host: mono only)\n", loc2);
    if (queue != 0) {
        Stream* s = find(queue);
        if (s == nullptr && (flags & 0x10) != 0) return 0;  // 0xeb7c: else it starts as a new stream
    }
    if (queue != 0 && find(queue) != nullptr) {
        Stream* s = find(queue);
        s->queue.push_back(part);
        if (g_snd989_trace && !quiet()) std::fprintf(stderr, "[989snd] stream %08x: sector 0x%x queued (flags %x)\n", queue, loc1, flags);
        return 1;
    }
    Stream* s = nullptr;
    for (size_t i = 0; i < st().streams.size(); ++i) {
        if (st().streams[i].handle == 0) {
            s = &st().streams[i];
            s->handle = 0x04000000u | static_cast<uint32_t>(i) << 16 | ++s->serial;
            break;
        }
    }
    if (s == nullptr) return 0;
    s->vol = (vol * 128 - vol) >> 10;  // 0xed28
    s->pan = (static_cast<uint32_t>(pan + 2) < 2u) ? 0 : pan;
    s->group = group;
    s->paused = (flags & 1) != 0;
    s->group_paused = false;
    s->data_end = false;
    s->played = s->copied = 0;
    s->queue.clear();
    if (!part_open(*s, part)) {
        s->handle = 0;
        return 0;
    }
    s->reverb = (flags & 2) != 0;
    stream_start(p, *s);
    if (!quiet()) std::fprintf(stderr, "[989snd] stream %08x play: sector 0x%x vol %d pan %d group %d flags %x%s%s\n", s->handle, loc1, s->vol, s->pan, group,
                 flags, s->paused ? " (paused)" : "", s->channels == 2 ? " (stereo: two voices)" : "");
    return static_cast<int32_t>(s->handle);
}

// time in 1/1024 s of `samples` at the part's rate
// orig: (host) the arithmetic of the IRX's 0x1070c / 0x10860
int32_t time_of(uint64_t samples, uint32_t rate) {
    if (rate == 0) return 0;
    const uint32_t s = static_cast<uint32_t>(samples);
    return static_cast<int32_t>((s / rate << 10) + ((s % rate) << 10) / rate);
}
// the samples played of the part (host: whole SPU halves, an estimate of the IRX's +0x98 bytes)
// orig: (host)
uint64_t played_samples(const Stream& s) {
    const uint32_t b = static_cast<uint32_t>(s.played % (s.size == 0 ? 1 : s.size));
    return uint64_t{b >> 4} * 28;
}
}  // namespace

// orig: (host) the streams of an IOP: the game's (nullptr), or a new one for the host's mirror
Snd989Streams* snd989_streams(bool mirror) {
    if (!mirror) return &game_streams();
    Snd989Streams* s = new Snd989Streams;
    s->mirror = true;
    return s;
}

// orig: (host) the IRX's handle type (bits 24..28) of 0xcadc
bool snd989_is_stream_handle(uint32_t h) { return h != 0xffffffffu && ((h >> 24) & 0x1f) == 4; }

// The movie player's sound. The EE side 0x12f068 (command 0x3b) is called by the player 0x2ee540 with
// (0x400, 0x1000, volume 0x400, pan 0, group 5, mode 3): the IRX (0x9c90) keeps the volume as 0x400 * 127 >> 10 = 127,
// the pan 0 and the group 5; the start (0x3e -> 0xa2c0) sets, for a stereo track, the first voice's VOLL to the left
// pan volume and the second voice's VOLR to the right one, each through the group's master volume (0x16dcc) and >> 1,
// i.e. a stream's voice (stream_volume) with volume 127, pan 0, group 5.
// orig: (host) the IRX's 0xa2c0 volumes of the movie's voices
void snd989_movie_gain(float& left, float& right) {
    Stream s;
    s.vol = 127;
    s.pan = 0;
    s.group = 5;
    const snd::VolPair v = stream_volume(s);
    left = static_cast<float>(v.left) / 16384.0f;   // (the SPU2's non-sweep voice volume: register << 1, / 0x8000)
    right = static_cast<float>(v.right) / 16384.0f;
}

// orig: (host) 989snd's master volume of a group (command 0x09) applied to the stream voices
void snd989_stream_master_volume(Snd989Streams* io, uint32_t group, int32_t vol) {
    Use use(io);
    if (group >= st().master.size()) return;
    const int32_t clamped = vol < 0 ? 0 : (vol > 0x400 ? 0x400 : vol);
    if (st().master[group] == clamped) return;
    st().master[group] = clamped;
    for (Stream& s : st().streams)
        if (s.handle != 0 && s.group == static_cast<int32_t>(group)) voice_apply(s);
}

// orig: (host) 989snd's group pause / continue (commands 0x16 / 0x17, 0xcd2c / 0xce74) applied to the stream voices
void snd989_stream_group_pause(Snd989Streams* io, uint32_t mask, bool pause) {
    Use use(io);
    for (Stream& s : st().streams) {
        if (s.handle != 0 && s.group >= 0 && s.group < 32 && ((mask >> s.group) & 1u) != 0) {
            s.group_paused = pause;
            voice_apply(s);
        }
    }
}

// The stream commands, the IRX's handlers by the table 0x17bdc (see the file's head).
// orig: (host) the IRX's command dispatch 0x15d4 for the stream ids
bool snd989_stream_command(Snd989Streams* io, snd::Player& p, uint32_t id, const uint32_t* args, int32_t& result) {
    Use use(io);
    auto a = [&](int i) { return args[i]; };
    result = 0;
    switch (id) {
    case 0x00:  // the EE's stream status word
        st().status_addr = a(0);
        return true;
    case 0x2a: {  // 0xe1f0: streams, buffer size
        const uint32_t n = a(0);
        uint32_t size = a(1) / 0x1000;
        if (size < 2) size = 2;
        st().size = size * 0x1000;
        for (Stream& s : st().streams) stream_free(s, "init");
        st().streams.assign(n, Stream{});
        st().up = true;
        if (!quiet()) std::fprintf(stderr, "[989snd] streams up: %u of 0x%x bytes\n", n, st().size);
        result = 1;
        return true;
    }
    case 0x2c: result = stream_play(p, args); return true;
    case 0x13:
    case 0x14:
        if (!snd989_is_stream_handle(a(0))) return false;
        [[fallthrough]];
    case 0x2d:
    case 0x2e: {  // pause / continue
        if (Stream* s = find(a(0))) {
            s->paused = id == 0x2d || id == 0x13;
            voice_apply(*s);
            if (g_snd989_trace && !quiet()) std::fprintf(stderr, "[989snd] stream %08x %s\n", s->handle, s->paused ? "paused" : "continued");
        }
        return true;
    }
    case 0x2f:
    case 0x15:  // stop (0xfb30; 0x15 on a stream handle: 0xcfe8)
        if (id == 0x15 && !snd989_is_stream_handle(a(0))) return false;
        if (Stream* s = find(a(0))) stream_free(*s, id == 0x15 ? "0x15" : "0x2f");
        return true;
    case 0x19:  // still playing (0xb278): the handle while the record has it
        if (!snd989_is_stream_handle(a(0))) return false;
        result = find(a(0)) != nullptr ? static_cast<int32_t>(a(0)) : 0;
        return true;
    case 0x21: {  // set volume / pan (0xb428 -> 0x14354)
        if (!snd989_is_stream_handle(a(0))) return false;
        Stream* s = find(a(0));
        if (s == nullptr) return true;
        uint32_t f = a(1);
        if ((f & 6) == 6) f &= ~2u;
        if ((f & 1) != 0) {
            const int32_t v = static_cast<int32_t>(a(2));
            s->vol = v < 0 ? -v : ((v * 128 - v) >> 10);
            if (s->vol > 0x7f) s->vol = 0x7f;
        }
        if ((f & 2) != 0) s->pan = static_cast<int32_t>(a(3)) == -1 ? 0 : static_cast<int32_t>(a(3));
        voice_apply(*s);
        result = static_cast<int32_t>(s->handle);
        return true;
    }
    case 0x30:
    case 0x31:
    case 0x32: {  // played / length / left, 1/1024 s
        Stream* s = find(a(0));
        if (s == nullptr || s->rate == 0) return true;
        const int32_t played = time_of(played_samples(*s), s->rate), total = time_of(uint64_t{s->size} / 16 * 28, s->rate);
        result = id == 0x30 ? played : id == 0x31 ? total : total - played;
        return true;
    }
    case 0x34:  // stop all
        for (Stream& s : st().streams) stream_free(s, "0x34");
        return true;
    case 0x36: result = 1; return true;  // the reader idle (the host reads at once)
    case 0x37: return true;              // a read broken off (none in flight)
    case 0x38: {  // a disc read for the game: sector, count, EE address
        if (st().mirror) return true;  // (the EE's RAM is the game's IOP's to write)
        const bool ok = disc_read_ee(a(2), a(0), a(1));
        if (st().status_addr != 0) {
            ee_write<uint32_t>(st().status_addr + 0x10, ok ? 0u : 0xffffffffu);
            ee_write<uint32_t>(st().status_addr, 0);
        }
        return true;
    }
    case 0x4f: {  // started (0x108f8)
        Stream* s = find(a(0));
        result = s == nullptr ? -1 : (s->started ? 1 : 0);
        return true;
    }
    default: return false;
    }
}

// orig: (host) the IRX's SPU interrupt at a half's end waking the reader (0x116e8)
// orig: (host) snd989_stream.h
void snd989_dialog_gain(float gain) { g_dialog_gain.store(gain < 0.0f ? 0.0f : gain > 1.0f ? 1.0f : gain, std::memory_order_relaxed); }

void snd989_stream_update(Snd989Streams* io) {
    Use use(io);
    if (const float g = g_dialog_gain.load(std::memory_order_relaxed); g != st().dialog_gain) {  // (host: its voices follow)
        st().dialog_gain = g;
        for (Stream& s : st().streams)
            if (s.handle != 0 && s.group == 2) voice_apply(s);
    }
    for (Stream& s : st().streams) {
        if (s.handle == 0 || !s.voice) continue;
        if (s.voice->Dead()) {  // the end block played: the stream is over
            stream_free(s, "ended");
            continue;
        }
        const uint32_t half_words = static_cast<uint32_t>(s.spu.size()) / 2;
        const int h = s.voice->GetNax() >= half_words ? 1 : 0;
        if (h != s.half) {
            fill_half(s, s.half);
            s.played += half_words * 2;
            s.half = h;
        }
    }
}

// orig: (host)
void snd989_stream_reset(Snd989Streams* io) {
    Use use(io);
    for (Stream& s : st().streams) stream_free(s, "reset");
    st().streams.clear();
    st().up = false;
}

// (host, network play) the streams that play, for every machine to go on from the same place (snd989_iop_net_reset): the
// music then plays on through a state transfer, which stopped it and had the game start its track again (Daino, 15/12).
// Per stream: where its voice is in the data now (a whole ADPCM block), not the buffer's bytes. A stream in its last
// buffer, or one that has just gone on to a queued part, is left out: it ends there, as before
namespace {
struct NetStream {
    uint32_t index, handle, serial, flags;  // (1 paused, 2 paused by group, 4 reverb, 8 looped)
    int32_t vol, pan, group;
    uint32_t lsn, offset, cursor, queued;  // (then `queued` parts of 3 words)
    uint32_t played_lo, played_hi, copied_lo, copied_hi;
};
static_assert(sizeof(NetStream) == 15 * 4);
// where the voice is: the bytes of the stream's data before it, and those played of it by then (false: not told)
bool stream_at(const Stream& s, uint32_t& cursor, uint64_t& played, uint64_t& copied) {
    const uint32_t half_words = static_cast<uint32_t>(s.spu.size()) / 2;
    if (s.handle == 0 || !s.voice || s.voice->Dead() || s.data_end || half_words == 0 || s.size < 16) return false;
    const uint32_t nax = s.voice->GetNax(), half = half_words * 2;
    if (nax >= half_words * 2) return false;
    const int h = nax >= half_words ? 1 : 0;
    const uint32_t in = (nax - static_cast<uint32_t>(h) * half_words) / 8 * 16;  // (in its half, whole blocks)
    const bool turned = h != s.half;  // (into the other half since the last update, not filled behind it yet)
    const uint32_t ahead = (turned ? half : 2 * half) - in;  // the bytes read ahead of the voice
    if (s.cursor >= ahead) {
        cursor = s.cursor - ahead;
    } else {
        if (!s.part.loop || s.copied < ahead) return false;
        const uint32_t whole = s.size / 16 * 16;
        cursor = static_cast<uint32_t>((uint64_t{s.cursor} + uint64_t{whole} * (ahead / whole + 1) - ahead) % whole);
    }
    played = s.played + (turned ? half : 0) + in;
    copied = s.copied - ahead;
    return true;
}
}  // namespace

// orig: (none) — host, network play: see snd989_stream.h
void snd989_stream_net_state(Snd989Streams* io, std::vector<uint8_t>& out) {
    Use use(io);
    auto put = [&out](const void* p, size_t n) { out.insert(out.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n); };
    for (size_t i = 0; i < st().streams.size(); ++i) {
        const Stream& s = st().streams[i];
        uint32_t cursor = 0;
        uint64_t played = 0, copied = 0;
        if (!stream_at(s, cursor, played, copied)) continue;
        const NetStream n{static_cast<uint32_t>(i), s.handle, s.serial,
                          (s.paused ? 1u : 0u) | (s.group_paused ? 2u : 0u) | (s.reverb ? 4u : 0u) | (s.part.loop ? 8u : 0u),
                          s.vol, s.pan, s.group, s.part.lsn, s.part.offset, cursor, static_cast<uint32_t>(s.queue.size()),
                          static_cast<uint32_t>(played), static_cast<uint32_t>(played >> 32), static_cast<uint32_t>(copied),
                          static_cast<uint32_t>(copied >> 32)};
        put(&n, sizeof n);
        for (const Part& q : s.queue) {
            const uint32_t w[3] = {q.lsn, q.offset, q.loop ? 1u : 0u};
            put(w, sizeof w);
        }
    }
}

// The network's reset (snd989_iop_net_reset, Player::NetReset): every stream stopped and freed but those of `state`, which
// go on from their place; the system left up with as many slots of the same buffer size (command 0x2a's), its status word
// kept. snd989_stream_reset (the IOP's stop) takes the system down: a reset machine then answered no stream play
// (stream_play returns 0 while not up), and the network's two heroes hung in the first scene's dialog line
// (docs/multi-hero.md 39)
// orig: (none) — host, network play: see snd989_stream.h
void snd989_stream_net_restore(Snd989Streams* io, snd::Player& p, const uint8_t* state, size_t size) {
    Use use(io);
    std::vector<bool> kept(st().streams.size(), false);
    std::vector<std::pair<NetStream, std::deque<Part>>> in;
    for (size_t at = 0; at + sizeof(NetStream) <= size;) {
        NetStream n;
        std::memcpy(&n, state + at, sizeof n);
        at += sizeof n;
        if (n.queued > (size - at) / 12) break;
        std::deque<Part> queue;
        for (uint32_t q = 0; q < n.queued; ++q, at += 12) {
            uint32_t w[3];
            std::memcpy(w, state + at, sizeof w);
            queue.push_back({w[0], w[1], w[2] != 0});
        }
        if (n.index >= st().streams.size()) continue;
        // (what is heard, the mirror: the same track at the same place, within a second, just plays on)
        const Stream& s = st().streams[n.index];
        uint32_t cursor = 0;
        uint64_t played = 0, copied = 0;
        if (quiet() && s.handle == n.handle && s.part.lsn == n.lsn && s.part.offset == n.offset && stream_at(s, cursor, played, copied)) {
            const uint32_t apart = cursor > n.cursor ? cursor - n.cursor : n.cursor - cursor;
            kept[n.index] = apart / 16 * 28 <= s.rate;
        }
        in.emplace_back(n, std::move(queue));
    }
    for (size_t i = 0; i < st().streams.size(); ++i) {
        if (kept[i]) continue;
        stream_free(st().streams[i], "net reset");
        st().streams[i] = Stream{};
    }
    for (auto& [n, queue] : in) {
        Stream& s = st().streams[n.index];
        s.vol = n.vol, s.pan = n.pan, s.group = n.group;
        s.paused = (n.flags & 1) != 0, s.group_paused = (n.flags & 2) != 0;
        s.queue = std::move(queue);
        if (kept[n.index]) {
            voice_apply(s);
            continue;
        }
        s.handle = n.handle, s.serial = static_cast<uint16_t>(n.serial), s.reverb = (n.flags & 4) != 0;
        if (!part_open(s, {n.lsn, n.offset, (n.flags & 8) != 0})) {
            s.handle = 0;
            s.queue.clear();
            continue;
        }
        s.cursor = n.cursor;
        s.played = uint64_t{n.played_hi} << 32 | n.played_lo;
        s.copied = uint64_t{n.copied_hi} << 32 | n.copied_lo;
        stream_start(p, s);
        if (!quiet()) std::fprintf(stderr, "[989snd] stream %08x goes on from byte %u of %u (net reset)\n", s.handle, n.cursor, s.size);
    }
}

// (testing) the streams playing, as text: "group:sector[p]" per live stream (p: paused), in slot order
std::string snd989_stream_net_describe(Snd989Streams* io) {
    Use use(io);
    std::string out;
    char b[128];
    for (const Stream& s : st().streams) {
        if (s.handle == 0) continue;
        std::snprintf(b, sizeof b, " %x:g%d:%x:c%x:h%d:p%llx:k%llx%s%s", s.handle, s.group, s.part.lsn, s.cursor, s.half,
                      static_cast<unsigned long long>(s.played), static_cast<unsigned long long>(s.copied), s.data_end ? "e" : "",
                      (s.paused || s.group_paused) ? "p" : "");
        out += b;
    }
    return out;
}

std::string snd989_stream_describe(Snd989Streams* io) {
    Use use(io);
    std::string out;
    char b[48];
    for (const Stream& s : st().streams) {
        if (s.handle == 0) continue;
        std::snprintf(b, sizeof b, "%s%d:%x%s", out.empty() ? "" : " ", s.group, s.part.lsn, (s.paused || s.group_paused) ? "p" : "");
        out += b;
    }
    return out;
}

}  // namespace rac1
