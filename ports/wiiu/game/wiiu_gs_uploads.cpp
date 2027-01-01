// See wiiu_gs_uploads.h.
#include <ports/wiiu/game/wiiu_gs_uploads.h>

#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac1 {

namespace {
using gs::field;

enum Psm : uint32_t { CT32 = 0, CT24 = 1, CT16 = 2, CT16S = 0xa, T8 = 0x13, T4 = 0x14, T8H = 0x1b, T4HL = 0x24, T4HH = 0x2c };

constexpr size_t kPendMax = 1024;               // the uploads still to write at most: the oldest written past it
constexpr size_t kContentBytes = 12u << 20, kImageBytes = 16u << 20;  // what is kept at most (trim)
constexpr size_t kKnownMax = 48;                // the images of one texture
constexpr uint32_t kStillMin = 4096, kStillBlock = 128;  // an upload of whose bytes only a part may be read (number): from this size on, by blocks of this
constexpr uint32_t kStillAfter = 30;
constexpr size_t kPlacesMax = 16;

inline uint32_t rotl(uint32_t v, int n) { return v << n | v >> (32 - n); }

// orig: (host) `n` bytes at `p` (words, whole quadwords) mixed into `h`: each step a one-to-one map of the two words read and of the state
inline void mix(uint32_t h[2], const uint8_t* p, uint32_t n) {
    // ((2026-12-26) the lines asked for ahead: a menu's pictures, ~1 MB a frame, are read from far memory, and the reading waited for each of
    // them in turn. RAC1_WIIU_UPLOADS_AHEAD: how many bytes ahead, 0 none)
    static const uint32_t ahead = [] {
        const char* e = std::getenv("RAC1_WIIU_UPLOADS_AHEAD");
        return e != nullptr ? static_cast<uint32_t>(std::atoi(e)) : 0u;  // (measured on the console: 134 cycles a line read in a row without, 230 with it)
    }();
    const uint32_t* w = reinterpret_cast<const uint32_t*>(p);
    uint32_t a = h[0], b = h[1];
    for (uint32_t i = n / 16; i != 0; --i, w += 4) {
        if (ahead != 0 && (reinterpret_cast<uintptr_t>(w) & 16u) == 0) __asm__ volatile("dcbt %0, %1" : : "b"(w), "r"(ahead));
        a = rotl(a ^ w[0], 11) * 0x9E3779B1u + b;
        b = rotl(b ^ w[1], 17) * 0x85EBCA77u + a;
        a = rotl(a ^ w[2], 13) * 0xC2B2AE3Du + b;
        b = rotl(b ^ w[3], 19) * 0x27D4EB2Fu + a;
    }
    h[0] = a;
    h[1] = b;
}

uint32_t bits_of(uint32_t psm) {
    switch (psm) {
    case CT32: return 32;
    case CT24: return 24;
    case CT16: case CT16S: return 16;
    case T8: case T8H: return 8;
    case T4: case T4HL: case T4HH: return 4;
    default: return 0;
    }
}

// a column's size in pixels
uint32_t column_w(uint32_t psm) { return psm == T8 || psm == CT16 || psm == CT16S ? 16 : psm == T4 ? 32 : 8; }
uint32_t column_h(uint32_t psm) { return psm == T8 || psm == T4 ? 4 : 2; }
uint32_t column_at(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    const uint32_t a = psm == T8 ? gs::LocalMemory::addr8(bp, bw, x, y) : psm == T4 ? gs::LocalMemory::addr4(bp, bw, x, y) >> 1 :
                       psm == CT16 || psm == CT16S ? gs::LocalMemory::addr16(bp, bw, x, y, psm == CT16S) : gs::LocalMemory::addr32(bp, bw, x, y);
    return a / 64;
}

// The order of a column's pixels in its 64 bytes, a format each: the byte a pixel begins at (of a 4-bit one: which half byte), rows of the column's
// width; the 8- and 4-bit ones by the column's place in its block. (From the addresses themselves, gs_memory.cpp.)
struct Orders {
    uint8_t w32[16], h16[32], b8[4][64], n4[4][128];
    Orders() {
        for (uint32_t y = 0; y < 2; ++y) {
            for (uint32_t x = 0; x < 8; ++x) w32[y * 8 + x] = static_cast<uint8_t>(gs::LocalMemory::addr32(0, 1, x, y) & 63);
            for (uint32_t x = 0; x < 16; ++x) h16[y * 16 + x] = static_cast<uint8_t>(gs::LocalMemory::addr16(0, 1, x, y, false) & 63);
        }
        for (uint32_t c = 0; c < 4; ++c)
            for (uint32_t y = 0; y < 4; ++y) {
                for (uint32_t x = 0; x < 16; ++x) b8[c][y * 16 + x] = static_cast<uint8_t>(gs::LocalMemory::addr8(0, 2, x, c * 4 + y) & 63);
                for (uint32_t x = 0; x < 32; ++x) n4[c][y * 32 + x] = static_cast<uint8_t>(gs::LocalMemory::addr4(0, 2, x, c * 4 + y) & 127);
            }
    }
};
const Orders& orders() {
    static const Orders o;
    return o;
}

// orig: (host) the memory's columns (64 bytes each) under the pixels [x0, x0 + w) x [y0, y0 + h) of a buffer: those covered whole, and in part
void columns(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, std::vector<uint16_t>& whole, std::vector<uint16_t>& part) {
    const uint32_t cw = column_w(psm), ch = column_h(psm);
    const bool all = psm == CT32 || psm == CT16 || psm == CT16S || psm == T8 || psm == T4;  // (the others: some of its bits)
    for (uint32_t cy = y0 / ch * ch; cy < y0 + h; cy += ch)
        for (uint32_t cx = x0 / cw * cw; cx < x0 + w; cx += cw) {
            const uint32_t u = column_at(psm, bp, bw, cx, cy);
            const bool f = all && cx >= x0 && cx + cw <= x0 + w && cy >= y0 && cy + ch <= y0 + h;
            (f ? whole : part).push_back(static_cast<uint16_t>(u));
        }
    for (std::vector<uint16_t>* v : {&whole, &part}) {
        std::sort(v->begin(), v->end());
        v->erase(std::unique(v->begin(), v->end()), v->end());
    }
}

uint32_t word_at(const uint8_t* p, uint32_t i) {
    uint32_t v;
    std::memcpy(&v, p + 4 * i, 4);
    return v;
}
uint32_t half_at(const uint8_t* p, uint32_t i) {
    uint16_t v;
    std::memcpy(&v, p + ((2 * i) ^ EE_HALF_SWIZZLE), 2);
    return v;
}
}  // namespace

GsUploads::GsUploads() : mem_(gs::local_memory()) {
    if (const char* e = std::getenv("RAC1_WIIU_UPLOADS"); e != nullptr) mode_ = std::atoi(e);
    if (mode_ == 0) return;
    ids_.assign(kUnits, 0);
    bits_.assign(kUnits / 32, 0);
    dirty_ = true;
    if (mode_ == 2) shadow_ = std::make_unique<gs::LocalMemory>();
    if (const char* e = std::getenv("RAC1_WIIU_UPLOADS_JOIN"); e != nullptr) join_ = std::atoi(e) != 0;
    if (const char* e = std::getenv("RAC1_WIIU_UPLOADS_STILL"); e != nullptr) still_ = std::atoi(e);
}

// every column's number a new one: what the memory holds is not known here
// orig: (host)
void GsUploads::fresh() {
    dirty_ = false;
    if (undo_)
        for (uint32_t u = 0; u < kUnits; ++u) undo_ids_.push_back({static_cast<uint16_t>(u), ids_[u]});
    fresh_ = next_id_;
    for (uint32_t& id : ids_) id = next_id_++;
    ++stamp_;
}

inline void GsUploads::set(uint32_t u, uint32_t id) {
    if (undo_) undo_ids_.push_back({static_cast<uint16_t>(u), ids_[u]});
    ids_[u] = id;
}

void GsUploads::begin(const uint8_t* lo, const uint8_t* hi) {
    if (mode_ == 0) return;
    lo_ = lo;
    hi_ = hi;
    ++reading_;
    if (mem_.generation() != gen_) {  // (the game's own transfers: after a settle)
        ++st_.outside;
        if (live_ != 0) {
            static int told = 0;
            if (told++ < 4) std::printf("[uploads] the local memory written with %zu uploads still to write\n", live_);
            write_all();
        }
        gen_ = mem_.generation();
        dirty_ = true;
        if (shadow_ != nullptr) shadow_->set_bytes(mem_.bytes());
    }
    if (next_id_ > 0xf0000000u || shapes_.size() > 4000 || textures_.size() > 4000) {  // (the numbers used up, or too many places: from the start)
        std::printf("[uploads] reading %u: started again (%zu shapes, %zu textures, number %08x)\n", reading_, shapes_.size(), textures_.size(), next_id_);
        forget();
        next_id_ = 1;
    }
    if (reading_ % 64 == 0) trim();
}

void GsUploads::end() {
    if (mode_ == 0) return;
    if (open_ && got_ != 0) straight();
    if (shadow_ != nullptr && reading_ % 64 == 0) {
        write_all();
        ++st_.compared;
        if (std::memcmp(mem_.vram(), shadow_->vram(), 4u << 20) != 0) {
            ++st_.bad;
            uint32_t at = 0, n = 0;
            for (uint32_t i = 0; i < (4u << 20); ++i)
                if (mem_.vram()[i] != shadow_->vram()[i] && n++ == 0) at = i;
            std::printf("[uploads] reading %u: the memory differs in %u bytes, the first at %06x\n", reading_, n, at);
        }
    }
    if (reading_ - reported_ >= 600) report();
}

void GsUploads::report() {
    const double n = reading_ - reported_;
    reported_ = reading_;
    auto d = [&](uint64_t Stats::*m) { return static_cast<double>(st_.*m - st0_.*m) / n; };
    std::printf("[uploads] a reading: %.1f uploads (%.1f KB; %.2f new, %.1f over others, %.1f of parts of columns, %.2f written as they came), %.1f textures asked for (%.1f the last ones, "
                "%.1f unchanged, %.1f known), %.2f made from uploads, %.2f from several or in another format, %.2f from the memory (%.2f uploads written for them, %.1f KB); outside transfers %.2f, settled %.2f; kept: %zu shapes, "
                "%.1f MB of contents, %.1f MB of images, %zu to write; %.1f uploads as they were by one part in eight (%.1f KB not read)%s",
                d(&Stats::uploads), d(&Stats::bytes) / 1024.0, d(&Stats::fresh), d(&Stats::moved), d(&Stats::parts), d(&Stats::straight), d(&Stats::lookups), d(&Stats::quick),
                d(&Stats::same), d(&Stats::known), d(&Stats::direct), d(&Stats::joined), d(&Stats::decoded), d(&Stats::written), d(&Stats::written_bytes) / 1024.0, d(&Stats::outside), d(&Stats::settled),
                shapes_.size(), static_cast<double>(content_bytes_) / 1048576.0, static_cast<double>(image_bytes_) / 1048576.0, live_, d(&Stats::still), d(&Stats::unread) / 1024.0,
                shadow_ != nullptr || still_ == 2 ? "" : "\n");
    if (still_ == 2) std::printf("; %llu changes seen late%s", static_cast<unsigned long long>(st_.missed), shadow_ != nullptr ? "" : "\n");
    if (shadow_ != nullptr) std::printf("; compared %llu, differing %llu\n", static_cast<unsigned long long>(st_.compared), static_cast<unsigned long long>(st_.bad));
    st0_ = st_;
}

GsUploads::Shape& GsUploads::shape(uint64_t bb, uint64_t pos, uint64_t rg) {
    std::unique_ptr<Shape>& e = shapes_[Key{bb, pos, rg}];
    if (e != nullptr) return *e;
    e = std::make_unique<Shape>();
    Shape& s = *e;
    s.bb = bb;
    s.pos = pos;
    s.rg = rg;
    s.bp = field(bb, 32, 14);
    s.bw = field(bb, 48, 6);
    s.psm = field(bb, 56, 6);
    s.x = field(pos, 32, 11);
    s.y = field(pos, 48, 11);
    s.w = field(rg, 0, 12);
    s.h = field(rg, 32, 12);
    const uint32_t bits = s.w * s.h * bits_of(s.psm);
    if (bits == 0 || bits % 8 != 0 || s.x + s.w > 2048 || s.y + s.h > 2048) return s;  // (bytes 0: written as it comes)
    s.bytes = bits / 8;
    columns(s.psm, s.bp, s.bw, s.x, s.y, s.w, s.h, s.units, s.parts);
    s.lo = kUnits;
    for (const std::vector<uint16_t>* v : {&s.units, &s.parts})
        if (!v->empty()) {
            s.lo = std::min<uint32_t>(s.lo, v->front());
            s.hi = std::max<uint32_t>(s.hi, v->back() + 1u);
        }
    return s;
}

constexpr uint32_t kSeed[2] = {0x243F6A88u, 0x85A308D3u};

// orig: (host) the transfer's bytes, 128 at a time, mixed into eight numbers by turns; `only` >= 0: into that one alone, the others' bytes not read
void GsUploads::lanes(uint32_t q[kLanes][2], int only) const {
    uint32_t at = 0;
    for (const auto& p : pieces_) {
        const uint8_t* b = p.first;
        for (uint32_t left = p.second, n; left != 0; b += n, at += n, left -= n) {
            const uint32_t lane = at / kStillBlock % kLanes, in = at % kStillBlock;
            if (only < 0 || lane == static_cast<uint32_t>(only)) {
                n = std::min(left, kStillBlock - in);
                mix(q[lane], b, n);
            } else {
                n = std::min(left, (static_cast<uint32_t>(only) + kLanes - lane) % kLanes * kStillBlock - in);
            }
        }
    }
}

// orig: (host) the number of the transfer under way, whole. The pieces are all there until the reading's end
uint64_t GsUploads::number(Shape& s) {
    uint32_t h[2] = {kSeed[0], kSeed[1]};
    if (got_ < kStillMin) {
        for (const auto& p : pieces_) mix(h, p.first, p.second);
        return static_cast<uint64_t>(h[0]) << 32 | h[1];
    }
    Place* was = nullptr;
    bool same = false;
    uint64_t from = pieces_.size();
    const bool placed = still_ != 0 && held_.empty();
    if (placed) {
        for (const auto& p : pieces_) from = (from ^ reinterpret_cast<uintptr_t>(p.first)) * 0x9E3779B97F4A7C15ull + p.second;
        for (Place& p : s.places)
            if (p.from == from) {
                was = &p;
                break;
            }
        // (only while what it was is still kept, trim: a content made here is made of bytes all read)
        const auto kept = [was](const std::unique_ptr<Content>& c) { return c->hash == was->hash; };
        if (was != nullptr && was->same >= kStillAfter && std::any_of(s.contents.begin(), s.contents.end(), kept)) {
            const uint32_t lane = was->turn++ % kLanes;
            uint32_t q[kLanes][2];
            q[lane][0] = kSeed[0], q[lane][1] = kSeed[1];
            lanes(q, static_cast<int>(lane));
            same = q[lane][0] == was->lanes[lane][0] && q[lane][1] == was->lanes[lane][1];
            if (same) {
                ++st_.still;
                st_.unread += got_ - got_ / kLanes;
                was->last = reading_;
                if (still_ != 2) return was->hash;
            }
        }
    }
    uint32_t q[kLanes][2];
    for (auto& l : q) l[0] = kSeed[0], l[1] = kSeed[1];
    lanes(q, -1);
    mix(h, reinterpret_cast<const uint8_t*>(q), sizeof q);
    const uint64_t hash = static_cast<uint64_t>(h[0]) << 32 | h[1];
    if (!placed) return hash;
    if (same && hash != was->hash && st_.missed++ < 8)
        std::printf("[uploads] reading %u: an upload of %u bytes to bp %u (%ux%u, psm %02x) has changed, not where it was looked at\n", reading_, got_, s.bp, s.w, s.h, s.psm);
    if (was == nullptr) {
        if (s.places.size() < kPlacesMax) s.places.emplace_back();
        was = &s.places.back();
        for (Place& p : s.places)
            if (p.last < was->last) was = &p;
        *was = Place{};
        was->from = from;
    }
    was->same = was->hash == hash ? was->same + 1 : 0;
    was->hash = hash;
    was->last = reading_;
    std::memcpy(was->lanes, q, sizeof q);
    return hash;
}

// the transfer under way as a content of its shape: one met before, or a new one
// orig: (host)
GsUploads::Content& GsUploads::content(Shape& s) {
    const uint64_t hash = number(s);
    for (size_t i = 0; i < s.contents.size(); ++i)
        if (s.contents[i]->hash == hash) {
            if (i != 0) std::rotate(s.contents.begin(), s.contents.begin() + static_cast<long>(i), s.contents.begin() + static_cast<long>(i) + 1);
            return *s.contents.front();
        }
    ++st_.fresh;
    auto c = std::make_unique<Content>();
    c->hash = hash;
    c->shape = &s;
    c->id = next_id_;
    next_id_ += static_cast<uint32_t>(s.units.size() + s.parts.size());
    c->px.reserve(got_);
    for (const auto& p : pieces_) c->px.insert(c->px.end(), p.first, p.first + p.second);
    content_bytes_ += c->px.size();
    by_id_[c->id] = c.get();
    s.contents.insert(s.contents.begin(), std::move(c));
    return *s.contents.front();
}

// the content where its shape says: its columns' numbers, and the upload among those still to write (not when it is there already)
// orig: (host)
void GsUploads::commit(Shape& s, Content& c) {
    c.last = reading_;
    bool changed = false;
    uint32_t id = c.id;
    for (const uint16_t u : s.units) {
        if (ids_[u] != id) {
            set(u, id);
            changed = true;
        }
        ++id;
    }
    for (const uint16_t u : s.parts) {
        const uint32_t old = ids_[u];
        const auto top = part_top_.find(old);
        if (top == part_top_.end() || top->second != id) {
            ++st_.parts;
            const auto at = part_ids_.try_emplace(static_cast<uint64_t>(old) << 32 | id, next_id_);
            if (at.second) part_top_[next_id_++] = id;
            set(u, at.first->second);
            changed = true;
        }
        ++id;
    }
    if (!changed) return;
    ++st_.moved;
    ++stamp_;
    if (s.pend >= 0) {
        pend_[static_cast<size_t>(s.pend)] = Pend{};  // (its pixels written over by this one: never read)
        --live_;
    }
    if (pend_.size() >= 2 * live_ + 256) {  // (the places given up)
        size_t n = 0;
        for (const Pend& p : pend_)
            if (p.s != nullptr) {
                p.s->pend = static_cast<int32_t>(n);
                pend_[n++] = p;
            }
        pend_.resize(n);
    }
    s.pend = static_cast<int32_t>(pend_.size());
    pend_.push_back(Pend{&s, &c, false});
    ++live_;
    if (live_ > kPendMax)
        for (size_t i = 0; i < pend_.size(); ++i)
            if (pend_[i].s != nullptr) {
                apply(i);
                break;
            }
}

// orig: (host) the upload `i` of those still to write, written
void GsUploads::apply(size_t i) {
    const Pend p = pend_[i];
    mem_.transfer_start();
    mem_.transfer_data(p.s->bb, p.s->pos, p.s->rg, p.c->px.data(), static_cast<uint32_t>(p.c->px.size()));
    mem_.transfer_stop();
    gen_ = mem_.generation();
    p.s->pend = -1;
    pend_[i] = Pend{};
    --live_;
    ++st_.written;
    st_.written_bytes += p.c->px.size();
}

void GsUploads::write_all() {
    for (size_t i = 0; live_ != 0 && i < pend_.size(); ++i)
        if (pend_[i].s != nullptr) apply(i);
    pend_.clear();
}

// the columns `need` as the GS would hold them: the uploads still to write that touch them written, with every older one those touch
// orig: (host)
void GsUploads::bring(const std::vector<uint16_t>& need) {
    if (live_ == 0) return;
    std::fill(bits_.begin(), bits_.end(), 0u);
    uint32_t lo = kUnits, hi = 0;
    auto add = [&](const std::vector<uint16_t>& v) {
        for (const uint16_t u : v) {
            bits_[u / 32] |= 1u << (u % 32);
            lo = std::min<uint32_t>(lo, u);
            hi = std::max<uint32_t>(hi, u + 1u);
        }
    };
    auto touches = [&](const std::vector<uint16_t>& v) {
        for (const uint16_t u : v)
            if ((bits_[u / 32] >> (u % 32) & 1u) != 0) return true;
        return false;
    };
    add(need);
    bool any = false;
    for (size_t i = pend_.size(); i-- > 0;) {
        Pend& p = pend_[i];
        if (p.s == nullptr || p.s->hi <= lo || p.s->lo >= hi || !(touches(p.s->units) || touches(p.s->parts))) continue;
        p.take = any = true;
        add(p.s->units);
        add(p.s->parts);
    }
    if (!any) return;
    for (size_t i = 0; i < pend_.size(); ++i)
        if (pend_[i].s != nullptr && pend_[i].take) apply(i);
}

// orig: (host) the transfer under way written into the local memory, what came of it and what will: one that is not known by its content
void GsUploads::straight() {
    write_all();
    ++st_.straight;
    mem_.transfer_start();
    for (const auto& p : pieces_) mem_.transfer_data(os_->bb, os_->pos, os_->rg, p.first, p.second);
    gen_ = mem_.generation();
    through_ = true;
    dirty_ = true;
    pieces_.clear();
}

void GsUploads::transfer_start() {
    if (mode_ == 0) {
        mem_.transfer_start();
        return;
    }
    if (open_ && !through_ && got_ != 0) straight();  // (one left before its end)
    if (shadow_ != nullptr) shadow_->transfer_start();
    if (through_) mem_.transfer_stop();
    open_ = true;
    through_ = false;
    os_ = nullptr;
    got_ = 0;
    pieces_.clear();
    held_.clear();
}

void GsUploads::transfer_stop() {
    if (mode_ == 0) {
        mem_.transfer_stop();
        return;
    }
    if (open_ && !through_ && got_ != 0) straight();
    if (through_) mem_.transfer_stop();
    if (shadow_ != nullptr) shadow_->transfer_stop();
    open_ = through_ = false;
}

void GsUploads::transfer_data(uint64_t bb, uint64_t pos, uint64_t rg, const uint8_t* p, uint32_t n) {
    if (mode_ == 0) {
        mem_.transfer_data(bb, pos, rg, p, n);
        return;
    }
    if (shadow_ != nullptr) shadow_->transfer_data(bb, pos, rg, p, n);
    if (!open_ || n == 0) return;
    if (!through_) {
        if (os_ == nullptr) os_ = &shape(bb, pos, rg);
        if (os_->w == 0 || os_->h == 0) {
            os_ = nullptr;
            return;
        }
        if (os_->bytes == 0 || os_->bb != bb || os_->pos != pos || os_->rg != rg) straight();
    }
    if (through_) {
        mem_.transfer_data(bb, pos, rg, p, n);
        gen_ = mem_.generation();
        dirty_ = true;
        return;
    }
    const uint32_t take = std::min(n, ((os_->bytes + 15u) & ~15u) - got_);
    const uint8_t* q = p;
    if (!(p >= lo_ && p + take <= hi_)) {  // (its bytes gone after this call)
        if (got_ + take < os_->bytes) {
            held_.emplace_back(p, p + take);
            q = held_.back().data();
        }
    }
    pieces_.push_back({q, take});
    got_ += take;
    if (got_ < os_->bytes) return;
    ++st_.uploads;
    st_.bytes += got_;
    if (dirty_) fresh();
    open_ = false;
    commit(*os_, content(*os_));
    pieces_.clear();
}

GsUploads::Texture& GsUploads::texture(uint64_t tex0, uint64_t texa) {
    const auto k = gs::LocalMemory::texture_key(tex0, texa);
    std::unique_ptr<Texture>& e = textures_[Key{k.first, k.second, 0}];
    if (e != nullptr) return *e;
    e = std::make_unique<Texture>();
    Texture& t = *e;
    t.tex0 = tex0;
    t.texa = texa;
    const uint32_t psm = field(tex0, 20, 6);
    const uint32_t w = 1u << std::min(10u, field(tex0, 26, 4)), h = 1u << std::min(10u, field(tex0, 30, 4));
    std::vector<uint16_t> part;
    columns(psm, field(tex0, 0, 14), field(tex0, 14, 6), 0, 0, w, h, t.units, part);
    t.units.insert(t.units.end(), part.begin(), part.end());
    std::sort(t.units.begin(), t.units.end());
    t.units.erase(std::unique(t.units.begin(), t.units.end()), t.units.end());
    t.clut = static_cast<uint32_t>(t.units.size());
    const bool eight = psm == T8 || psm == T8H, four = psm == T4 || psm == T4HL || psm == T4HH;
    if (eight || four) {
        const uint32_t cpsm = field(tex0, 51, 4);
        std::vector<uint16_t> whole;
        part.clear();
        columns(cpsm == CT32 ? CT32 : cpsm == CT16S ? CT16S : CT16, field(tex0, 37, 14), 1, 0, 0, eight ? 16 : 8, eight ? 16 : 2, whole, part);
        whole.insert(whole.end(), part.begin(), part.end());
        std::sort(whole.begin(), whole.end());
        whole.erase(std::unique(whole.begin(), whole.end()), whole.end());
        t.units.insert(t.units.end(), whole.begin(), whole.end());
    }
    return t;
}

// orig: (host) the numbers of the columns a texture reads, as one
uint64_t GsUploads::signature(const Texture& t) const {
    uint32_t a = 0x13198A2Eu, b = 0x03707344u;
    const uint32_t* const ids = ids_.data();
    for (const uint16_t u : t.units) {
        a = rotl(a ^ ids[u], 11) * 0x9E3779B1u + b;
        b = rotl(b, 7) ^ a;
    }
    return static_cast<uint64_t>(a) << 32 | b;
}

// orig: (host) the content all of these columns come from, each where it put it; null: none, or not alone
const GsUploads::Content* GsUploads::whole(const uint16_t* u, uint32_t n) const {
    if (n == 0) return nullptr;
    auto it = by_id_.upper_bound(ids_[u[0]]);
    if (it == by_id_.begin()) return nullptr;
    const Content* const c = (--it)->second;
    const std::vector<uint16_t>& su = c->shape->units;
    size_t k = 0;
    for (uint32_t i = 0; i < n; ++i) {
        while (k < su.size() && su[k] < u[i]) ++k;
        if (k == su.size() || su[k] != u[i] || ids_[u[i]] != c->id + k) return nullptr;
    }
    return c;
}

// orig: (host) testing (RAC1_WIIU_UPLOADS_LOG: how many): a texture that had to be decoded from the local memory, and what lies in the columns it reads
void GsUploads::explain(const Texture& t) const {
    std::printf("[uploads] reading %u: texture bp %u bw %u psm %02x %ux%u, palette %u psm %x csa %u, texa %llx, from the memory:", reading_, field(t.tex0, 0, 14), field(t.tex0, 14, 6),
                field(t.tex0, 20, 6), 1u << field(t.tex0, 26, 4), 1u << field(t.tex0, 30, 4), field(t.tex0, 37, 14), field(t.tex0, 51, 4), field(t.tex0, 56, 5),
                static_cast<unsigned long long>(t.texa));
    for (int k = 0; k < 2; ++k) {
        std::vector<std::pair<const Content*, uint32_t>> in;  // (null: not an upload's own column)
        for (size_t i = k == 0 ? 0 : t.clut; i < (k == 0 ? t.clut : t.units.size()); ++i) {
            const uint32_t id = ids_[t.units[i]];
            auto it = by_id_.upper_bound(id);
            const Content* c = it == by_id_.begin() ? nullptr : (--it)->second;
            if (c != nullptr && id - c->id >= c->shape->units.size() + c->shape->parts.size()) c = nullptr;
            const auto at = std::find_if(in.begin(), in.end(), [c](const auto& e) { return e.first == c; });
            if (at != in.end()) ++at->second;
            else in.emplace_back(c, 1u);
        }
        std::printf("%s", k == 0 ? " texels" : "; palette");
        for (size_t i = 0; i < in.size() && i < 12; ++i) {
            const Content* const c = in[i].first;
            if (c == nullptr) std::printf(" [%u of none]", in[i].second);
            else
                std::printf(" [%u of %zu+%zu: bp %u bw %u psm %02x %u,%u %ux%u%s]", in[i].second, c->shape->units.size(), c->shape->parts.size(), c->shape->bp, c->shape->bw, c->shape->psm,
                            c->shape->x, c->shape->y, c->shape->w, c->shape->h, c->shape->pend >= 0 ? "" : " written");
        }
        if (in.size() > 12) std::printf(" and %zu more", in.size() - 12);
    }
    std::printf("\n");
}

// The image of a texture read from the uploads it is made of: the texels from one, its palette from one, both where it reads them; null: not
// so (the local memory's decode then, gs_memory.cpp texture_at_kick, whose pixels these are)
// orig: (host)
GsUploads::Image GsUploads::made(const Texture& t) {
    const uint32_t psm = field(t.tex0, 20, 6), tbp = field(t.tex0, 0, 14), tbw = field(t.tex0, 14, 6);
    const uint32_t w = 1u << std::min(10u, field(t.tex0, 26, 4)), h = 1u << std::min(10u, field(t.tex0, 30, 4));
    if (psm != T8 && psm != T4 && psm != CT32 && psm != CT24 && psm != CT16 && psm != CT16S) return nullptr;
    const Content* const c = whole(t.units.data(), t.clut);
    if (c == nullptr) return nullptr;
    const Shape& s = *c->shape;
    const bool pal = psm == T8 || psm == T4;
    const uint32_t row0 = std::max(1u, pal ? tbw / 2 : tbw), row1 = std::max(1u, pal ? s.bw / 2 : s.bw);
    // (a 24-bit texture is sent as 32-bit pixels, their top byte not read: the ocean's and the lava's, blended anew every frame. Read back from
    // the local memory it cost 1-3 ms a frame, 6 with two of them: the uploads around it had to be written there first)
    if (s.psm != (psm == CT24 ? CT32 : psm) || s.bp != tbp || s.x != 0 || s.y != 0 || s.w < w || s.h < h || row0 != row1) return nullptr;
    const uint32_t ta0 = field(t.texa, 0, 8), aem = field(t.texa, 15, 1), ta1 = field(t.texa, 32, 8);
    auto c16 = [&](uint32_t v) {
        const uint32_t r = (v & 0x1f) << 3, g = ((v >> 5) & 0x1f) << 3, b = ((v >> 10) & 0x1f) << 3;
        uint32_t a = (v & 0x8000) ? ta1 : ta0;
        if (aem && (v & 0x7fff) == 0 && !(v & 0x8000)) a = 0;
        return r | (g << 8) | (b << 16) | (a << 24);
    };
    uint32_t clut[256];
    if (pal) {
        const Content* const p = whole(t.units.data() + t.clut, static_cast<uint32_t>(t.units.size()) - t.clut);
        if (p == nullptr) return nullptr;
        const uint32_t cbp = field(t.tex0, 37, 14), cpsm = field(t.tex0, 51, 4);
        const uint32_t cf = cpsm == CT32 ? CT32 : cpsm == CT16S ? CT16S : CT16;
        const Shape& q = *p->shape;
        if (q.psm != cf || q.bp != cbp || q.x != 0 || q.y != 0 || q.w < (psm == T8 ? 16u : 8u) || q.h < (psm == T8 ? 16u : 2u)) return nullptr;
        for (uint32_t raw = 0; raw < (psm == T8 ? 256u : 16u); ++raw) {
            const uint32_t j = psm == T8 ? (raw & 0xe7) | ((raw & 0x08) << 1) | ((raw & 0x10) >> 1) : (raw & 7) | (raw >> 3) << 4;  // (CSM1: x the low four bits, y the others)
            const uint32_t i = (j >> 4) * q.w + (j & 0xf);
            clut[raw] = cf == CT32 ? word_at(p->px.data(), i) : c16(half_at(p->px.data(), i));
        }
    }
    auto img = std::make_shared<gs::TexImage>();
    img->id = 2ull << 60 | ++images_;
    img->w = static_cast<int>(w);
    img->h = static_cast<int>(h);
    img->px.resize(static_cast<size_t>(w) * h);
    const uint8_t* const px = c->px.data();
    uint32_t* out = img->px.data();
    for (uint32_t y = 0; y < h; ++y, out += w) {
        const uint32_t at = y * s.w;
        if (psm == T8)
            for (uint32_t x = 0; x < w; ++x) out[x] = clut[px[(at + x) ^ EE_BYTE_SWIZZLE]];
        else if (psm == T4)
            for (uint32_t x = 0; x < w; ++x) out[x] = clut[px[((at + x) >> 1) ^ EE_BYTE_SWIZZLE] >> (((at + x) & 1) * 4) & 0xf];
        else if (psm == CT32) std::memcpy(out, px + 4 * at, 4 * static_cast<size_t>(w));
        else if (psm == CT24)
            for (uint32_t x = 0; x < w; ++x) {
                const uint32_t v = word_at(px, at + x) & 0xffffffu;
                out[x] = v | (aem != 0 && v == 0 ? 0u : ta0 << 24);
            }
        else
            for (uint32_t x = 0; x < w; ++x) out[x] = c16(half_at(px, at + x));
    }
    return img;
}

// orig: (host) the content a column's number is of (`last`: the one of the number before); null: of none, or of an upload that covers the column in part
const GsUploads::Content* GsUploads::content_at(uint32_t id, const Content* last) const {
    if (last != nullptr && id - last->id < last->shape->units.size()) return last;
    auto it = by_id_.upper_bound(id);
    if (it == by_id_.begin()) return nullptr;
    const Content* const c = (--it)->second;
    return id - c->id < c->shape->units.size() ? c : nullptr;
}

// orig: (host) the column `u` in the upload that lies there (`c`: which; at first the one of the column before): its first pixel, -1: not of one
int32_t GsUploads::column_in(uint32_t u, const Content*& c) {
    const uint32_t id = ids_[u];
    if ((c = content_at(id, c)) == nullptr) return -1;
    Shape& s = *c->shape;
    if (s.joins < 0) {  // (where in the upload each column is: made when first asked for)
        s.at.assign(s.units.size(), 0xffffffffu);
        s.joins = 1;
        const uint32_t cw = column_w(s.psm), ch = column_h(s.psm);
        for (uint32_t y = (s.y + ch - 1) / ch * ch; y + ch <= s.y + s.h; y += ch)
            for (uint32_t x = (s.x + cw - 1) / cw * cw; x + cw <= s.x + s.w; x += cw) {
                const auto i = std::lower_bound(s.units.begin(), s.units.end(), column_at(s.psm, s.bp, s.bw, x, y)) - s.units.begin();
                uint32_t& at = s.at[static_cast<size_t>(i)];
                if (at != 0xffffffffu) s.joins = 0;
                at = (x - s.x) | (y - s.y) << 16;
            }
    }
    const uint32_t at = s.at[id - c->id];
    return s.joins == 0 ? -1 : static_cast<int32_t>((at >> 16) * s.w + (at & 0xffffu));
}

// orig: (host) the 64 bytes of the column `u` that begins at the pixel `i` of the upload `c` (in `buf`, as words: the PS2's byte n at n ^ EE_BYTE_SWIZZLE)
const uint32_t* GsUploads::column(uint32_t u, const Content& c, uint32_t i, uint32_t* buf) {
    const Shape& s = *c.shape;
    const Orders& o = orders();
    const uint8_t* const px = c.px.data();
    uint8_t* const b = reinterpret_cast<uint8_t*>(buf);
    switch (s.psm) {
    case CT32:
        for (uint32_t y = 0; y < 2; ++y, i += s.w)
            for (uint32_t x = 0; x < 8; ++x) buf[o.w32[y * 8 + x] >> 2] = word_at(px, i + x);
        break;
    case CT16: case CT16S:
        for (uint32_t y = 0; y < 2; ++y, i += s.w)
            for (uint32_t x = 0; x < 16; ++x) {
                const uint16_t v = static_cast<uint16_t>(half_at(px, i + x));
                std::memcpy(b + (o.h16[y * 16 + x] ^ EE_HALF_SWIZZLE), &v, 2);
            }
        break;
    case T8:
        for (uint32_t y = 0; y < 4; ++y, i += s.w)
            for (uint32_t x = 0; x < 16; ++x) b[o.b8[u & 3][y * 16 + x] ^ EE_BYTE_SWIZZLE] = px[(i + x) ^ EE_BYTE_SWIZZLE];
        break;
    case T4:
        std::memset(buf, 0, 64);
        for (uint32_t y = 0; y < 4; ++y, i += s.w)
            for (uint32_t x = 0; x < 32; ++x) {
                const uint32_t n = o.n4[u & 3][y * 32 + x], v = px[((i + x) >> 1) ^ EE_BYTE_SWIZZLE] >> (((i + x) & 1) * 4) & 0xf;
                b[(n >> 1) ^ EE_BYTE_SWIZZLE] |= static_cast<uint8_t>(v << ((n & 1) * 4));
            }
        break;
    }
    return buf;
}

// orig: (host) the 64 bytes of the column `u` as the memory holds them (in `buf`, as column's): no upload lies there since the memory was last read anew
const uint32_t* GsUploads::memory_column(uint32_t u, uint32_t* buf) const {
    const uint8_t* const p = mem_.vram() + u * 64;
    for (uint32_t i = 0; i < 16; ++i) buf[i] = p[4 * i] | p[4 * i + 1] << 8 | p[4 * i + 2] << 16 | static_cast<uint32_t>(p[4 * i + 3]) << 24;
    return buf;
}

// The image of a texture read column by column from the uploads that lie there: made of several (the pieces of an animated one), or sent in one
// format and read in another (an 8-bit texture sent as 32-bit pixels: the same 64 bytes in another order); a column that no upload lies on is the
// memory's (the HUD's icons, sent once at the level's start: their palette is a new upload now and then, and the memory's decode has to write
// that one first with every older upload it touches - 5 to 60 ms for a picture of 32x32). Null: an upload covers a column in part: the local
// memory's decode then, whose pixels these are.
// orig: (host)
GsUploads::Image GsUploads::joined(Texture& t) {
    const uint32_t psm = field(t.tex0, 20, 6);
    const uint32_t w = 1u << std::min(10u, field(t.tex0, 26, 4)), h = 1u << std::min(10u, field(t.tex0, 30, 4));
    if (bits_of(psm) == 0) return nullptr;
    const bool eight = psm == T8 || psm == T8H, pal = eight || psm == T4 || psm == T4HL || psm == T4HH;  // (the H ones: indices in the top byte of 32-bit pixels)
    const uint32_t cbp = field(t.tex0, 37, 14), cpsm = field(t.tex0, 51, 4), cf = cpsm == CT32 ? CT32 : cpsm == CT16S ? CT16S : CT16;
    const uint32_t cw = column_w(psm), ch = column_h(psm), pw = eight ? 16 : 8, ph = eight ? 16 : 2;
    if (t.rows.empty()) {
        const uint32_t tbp = field(t.tex0, 0, 14), tbw = field(t.tex0, 14, 6);
        for (uint32_t y = 0; y < h; y += ch)
            for (uint32_t x = 0; x < w; x += cw) t.rows.push_back(static_cast<uint16_t>(column_at(psm, tbp, tbw, x, y)));
        if (pal)
            for (uint32_t y = 0; y < ph; y += 2)
                for (uint32_t x = 0; x < pw; x += column_w(cf)) t.pal_rows.push_back(static_cast<uint16_t>(column_at(cf, cbp, 1, x, y)));
    }
    // (every column of an upload, before anything is made)
    const Content* c = nullptr;
    for (const uint16_t u : t.units)
        if (!in_memory(u) && column_in(u, c) < 0) return nullptr;
    const uint32_t ta0 = field(t.texa, 0, 8), aem = field(t.texa, 15, 1), ta1 = field(t.texa, 32, 8);
    auto c16 = [&](uint32_t v) {
        const uint32_t r = (v & 0x1f) << 3, g = ((v >> 5) & 0x1f) << 3, b = ((v >> 10) & 0x1f) << 3;
        uint32_t a = (v & 0x8000) ? ta1 : ta0;
        if (aem && (v & 0x7fff) == 0 && !(v & 0x8000)) a = 0;
        return r | (g << 8) | (b << 16) | (a << 24);
    };
    const Orders& o = orders();
    uint32_t buf[16], clut[256];
    if (pal) {
        const uint32_t pcw = column_w(cf);
        uint32_t of[256];  // (the palette as its pixels lie, 16 or 8 a row)
        size_t k = 0;
        for (uint32_t y = 0; y < ph; y += 2)
            for (uint32_t x = 0; x < pw; x += pcw) {
                const uint32_t u = t.pal_rows[k++];
                const uint32_t at = in_memory(u) ? 0 : static_cast<uint32_t>(column_in(u, c));
                const uint32_t* const b = in_memory(u) ? memory_column(u, buf) : column(u, *c, at, buf);
                for (uint32_t i = 0; i < 2 * pcw; ++i) {
                    const uint32_t px = x + i % pcw, py = y + i / pcw;
                    if (px >= pw) continue;
                    uint32_t v;
                    if (cf == CT32) v = b[o.w32[i] >> 2];
                    else v = c16(half_at(reinterpret_cast<const uint8_t*>(b), o.h16[i] >> 1));
                    of[py * pw + px] = v;
                }
            }
        for (uint32_t raw = 0; raw < (eight ? 256u : 16u); ++raw) clut[raw] = of[eight ? (raw & 0xe7) | ((raw & 0x08) << 1) | ((raw & 0x10) >> 1) : raw];
    }
    auto img = std::make_shared<gs::TexImage>();
    img->id = 2ull << 60 | ++images_;
    img->w = static_cast<int>(w);
    img->h = static_cast<int>(h);
    img->px.resize(static_cast<size_t>(w) * h);
    uint32_t* const out = img->px.data();
    const uint32_t nw = std::min(cw, w), nh = std::min(ch, h), as = psm == CT24 || psm == T8H || psm == T4HL || psm == T4HH ? CT32 : psm;
    const uint32_t top = psm == T4HH ? 28 : 24, few = psm == T8H ? 0xff : 0xf;  // (an H one's index in its pixel)
    size_t k = 0;
    for (uint32_t y = 0; y < h; y += ch)
        for (uint32_t x = 0; x < w; x += cw) {
            const uint32_t u = t.rows[k++];
            const bool mem = in_memory(u);
            const uint32_t at0 = mem ? 0 : static_cast<uint32_t>(column_in(u, c));
            uint32_t* row = out + y * w + x;
            if (!mem && c->shape->psm == as) {  // (sent as it is read: the column's pixels in the same order)
                const uint8_t* const px = c->px.data();
                const uint32_t pitch = c->shape->w;
                for (uint32_t j = 0, at = at0; j < nh; ++j, row += w, at += pitch)
                    switch (psm) {
                    case T8:
                        for (uint32_t i = 0; i < nw; ++i) row[i] = clut[px[(at + i) ^ EE_BYTE_SWIZZLE]];
                        break;
                    case T4:
                        for (uint32_t i = 0; i < nw; ++i) row[i] = clut[px[((at + i) >> 1) ^ EE_BYTE_SWIZZLE] >> (((at + i) & 1) * 4) & 0xf];
                        break;
                    case CT32: std::memcpy(row, px + 4 * at, 4 * nw); break;
                    case CT24:
                        for (uint32_t i = 0; i < nw; ++i) {
                            const uint32_t v = word_at(px, at + i) & 0xffffffu;
                            row[i] = v | (aem != 0 && v == 0 ? 0u : ta0 << 24);
                        }
                        break;
                    case T8H: case T4HL: case T4HH:
                        for (uint32_t i = 0; i < nw; ++i) row[i] = clut[word_at(px, at + i) >> top & few];
                        break;
                    default:
                        for (uint32_t i = 0; i < nw; ++i) row[i] = c16(half_at(px, at + i));
                        break;
                    }
                continue;
            }
            const uint32_t* const q = mem ? memory_column(u, buf) : column(u, *c, at0, buf);
            const uint8_t* const b = reinterpret_cast<const uint8_t*>(q);
            for (uint32_t j = 0; j < nh; ++j, row += w)
                switch (psm) {
                case T8: {
                    const uint8_t* const at = o.b8[u & 3] + j * 16;
                    for (uint32_t i = 0; i < nw; ++i) row[i] = clut[b[at[i] ^ EE_BYTE_SWIZZLE]];
                    break;
                }
                case T4: {
                    const uint8_t* const at = o.n4[u & 3] + j * 32;
                    for (uint32_t i = 0; i < nw; ++i) row[i] = clut[b[(at[i] >> 1) ^ EE_BYTE_SWIZZLE] >> ((at[i] & 1) * 4) & 0xf];
                    break;
                }
                case CT32:
                    for (uint32_t i = 0; i < nw; ++i) row[i] = q[o.w32[j * 8 + i] >> 2];
                    break;
                case CT24:
                    for (uint32_t i = 0; i < nw; ++i) {
                        const uint32_t v = q[o.w32[j * 8 + i] >> 2] & 0xffffffu;
                        row[i] = v | (aem != 0 && v == 0 ? 0u : ta0 << 24);
                    }
                    break;
                case T8H: case T4HL: case T4HH:
                    for (uint32_t i = 0; i < nw; ++i) row[i] = clut[q[o.w32[j * 8 + i] >> 2] >> top & few];
                    break;
                default:
                    for (uint32_t i = 0; i < nw; ++i) row[i] = c16(half_at(b, o.h16[j * 16 + i] >> 1));
                    break;
                }
        }
    return img;
}

const GsUploads::Image& GsUploads::texture_at_kick(uint64_t tex0, uint64_t texa) {
    if (mode_ == 0) {
        static Image last;
        last = mem_.texture_at_kick(tex0, texa);
        return last;
    }
    ++st_.lookups;
    if (open_ && !through_ && got_ != 0) straight();
    if (dirty_) fresh();
    Quick& q = quick_[(static_cast<uint32_t>(tex0) * 0x9E3779B1u ^ static_cast<uint32_t>(tex0 >> 32) * 0x85EBCA77u) >> 27];
    if (q.stamp == stamp_ && q.tex0 == tex0 && q.texa == texa) {
        ++st_.quick;
        return *q.img;
    }
    Texture& t = texture(tex0, texa);
    if (t.stamp != stamp_ || t.img == nullptr) {
        const uint64_t sig = signature(t);
        if (sig == t.sig && t.img != nullptr) {
            ++st_.same;
        } else {
            t.img = nullptr;
            for (Known& k : t.known)
                if (k.sig == sig) {
                    k.last = reading_;
                    t.img = k.img;
                    ++st_.known;
                    break;
                }
            if (t.img == nullptr) {
                const auto t0 = std::chrono::steady_clock::now();
                const char* how = "an upload";
                t.img = made(t);
                if (t.img != nullptr) {
                    ++st_.direct;
                } else if (join_ && (t.img = joined(t)) != nullptr) {
                    ++st_.joined;
                    how = "several uploads";
                } else {
                    ++st_.decoded;
                    how = "the memory";
                    static int told = [] {
                        const char* e = std::getenv("RAC1_WIIU_UPLOADS_LOG");
                        return e != nullptr ? std::atoi(e) : 0;
                    }();
                    if (told > 0 && reading_ % 64 < 2) {
                        --told;
                        explain(t);
                    }
                    bring(t.units);
                    t.img = mem_.texture_at_kick(tex0, texa);
                }
                if (const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); ms > 2.0) {  // (a picture's time is gone in a few of these)
                    static int told = 0;
                    if (told++ < 60)
                        std::printf("[uploads] reading %u: %.1f ms for a texture of %dx%d (format %x, TEX0 %016llx) from %s\n", reading_, ms, t.img->w, t.img->h, field(tex0, 20, 6),
                                    static_cast<unsigned long long>(tex0), how);
                    if (told < 12 && how[0] == 't') explain(t);
                }
                if (t.known.size() >= kKnownMax) {
                    const auto old = std::min_element(t.known.begin(), t.known.end(), [](const Known& a, const Known& b) { return a.last < b.last; });
                    image_bytes_ -= old->img->px.size() * 4;
                    *old = Known{sig, reading_, t.img};
                } else {
                    t.known.push_back(Known{sig, reading_, t.img});
                }
                image_bytes_ += t.img->px.size() * 4;
            }
            t.sig = sig;
        }
        t.stamp = stamp_;
        if (shadow_ != nullptr) compare(t);
    }
    q = Quick{tex0, texa, stamp_, &t.img};
    return t.img;
}

// orig: (host) testing: the image against the one the local memory written at once gives
void GsUploads::compare(const Texture& t) {
    const Image o = shadow_->texture_at_kick(t.tex0, t.texa);
    ++st_.compared;
    if (o->w == t.img->w && o->h == t.img->h && o->px == t.img->px) return;
    if (++st_.bad > 12) return;
    size_t n = 0, at = 0;
    for (size_t i = 0; i < std::min(o->px.size(), t.img->px.size()); ++i)
        if (o->px[i] != t.img->px[i] && n++ == 0) at = i;
    std::printf("[uploads] reading %u: texture %016llx differs in %zu of %zu pixels (%zu: %08x, not %08x; its image %llx)\n", reading_, static_cast<unsigned long long>(t.tex0), n,
                o->px.size(), at, t.img->px[at], o->px[at], static_cast<unsigned long long>(t.img->id));
}

GsUploads::Image GsUploads::picture_ct32(uint32_t bp, uint32_t bw, uint32_t w, uint32_t h) {
    if (mode_ != 0) {
        if (open_ && !through_ && got_ != 0) straight();
        write_all();
    }
    return mem_.picture_ct32(bp, bw, w, h);
}

void GsUploads::undo_begin() {
    if (mode_ == 0) {
        mem_.undo_begin();
        return;
    }
    if (open_ && !through_ && got_ != 0) straight();
    if (dirty_) fresh();
    undo_ids_.clear();
    undo_fresh_ = fresh_;
    undo_pend_ = pend_;
    was_open_ = open_;
    was_through_ = through_;
    undo_ = true;
    mem_.undo_begin();
    if (shadow_ != nullptr) {
        undo_xfer_ = shadow_->transfer_state();
        shadow_->undo_begin();
    }
}

void GsUploads::undo_restore() {
    if (mode_ == 0) {
        mem_.undo_restore();
        return;
    }
    undo_ = false;
    mem_.undo_restore();
    gen_ = mem_.generation();
    if (shadow_ != nullptr) shadow_->undo_restore();
    for (size_t i = undo_ids_.size(); i-- > 0;) ids_[undo_ids_[i].first] = undo_ids_[i].second;
    undo_ids_.clear();
    fresh_ = undo_fresh_;
    dirty_ = false;
    ++stamp_;
    for (const Pend& p : pend_)
        if (p.s != nullptr) p.s->pend = -1;
    pend_.swap(undo_pend_);
    live_ = 0;
    for (size_t i = 0; i < pend_.size(); ++i)
        if (pend_[i].s != nullptr) {
            pend_[i].s->pend = static_cast<int32_t>(i);
            ++live_;
        }
    open_ = was_open_;  // (the local memory's own transfer: set_transfer_state, the reader's)
    through_ = was_through_;
    os_ = nullptr;
    got_ = 0;
    pieces_.clear();
    if (shadow_ != nullptr) shadow_->set_transfer_state(undo_xfer_);
}

void GsUploads::undo_end() {
    mem_.undo_end();
    if (mode_ == 0) return;
    undo_ = false;
    undo_ids_.clear();
    if (shadow_ != nullptr) shadow_->undo_end();
}

void GsUploads::settle() {
    if (mode_ == 0) return;
    ++st_.settled;
    write_all();
}

void GsUploads::forget() {
    if (mode_ == 0) return;
    write_all();
    for (Quick& q : quick_) q = Quick{};
    textures_.clear();
    by_id_.clear();
    shapes_.clear();
    part_ids_.clear();
    part_top_.clear();
    os_ = nullptr;
    content_bytes_ = image_bytes_ = 0;
    dirty_ = true;
}

// orig: (host) now and then: what was not met for a while forgotten when too much is kept (never an upload still to write, nor the images shown)
void GsUploads::trim() {
    if (part_ids_.size() > 60000) {
        write_all();  // (new numbers for every column: what the memory holds has to be what lies there, in_memory)
        part_ids_.clear();
        part_top_.clear();
        dirty_ = true;
    }
    for (uint32_t age = 600; content_bytes_ > kContentBytes && age >= 30; age /= 4)
        for (auto& e : shapes_) {
            Shape& s = *e.second;
            for (size_t i = s.contents.size(); i-- > 0;) {
                Content* const c = s.contents[i].get();
                if (reading_ - c->last < age || (s.pend >= 0 && pend_[static_cast<size_t>(s.pend)].c == c)) continue;
                content_bytes_ -= c->px.size();
                by_id_.erase(c->id);
                s.contents.erase(s.contents.begin() + static_cast<long>(i));
            }
        }
    for (uint32_t age = 600; image_bytes_ > kImageBytes && age >= 30; age /= 4)
        for (auto& e : textures_) {
            std::vector<Known>& k = e.second->known;
            for (size_t i = k.size(); i-- > 0;) {
                if (reading_ - k[i].last < age) continue;
                image_bytes_ -= k[i].img->px.size() * 4;
                k.erase(k.begin() + static_cast<long>(i));
            }
        }
}

}  // namespace rac1
