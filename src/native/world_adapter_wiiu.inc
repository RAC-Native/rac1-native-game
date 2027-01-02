// src/native/world_adapter_wiiu.inc: (host) RAC1_NATIVE_WORLD=draw on the Wii U (ports/wiiu/NATIVE_WORLD.md): world_adapter.cpp's update(), ready() and
// drawing there, included by it in place of its own. The level is read by the same readers and drawn by the same renderer; what is not the same:
//
// - whose core: update() on core 2's thread while the game is stopped: the reads of its memory and nothing else, since the game's update waits
//   for them. prepare_gx2() (what is seen, its instances) after the game is let go, on the world's worker (core 0; RAC1_NATIVE_GX2_CORE0=0: the
//   drawing's thread where it joins the world), or on the head's with RAC1_WIIU_HEAD_CORE=2 / 3; ready() and draw_gx2() on the drawing's
//   (GX2's alone). Never two of them at once: the drawing waits for it, the next reads are posted after the drawing. begin_gx2() between
//   them, on the drawing's thread.
// - what a frame reads of the game's memory: not every word of the level's tables and colours (~3 MB: several ms here) but the tables' own
//   places (tables_quick), what a class holds, the colours the game says it made again (the relighting's notes), and a share of all the rest
//   so that each thing is looked at every RAC1_NATIVE_GX2_EVERY frames.
// - memory: an allocation that fails ends the game (wiiu_stubs.cpp): measured before the level is read and before it is loaded; what only
//   the load needs is let go as it goes.
namespace {
struct WiiuKnobs {
    int stage = 4;        // RAC1_NATIVE_GX2_STAGE: 1 the level read and loaded, 2 each frame worked out too, 3 the GPU's state set and put back
                          // too, nothing drawn by it so far; 4 the world drawn
    uint32_t every = 30;  // RAC1_NATIVE_GX2_EVERY: in how many frames all of the level is looked at again (its colours: twice as many)
    uint32_t hurried = 8; // RAC1_NATIVE_GX2_HURRIED: times as many while the frame waits for the game's thread (g_hurried): what the game
                          // lights again it notes, and no thing of any level was found elsewhere so far; 1: always the same
    bool sky_late = true; // RAC1_NATIVE_GX2_SKY_LATE: the game's sky after what covers, where nothing was drawn; 0: first
    bool near_first = true;  // RAC1_NATIVE_GX2_NEAR: what covers drawn from the nearest on (WorldRenderer::near_first); 0: in the level's order
    float steps = 0;         // RAC1_NATIVE_GX2_STEPS: hundredths of a pixel a small thing's shape may be from its own (WorldClass::steps); 0: every one as it is
    bool steps_now = false;  // RAC1_NATIVE_GX2_STEPS_NOW: they are worked out as the level is loaded (testing: the same picture at the same frame); 0: while it is played
    uint32_t log = 120;   // RAC1_NATIVE_GX2_LOG: a line of figures every so many frames; 0 none
    int ahead = 1;        // RAC1_NATIVE_GX2_AHEAD: what a level's world has from its files alone is made while the one before it is still played (Ahead);
                          // 2: made again as it is taken, and compared; 0: all of it at the level's first frame
};
uint32_t number_of(const char* name, uint32_t otherwise) {
    const char* e = std::getenv(name);
    return e != nullptr && *e != 0 ? static_cast<uint32_t>(std::max(0, std::atoi(e))) : otherwise;
}
const WiiuKnobs& knobs() {
    static const WiiuKnobs k = [] {
        WiiuKnobs n;
        n.stage = static_cast<int>(number_of("RAC1_NATIVE_GX2_STAGE", 4));
        n.every = std::max(1u, number_of("RAC1_NATIVE_GX2_EVERY", 30));
        n.hurried = std::max(1u, number_of("RAC1_NATIVE_GX2_HURRIED", 8));
        n.sky_late = number_of("RAC1_NATIVE_GX2_SKY_LATE", 1) != 0;
        n.near_first = number_of("RAC1_NATIVE_GX2_NEAR", 1) != 0;
        n.steps = static_cast<float>(number_of("RAC1_NATIVE_GX2_STEPS", 50)) / 100.0f;
        n.steps_now = number_of("RAC1_NATIVE_GX2_STEPS_NOW", 0) != 0;
        n.log = number_of("RAC1_NATIVE_GX2_LOG", 120);
        n.ahead = static_cast<int>(number_of("RAC1_NATIVE_GX2_AHEAD", 1));
        return n;
    }();
    return k;
}

constexpr uint32_t kNone = ~0u;
// (kept free while a level is read, and while its buffers are made: most of what is taken then is given back at the end. Blarg's, the largest,
// is read with 199 MB left of which it takes 105 at the most, and leaves 130)
constexpr uint64_t kReadFloor = 64ull << 20, kLoadFloor = 48ull << 20;
int kind_of(WorldKind k) { return k == WorldKind::Terrain ? 0 : k == WorldKind::Tie ? 1 : 2; }  // (the relighting's: mrp_world_static.h)

struct Track {  // where a thing of the capture came from
    WorldKind kind = WorldKind::Tie;
    uint32_t at = 0;          // its entry in the game's tables
    uint32_t own = 0;         // its place where the game lights it: a tie's and a chunk's its entry's, a shrub's its data's
    uint32_t sum = 0;         // of all the capture has of it
    uint32_t source = kNone;  // its colours, in Capture::sources
};
struct WiiuLevel {
    std::vector<Track> things;           // by instance
    std::vector<uint32_t> records;       // by class, the game's (the terrain has none)
    std::vector<uint32_t> source_of[3];  // by kind and place, in Capture::sources
    uint32_t quick = 0, other = 0;       // tables_quick() as the level was read; another one since,
    uint32_t other_for = 0;              // for so many frames
    uint32_t refused = 0, refused_for = 0;
    uint32_t next_thing = 0, next_source = 0;
    std::array<uint32_t, 4> places{};    // table_places() as the level was read
    bool again = false;                  // to be read again (begin_gx2)
    std::vector<Relit> relit;
    std::vector<Moved> moved;            // since the last frame worked out
    std::vector<uint32_t> seen;
    uint64_t prepared = ~0ull;           // the game's frame that `seen`, Live::view and Live::list are for
    // since the last line of figures
    uint32_t frames = 0, relit_n = 0, moved_n = 0, turns_n = 0;  // (turns_n: colours changed without a note)
    double ms_read = 0, ms_prepare = 0, ms_draw = 0;
} g_wiiu;

// (the game's threads round toward zero, and the drawing's may too: this is no part of the game)
struct RoundToNearest {
    double was;
    RoundToNearest() {
        __asm__ volatile("mffs %0" : "=f"(was));
        __asm__ volatile("mtfsf 0x01, %0" : : "f"(std::bit_cast<double>(uint64_t{4})));  // XE 0, NI 1 (subnormals as nothing, as the game
                                                                                         // has them), RN 0; (not mtfsfi: Cemu has none)
    }
    ~RoundToNearest() { __asm__ volatile("mtfsf 0xff, %0" : : "f"(was)); }
};

struct Sum32 {
    uint32_t v = 0x811c9dc5u;
    bool good = true;  // all of it in the game's memory
    void word(uint32_t x) { v = (v ^ x) * 0x9e3779b1u, v ^= v >> 15; }
    void words(uint32_t at, uint32_t n) {
        const uint8_t* p = bytes(at, n);
        if (p == nullptr) {
            good = false;
            return;
        }
        uint32_t x;
        for (uint32_t i = 0; i < n; i += 4) std::memcpy(&x, p + i, 4), word(x);
    }
};
// What the capture has of a thing: tables_sum()'s words
uint32_t sum_of(const Track& t) {
    Sum32 s;
    if (t.kind == WorldKind::Terrain) {
        s.words(t.at, 0x30);
        s.word(ru(t.at + 0x30));
        s.words(t.at + 0x38, 8);
        return s.v;
    }
    s.words(t.at, 0x18);
    if (t.kind == WorldKind::Tie) {
        s.word(rh(t.at + 0x18));
        s.words(ru(t.at + 0x10), 0x40);
    } else {
        s.word(rh(t.at + 0x18) | rb(t.at + 0x1a) << 16);
        s.word(rh(t.at + 0x1c));
        s.words(ru(OV(0x0016049cu)) + 0x40 * rh(t.at + 0x18), 0x40);
    }
    return s.v;
}

// Where the tables are and how much each class has: another level, another sum. 0: no level in memory, or no terrain drawn (which the
// capture would then not have)
uint32_t tables_quick() {
    g_outside = 0;
    const uint32_t ties = ru(OV(0x00160fbcu)), shrubs = ru(OV(0x0016048cu)), chunks = ru(OV(0x00160f50u));
    if (ties > 4096 || shrubs > 4096 || chunks >= 8192 || ru(OV(0x00169ff0u) + 0x10) == 0) return 0;
    Sum32 s;
    uint32_t things = chunks;
    s.word(ties), s.word(shrubs), s.word(chunks);
    s.word(ru(OV(0x00160f4cu))), s.word(ru(OV(0x00160fc0u))), s.word(ru(OV(0x0016049cu))), s.word(ru(OV(0x001604a0u)));
    for (uint32_t i = 0; i < ties && g_outside == 0; ++i) {
        const uint32_t rec = ru(OV(0x001c5800u) + 4 * i), n = rh(rec + 0x26);
        s.word(rec), s.word(ru(rec + 0x28)), s.word(n);
        things += n;
    }
    for (uint32_t i = 0; i < shrubs && g_outside == 0; ++i) {
        const uint32_t rec = ru(OV(0x001bc030u) + 4 * i), n = rh(rec + 0x16);
        s.word(rec), s.word(ru(rec + 0x18)), s.word(ru(rec + 0x1c)), s.word(n);
        things += n;
    }
    return g_outside == 0 && things != 0 && things <= 1u << 16 ? s.v | 1u : 0;
}

// Where the terrain's, the ties', the shrubs' and the shrubs' colours' tables are
std::array<uint32_t, 4> table_places() { return {ru(OV(0x00160f4cu)), ru(OV(0x00160fc0u)), ru(OV(0x0016049cu)), ru(OV(0x001604a0u))}; }

// The capture's things in the game's tables, in its readers' order
void track(const Capture& c, WiiuLevel& w) {
    w.things.assign(c.instances.size(), Track{});
    w.records.assign(c.classes.size(), 0);
    for (auto& s : w.source_of) s.clear();
    const uint32_t ties = ru(OV(0x00160fc0u)), chunks = ru(OV(0x00160f4cu));
    uint32_t source = 0, tie = 0, shrub = 0;
    for (size_t k = 0; k < c.classes.size(); ++k) {
        const WorldClass& cls = c.classes[k];
        uint32_t at = chunks, step = 0x40;
        if (cls.kind == WorldKind::Tie) {
            w.records[k] = ru(OV(0x001c5800u) + 4 * tie++);
            at = ru(w.records[k] + 0x28), step = 0x20;
        } else if (cls.kind == WorldKind::Shrub) {
            w.records[k] = ru(OV(0x001bc030u) + 4 * shrub++);
            at = ru(w.records[k] + 0x18), step = 0x20;
        }
        std::vector<uint32_t>& of = w.source_of[kind_of(cls.kind)];
        for (uint32_t n = 0; n < cls.instance_count; ++n, at += step) {
            const size_t i = cls.first_instance + n;
            Track& t = w.things[i];
            t.kind = cls.kind;
            t.at = at;
            t.own = cls.kind == WorldKind::Tie ? (at - ties) / 0x20 : cls.kind == WorldKind::Shrub ? rh(at + 0x18) : n;
            t.sum = sum_of(t);
            const size_t end = i + 1 < c.instances.size() ? c.instances[i + 1].colours : c.colours.size();
            if (end == c.instances[i].colours) continue;  // (it has no colours)
            t.source = source++;
            if (t.own >= 1u << 16) continue;
            if (of.size() <= t.own) of.resize(t.own + 1, kNone);
            of[t.own] = t.source;
        }
    }
    if (source != c.sources.size()) {  // (it cannot be: then no note is worth anything, and the rest is by turns as ever)
        std::fprintf(stderr, "[native world] %u things with colours, %zu read\n", source, c.sources.size());
        for (auto& s : w.source_of) s.clear();
        for (Track& t : w.things) t.source = kNone;
    }
}

// What a class holds that the game may change
void read_classes(Capture& c, const WiiuLevel& w) {
    const float ties = rf(OV(0x00160fe0u)), shrubs = rf(OV(0x001604a4u)), terrain = rf(OV(0x00160f80u)) * kUnit;
    for (size_t k = 0; k < c.classes.size(); ++k) {
        WorldClass& cls = c.classes[k];
        const uint32_t rec = w.records[k];
        if (cls.kind == WorldKind::Terrain) {
            cls.max_distance = terrain;
            continue;
        }
        const bool tie = cls.kind == WorldKind::Tie;
        const uint32_t flags = rh(rec + (tie ? 0x24 : 0x14));
        cls.hidden = (flags & (tie ? 9 : 1)) != 0;
        cls.sway = static_cast<uint8_t>(flags >> 1 & 3);
        cls.max_distance = tie ? ties : shrubs;
        for (uint32_t j = 0; tie && j < 3; ++j) cls.lod[j] = rf(rec + 0x10 + 4 * j);
    }
}
// A thing whose entry changed, as the capture's readers have it
void read_thing(Capture& c, WiiuLevel& w, uint32_t i) {
    const Track& t = w.things[i];
    WorldInstance& in = c.instances[i];
    if (t.kind == WorldKind::Terrain) {
        const uint32_t data = ru(t.at + 0x10), corners = data + rh(t.at + 0x38);
        in.bounds = sphere(t.at, kUnit);
        in.zone = static_cast<uint8_t>(rb(t.at + 0x3b));
        in.zone_groups = static_cast<uint8_t>(rb(t.at + 0x3a));
        in.far_switch = static_cast<float>(rb(t.at + 0x27));
        if (t.source != kNone) c.sources[t.source].at = data + rh(t.at + 0x1e);
        if (t.own < c.boxes.size())
            for (uint32_t j = 0; j < 8; ++j) c.boxes[t.own].corner[j] = {rs(corners + 8 * j) / 16.0f, rs(corners + 8 * j + 2) / 16.0f, rs(corners + 8 * j + 4) / 16.0f};
        return;
    }
    in.bounds = sphere(t.at, 1.0f);
    if (t.kind == WorldKind::Tie) {
        const uint32_t data = ru(t.at + 0x10);
        in.distance = rf(t.at + 0x14);
        in.zone = static_cast<uint8_t>(rb(t.at + 0x19));
        in.zone_groups = static_cast<uint8_t>(rb(t.at + 0x18));
        in.phase = static_cast<uint16_t>(data >> 9 & 511);
        if (t.source != kNone) c.sources[t.source].at = data + 0x40;
        c.placements[i] = placement(data);
    } else {
        in.distance = rf(t.at + 0x10);
        in.far_switch = static_cast<float>(rb(t.at + 0x17));
        c.placements[i] = placement(ru(OV(0x0016049cu)) + 0x40 * t.own);
        if (rh(t.at + 0x18) != t.own) w.again = true;  // (another shrub's data: its far picture and its colours are others)
    }
    w.moved.push_back({i, c.placements[i], in.bounds});
}
// (read_colours' for one run of them)
void look_at_colours(Live& l, uint32_t i) {
    const Capture::Source& s = l.cap.sources[i];
    const uint8_t* p = bytes(s.at & ~3u, 4 * s.n);
    if (p == nullptr || std::memcmp(p, &l.raw[s.first], 4 * static_cast<size_t>(s.n)) == 0) return;
    std::memcpy(&l.raw[s.first], p, 4 * static_cast<size_t>(s.n));
    if (l.waits.size() != l.cap.sources.size()) l.waits.assign(l.cap.sources.size(), 0);
    if (std::exchange(l.waits[i], uint8_t{1}) == 0) l.relit.push_back(i);
}
// The next `n` things and `colours` runs of colours, all of them by turns
void look_around(Live& l, WiiuLevel& w, uint32_t n, uint32_t colours) {
    const auto things = static_cast<uint32_t>(w.things.size()), sources = static_cast<uint32_t>(l.cap.sources.size());
    for (n = std::min(n, things); n != 0; --n) {
        const uint32_t i = w.next_thing < things ? w.next_thing : 0;
        w.next_thing = i + 1;
        Track& t = w.things[i];
        const uint32_t sum = sum_of(t);
        if (sum == t.sum) continue;
        t.sum = sum;
        ++w.moved_n;
        read_thing(l.cap, w, i);
    }
    const size_t noted = l.relit.size();
    for (colours = std::min(colours, sources); colours != 0; --colours) {
        const uint32_t i = w.next_source < sources ? w.next_source : 0;
        w.next_source = i + 1;
        look_at_colours(l, i);
    }
    w.turns_n += static_cast<uint32_t>(l.relit.size() - noted);
}

// The tables are the level's as it was read, elsewhere: as many things of as many classes. So they are for a player who joined: the host's
// memory, received whole, has them where the host's own load put them
bool same_things(const Capture& c) {
    g_outside = 0;
    uint32_t tie = 0, shrub = 0;
    for (const WorldClass& k : c.classes) {
        uint32_t n = 0;
        if (k.kind == WorldKind::Terrain) n = ru(OV(0x00160f50u));
        else if (k.kind == WorldKind::Tie) n = rh(ru(OV(0x001c5800u) + 4 * tie++) + 0x26);
        else n = rh(ru(OV(0x001bc030u) + 4 * shrub++) + 0x16);
        if (g_outside != 0 || n != k.instance_count) return false;
    }
    return tie == ru(OV(0x00160fbcu)) && shrub == ru(OV(0x0016048cu)) && g_outside == 0;
}
// The level as it was read followed to where its tables are now: the shapes and the textures stay, each thing's place and colours are
// looked at there. (Read again, it takes some 100 MB, which a session leaves on no level, and a second)
void follow(Live& l, WiiuLevel& w, uint32_t quick) {
    const auto start = std::chrono::steady_clock::now();
    Capture& c = l.cap;
    const std::array<uint32_t, 4> was = std::exchange(w.places, table_places()), now = w.places;
    track(c, w);
    const size_t moved = w.moved.size(), relit = l.relit.size();
    for (uint32_t i = 0; i < w.things.size(); ++i) {
        const Track& t = w.things[i];
        if (t.kind == WorldKind::Shrub && t.source != kNone) c.sources[t.source].at = now[3] + 0x60 * t.own;
        const WorldInstance in = c.instances[i];
        const Placement at = c.placements[i];
        read_thing(c, w, i);
        if (t.kind != WorldKind::Terrain && std::memcmp(&at, &c.placements[i], sizeof at) == 0 && std::memcmp(&in.bounds, &c.instances[i].bounds, sizeof in.bounds) == 0) w.moved.pop_back();
    }
    for (uint32_t i = 0; i < c.sources.size(); ++i) look_at_colours(l, i);
    w.quick = quick, w.other_for = 0;
    std::printf("[native world] frame %llu, level %d: its tables are elsewhere (terrain %08x, was %08x; ties %08x, %08x; shrubs %08x, %08x; their colours %08x, %08x): followed, %zu things and %zu runs "
                "of colours not as they were, %.1f ms\n",
                static_cast<unsigned long long>(g_frame), l.level, now[0], was[0], now[1], was[1], now[2], was[2], now[3], was[3], w.moved.size() - moved, l.relit.size() - relit, ms_since(start));
    std::fflush(stdout);
}

uint64_t texel_bytes(const std::vector<mrp::Texture> (&all)[3], uint64_t& largest) {
    std::map<std::pair<uint32_t, uint32_t>, uint64_t> by_size;
    uint64_t sum = 0;
    for (const auto& table : all)
        for (const mrp::Texture& t : table) {
            const uint64_t n = 4ull * t.width * t.height * 85 / 64;  // (four mips)
            sum += n;
            largest = std::max(largest, by_size[{t.width, t.height}] += n);
        }
    return sum;
}
double mb(uint64_t bytes) { return static_cast<double>(bytes) / (1 << 20); }
// (a level refused for want of memory is asked for again while it is played: at a player's joining the state before and the one received
// lie beside each other for some seconds, 60 MB that come back)
struct Retry {
    int level = -1;
    uint32_t tries = 0;
    uint64_t at = 0;  // the game's frame to try again at; 0: none
} g_retry;
constexpr uint32_t kTries = 20, kTryEvery = 150;
bool room_for(uint64_t bytes, const char* what, int level, uint64_t floor) {
    const uint64_t left = ::rac::platform::memory_left();
    std::printf("[native world] level %d: %s about %.1f MB, %.1f left\n", level, what, mb(bytes), mb(left));
    if (left >= bytes + floor) return true;
    if (g_retry.level != level) g_retry = Retry{level};
    g_retry.at = g_retry.tries < kTries ? g_frame + kTryEvery : 0;
    ++g_retry.tries;
    std::fprintf(stderr, "[native world] level %d is the game's to draw%s: too little memory (%.1f MB kept free)\n", level, g_retry.at != 0 ? " for now" : "", mb(floor));
    return false;
}

// ---- a level's world made ahead of it ----
// ((2026-12-30) Daino: some loads are really slow) A level's first frame made all it draws its world with, 2.3 s of a still picture: the meshes of its ties,
// shrubs and terrain, their texels, the buffers. All of that comes from the level's files, and is made here on the thread that reads them while the
// flight, the cards or the movies play (mrp_world_prefetch); the first frame reads what the game's memory has - where each thing is, its colours, the
// far shrubs' pictures, put behind the rest in arrays of their own - and gives the GPU both.
struct Made {
    struct Array {
        gpu::Image* image = nullptr;
        void* texels = nullptr;
        ::rac::gx2::LinearLayers how;
        uint32_t layers = 0;
    };
    const mrpw::World* world = nullptr;
    Builder mesh;
    std::vector<uint32_t> mips;
    std::vector<Array> arrays;
    ReadyBuffers ready;
    size_t vertices = 0, indices = 0;  // how many the files' are: the pictures' come after them,
    size_t pictures = 0;               // so many at the most
    double ms = 0;
    Made() = default;
    Made(const Made&) = delete;
    Made& operator=(const Made&) = delete;
    ~Made() {  // (what was not taken; the GPU knows nothing of it)
        for (Array& a : arrays) {
            if (a.image != nullptr) g_gpu.device->destroy(a.image);
            if (a.texels != nullptr) ::rac::gx2::gpu_memory_free(*g_gpu.device, a.texels);
        }
        for (gpu::Buffer* b : {ready.vertices, ready.terrain, ready.indices, ready.still_vertices, ready.still_indices})
            if (b != nullptr) g_gpu.device->destroy(b);
    }
};
std::shared_ptr<Made> g_made_next;  // the level's that is loaded next (give_ahead)
std::shared_ptr<Made> g_made_now;   // the captured level's, until it is loaded
constexpr uint64_t kAheadFloor = 96ull << 20;  // (kept free by what is made ahead: the level before is still there)

// `n` words turned over for the GPU, and in memory: this core's caches keep none of it
void turn_words(void* to, const void* from, size_t n) {
    auto* t = static_cast<uint32_t*>(to);
    const auto* f = static_cast<const uint32_t*>(from);
    for (size_t i = 0; i < n; ++i) t[i] = __builtin_bswap32(f[i]);
    DCFlushRange(to, static_cast<uint32_t>(4 * n));
}
template <class T>
gpu::Buffer* turned_buffer(gpu::Device& d, const std::vector<T>& v, size_t more) {
    static_assert(sizeof(T) % 4 == 0);
    gpu::Buffer* const b = d.make_buffer(gpu::BufferKind::Storage, std::max<size_t>((v.size() + more) * sizeof(T), 16));
    if (b != nullptr) turn_words(b->ptr, v.data(), v.size() * sizeof(T) / 4);
    return b;
}
gpu::Buffer* index_buffer(gpu::Device& d, const std::vector<uint32_t>& v, size_t more) {
    gpu::Buffer* const b = d.make_buffer(gpu::BufferKind::Index, std::max<size_t>(4 * (v.size() + more), 16));
    if (b != nullptr) std::memcpy(b->ptr, v.data(), 4 * v.size()), DCFlushRange(b->ptr, static_cast<uint32_t>(4 * v.size()));
    return b;
}
// add_texels' of one texture, in the GPU's order, each mip in its linear surface from `layer` on
void linear_texels(const mrp::Texture& t, uint32_t tw, uint32_t th, const ::rac::gx2::LinearLayers& how, uint32_t own, uint8_t* layer) {
    uint32_t pal[256];  // R, G, B, A in memory
    for (uint32_t c = 0; c < 256; ++c) {
        const uint32_t p = pal_word(t.palette[csm1(c)]);
        pal[c] = __builtin_bswap32((p & 0xffffff) | std::min(255u, (p >> 24) * 2) << 24);
    }
    for (uint32_t l = 0; l < how.mips; ++l) {
        const uint32_t w = tw >> l, h = th >> l;
        auto* to = reinterpret_cast<uint32_t*>(layer + how.at[l]);
        if (l < own && l < t.mips.size() && t.mips[l].size() >= static_cast<size_t>(w) * h) {
            const uint8_t* from = t.mips[l].data();
            for (uint32_t y = 0; y < h; ++y, to += how.row[l], from += w)
                for (uint32_t x = 0; x < w; ++x) to[x] = pal[from[x]];
        } else {  // (a level the asset lacks: the one above by halves)
            const uint32_t row = how.row[l - 1];
            const auto* above = reinterpret_cast<const uint32_t*>(layer + how.at[l - 1]);
            for (uint32_t y = 0; y < h; ++y, to += how.row[l], above += 2 * row)
                for (uint32_t x = 0; x < w; ++x) {
                    const uint32_t q[4] = {above[2 * x], above[2 * x + 1], above[row + 2 * x], above[row + 2 * x + 1]};
                    uint32_t o = 0;
                    for (uint32_t ch = 0; ch < 32; ch += 8) o |= ((q[0] >> ch & 255) + (q[1] >> ch & 255) + (q[2] >> ch & 255) + (q[3] >> ch & 255) + 2) / 4 << ch;
                    to[x] = o;
                }
        }
    }
}

// What of the level comes from its files. Null: there is no memory for it, or the game draws its worlds: all is done at its first frame
std::shared_ptr<Made> make_ahead(const mrpw::World& w, const std::vector<mrp::Texture> (&all)[3], int level) {
    gpu::Device& d = *g_gpu.device;
    const auto start = std::chrono::steady_clock::now();
    const auto left = [] { return ::rac::platform::memory_left(); };
    uint64_t largest = 0;
    const uint64_t texels = texel_bytes(all, largest);
    if (left() < texels + (64ull << 20) + kAheadFloor) {
        std::printf("[native world] level %d: not made ahead, %.1f MB left\n", level, mb(left()));
        return nullptr;
    }
    const auto made = std::make_shared<Made>();
    made->world = &w;
    Builder& b = made->mesh;
    b.find_textures(all, w);  // (the pictures' table empty yet)
    // (a vertex for each of the programs')
    size_t n = 4 * w.shrubs.size();
    const auto count = [&n](const auto& ops) { n += static_cast<size_t>(std::count_if(ops.begin(), ops.end(), [](const mrpw::Op& o) { return o.kind == mrpw::OpKind::Vertex; })); };
    for (const auto& c : w.ties)
        for (const auto& p : c.packets) count(p.ops);
    for (const auto& c : w.shrubs)
        for (const auto& p : c.packets) count(p.ops);
    b.vertices.reserve(n);
    std::vector<WorldClass> classes;  // (as the capture has them, and their meshes)
    std::vector<Mesh> meshes;
    const auto put = [&](WorldKind kind, const Mesh& m) {
        WorldClass& k = classes.emplace_back();
        k.kind = kind, k.mesh = static_cast<uint32_t>(meshes.size());
        meshes.push_back(m);
    };
    for (const auto& c : w.ties) put(WorldKind::Tie, b.of_tie.emplace_back(b.tie(c)));
    for (const auto& c : w.shrubs) put(WorldKind::Shrub, b.of_shrub.emplace_back(b.shrub(c)));
    std::vector<const mrpw::TfragEntry*> entry;
    for (const mrpw::TfragEntry& e : w.tfrags) {
        if (e.index >= 8192) continue;
        if (entry.size() <= e.index) entry.resize(e.index + 1, nullptr);
        entry[e.index] = &e;
    }
    for (const mrpw::TfragEntry* e : entry) b.of_chunk.push_back(e != nullptr ? b.chunk(*e) : Mesh{});
    b.made = true;
    made->vertices = b.vertices.size(), made->indices = b.indices.size(), made->pictures = w.shrubs.size();
    const double ms_mesh = ms_since(start);

    if (left() < 60 * b.vertices.size() + sizeof(TerrainVertex) * b.terrain.size() + 8 * b.indices.size() + texels + kAheadFloor) {
        std::printf("[native world] level %d: not made ahead (its buffers), %.1f MB left\n", level, mb(left()));
        return nullptr;
    }
    ReadyBuffers& r = made->ready;
    r.vertices = turned_buffer(d, b.vertices, 4 * made->pictures);
    r.terrain = turned_buffer(d, b.terrain, 0);
    r.indices = index_buffer(d, b.indices, 6 * made->pictures);
    if (g_gpu_still) {
        StillMeshes still;
        still_meshes(WorldLevel{classes, {}, {}, {}, 0}, WorldMeshes{b.vertices, {}, b.indices, b.ranges, meshes, {}, {}, {}}, still);
        r.still_vertices = turned_buffer(d, still.vertices, 0);
        r.still_indices = index_buffer(d, still.indices, 0);
        r.still_ranges = std::move(still.ranges);
    }
    if (r.vertices == nullptr || r.terrain == nullptr || r.indices == nullptr) return nullptr;
    const double ms_buffers = ms_since(start);

    for (const TexArray& a : b.arrays) {
        Made::Array& to = made->arrays.emplace_back();
        to.layers = static_cast<uint32_t>(a.textures.size());
        made->mips.push_back(mips_of(a.w, a.h));
        to.how = ::rac::gx2::linear_layers(a.w, a.h, made->mips.back());
        const uint32_t bytes = to.how.layer * to.layers;
        if (left() < bytes + kAheadFloor || (to.texels = ::rac::gx2::gpu_memory(d, bytes, to.how.align)) == nullptr) return nullptr;
        for (uint32_t l = 0; l < to.layers; ++l) {
            const auto& [kind, index] = a.textures[l];
            linear_texels(all[kind][index], a.w, a.h, to.how, b.levels[kind][index], static_cast<uint8_t*>(to.texels) + static_cast<size_t>(to.how.layer) * l);
        }
        DCFlushRange(to.texels, bytes);
        if (left() > bytes + bytes / 4 + kAheadFloor) to.image = d.make_image(gpu::ImageKind::Texture, a.w, a.h, to.layers, made->mips.back());
    }
    made->ms = ms_since(start);
    std::printf("[native world] level %d: made ahead, %zu vertices, %zu indices, %.1f MB of texels in %zu arrays; %.0f ms (the meshes %.0f, the buffers %.0f), %.1f MB left\n", level, b.vertices.size() + b.terrain.size(),
                b.indices.size(), mb(texels), b.arrays.size(), made->ms, ms_mesh, ms_buffers - ms_mesh, mb(left()));
    std::fflush(stdout);
    return made;
}

// (RAC1_NATIVE_GX2_AHEAD=2) the same made here, by the readers of a level read whole: anything that is not the same is said
void ahead_check(const Made& m, const Builder& b, const mrpw::World& w, const std::vector<mrp::Texture> (&all)[3]) {
    Builder o;
    o.find_textures(all, w);
    std::vector<Mesh> tie, shrub, chunk;
    for (const auto& c : w.ties) tie.push_back(o.tie(c));
    for (const auto& c : w.shrubs) shrub.push_back(o.shrub(c));
    std::vector<const mrpw::TfragEntry*> entry(b.of_chunk.size(), nullptr);
    for (const mrpw::TfragEntry& e : w.tfrags)
        if (e.index < entry.size()) entry[e.index] = &e;
    for (const mrpw::TfragEntry* e : entry) chunk.push_back(e != nullptr ? o.chunk(*e) : Mesh{});
    const auto same = [](const auto& x, const auto& y) { return x.size() == y.size() && (x.empty() || std::memcmp(x.data(), y.data(), x.size() * sizeof x[0]) == 0); };
    bool ranges_same = o.ranges.size() == b.ranges.size();  // (word by word: the bytes between a range's are nobody's)
    for (size_t i = 0; ranges_same && i < o.ranges.size(); ++i) {
        const Range &x = o.ranges[i], &y = b.ranges[i];
        ranges_same = x.first_index == y.first_index && x.index_count == y.index_count && x.vertex_base == y.vertex_base && x.texture == y.texture && x.surface == y.surface &&
                      x.two_sided == y.two_sided && x.adds == y.adds && x.hides == y.hides;
    }
    uint32_t apart = 0, looked = 0;
    for (size_t n = 0; n < o.arrays.size() && n < m.arrays.size(); ++n) {
        const TexArray& a = o.arrays[n];
        const Made::Array& got = m.arrays[n];
        std::vector<uint32_t> px;
        for (uint32_t l = 0; l < got.layers && l < a.textures.size(); ++l) {
            const auto& [kind, index] = a.textures[l];
            px.clear();
            add_texels(all[kind][index], a.w, a.h, got.how.mips, o.levels[kind][index], px);
            size_t at = 0;
            for (uint32_t mip = 0; mip < got.how.mips; ++mip) {
                const auto* from = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(got.texels) + static_cast<size_t>(got.how.layer) * l + got.how.at[mip]);
                for (uint32_t y = 0; y < a.h >> mip; ++y)
                    for (uint32_t x = 0; x < a.w >> mip; ++x, ++at, ++looked) apart += __builtin_bswap32(from[y * got.how.row[mip] + x]) != px[at];
            }
        }
    }
    std::printf("[native world] made ahead against made now: vertices %s, terrain %s, indices %s, ranges %s, meshes %s, textures %s, %u of %u texels apart\n", same(o.vertices, b.vertices) ? "same" : "NOT THE SAME",
                same(o.terrain, b.terrain) ? "same" : "NOT THE SAME", same(o.indices, b.indices) ? "same" : "NOT THE SAME", ranges_same ? "same" : "NOT THE SAME",
                same(tie, b.of_tie) && same(shrub, b.of_shrub) && same(chunk, b.of_chunk) ? "same" : "NOT THE SAME",
                o.textures == b.textures && o.arrays.size() == b.arrays.size() && o.arrays.size() == m.arrays.size() ? "same" : "NOT THE SAME", apart, looked);
    std::fflush(stdout);
}

// (capture()) the level is `world`'s: what was made of it ahead is taken. False: nothing was
bool ahead_begin(Capture& c, const mrpw::World& world, const std::vector<mrp::Texture> (&all)[3]) {
    g_made_now.reset();
    std::shared_ptr<Made> made = std::move(g_made_next);
    if (made == nullptr || made->world != &world || made->mesh.of_tie.size() != world.ties.size() || made->mesh.of_shrub.size() != world.shrubs.size()) return false;
    if (knobs().ahead == 2) ahead_check(*made, made->mesh, world, all);
    c.mesh = std::move(made->mesh);
    c.mips = made->mips;
    c.texels.resize(made->arrays.size());  // (theirs are in their surfaces)
    g_made_now = std::move(made);
    return true;
}
// (load_level_gx2) an array's image of what was made ahead: filled by the GPU, the surfaces let go
gpu::Image* ahead_image(const TexArray& a, uint32_t mips, Made::Array& from) {
    gpu::Device& d = *g_gpu.device;
    gpu::Image* const image = from.image != nullptr ? std::exchange(from.image, nullptr) : d.make_image(gpu::ImageKind::Texture, a.w, a.h, from.layers, mips);
    if (image != nullptr) {
        constexpr uint32_t kStep = 64;  // (the commands of so many layers at a time)
        for (uint32_t first = 0; first < from.layers; first += kStep) {
            d.begin_slot(kUploadSlot);
            ::rac::gx2::upload_linear(d, image, from.how, static_cast<const uint8_t*>(from.texels) + static_cast<size_t>(from.how.layer) * first, first, kStep);
            d.sample(image);
            d.submit_slot(kUploadSlot);
            d.wait_slot(kUploadSlot);
        }
    }
    ::rac::gx2::gpu_memory_free(d, std::exchange(from.texels, nullptr));
    return image;
}
// The buffers made ahead with the pictures' vertices and indices behind the files'. Null: they have no room for them (it cannot be), the renderer makes its own
ReadyBuffers* ahead_buffers(Made& m, const Builder& b) {
    gpu::Device& d = *g_gpu.device;
    ReadyBuffers& r = m.ready;
    const size_t vertices = b.vertices.size() - m.vertices, indices = b.indices.size() - m.indices;
    if (vertices > 4 * m.pictures || indices > 6 * m.pictures) return nullptr;
    turn_words(r.vertices->ptr + sizeof(Vertex) * m.vertices, b.vertices.data() + m.vertices, vertices * sizeof(Vertex) / 4);
    std::memcpy(r.indices->ptr + 4 * m.indices, b.indices.data() + m.indices, 4 * indices);
    DCFlushRange(r.indices->ptr + 4 * m.indices, static_cast<uint32_t>(4 * indices));
    ::rac::gx2::written(d, r.vertices, sizeof(Vertex) * b.vertices.size());
    ::rac::gx2::written(d, r.terrain, sizeof(TerrainVertex) * b.terrain.size());
    ::rac::gx2::written(d, r.indices, 4 * b.indices.size());
    if (r.still_vertices != nullptr && r.still_indices != nullptr) {
        ::rac::gx2::written(d, r.still_vertices, r.still_vertices->size);
        ::rac::gx2::written(d, r.still_indices, r.still_indices->size);
        r.still_ranges.resize(b.ranges.size());  // (the pictures' have none)
    }
    return &r;
}

// The level read for the first time (or again: WiiuLevel::again)
void read_level(Live& l, WiiuLevel& w, uint32_t quick, const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level) {
    if (quick == w.refused && ++w.refused_for % 30 != 0) return;
    w.refused = quick;
    if (tables_sum() == 0) return;  // (no level: what the last one left)
    const auto start = std::chrono::steady_clock::now();
    l.world = &world, l.level = level;
    if (texture_mods::on()) {  // (a mod's textures are not among those read here)
        l.failed = true;
        std::fprintf(stderr, "[native world] level %d is the game's to draw: a mod has textures of its own\n", level);
        return;
    }
    uint64_t largest = 0;
    const uint64_t texels = texel_bytes(textures, largest);
    const bool made = g_made_next != nullptr && g_made_next->world == &world;
    l.failed = !room_for(made ? 24ull << 20 : texels + 2 * largest + (48ull << 20), made ? "reading the rest of it takes" : "reading it takes", level, kReadFloor);
    if (l.failed) return g_made_next.reset();
    capture(world, textures, level);
    l.cap = std::move(g_cap);
    g_cap = Capture{};
    l.failed = !l.cap.ready;
    if (l.failed) return;
    l.raw = l.cap.colours;
    track(l.cap, w);
    w.quick = quick, w.places = table_places();
    ++l.rebuilds;
    std::printf("[native world] frame %llu, level %d: read, %zu things of %zu classes, %zu vertices, %zu indices, %zu colours, %.1f MB of texels in %zu arrays, %.0f ms\n",
                static_cast<unsigned long long>(g_frame), level, l.cap.instances.size(), l.cap.classes.size(), l.cap.mesh.vertices.size() + l.cap.mesh.terrain.size(), l.cap.mesh.indices.size(),
                l.cap.colours.size(), mb(texels), l.cap.mesh.arrays.size(), ms_since(start));
    std::fflush(stdout);
}

bool prepare(Live& l, WiiuLevel& w, const float view_proj[16], uint32_t fog_colour, std::vector<uint32_t> (*seen)[3]) {
    if (!l.loaded || l.failed || l.frame != g_frame || g_gpu.renderer == nullptr) return false;
    const auto start = std::chrono::steady_clock::now();
    const RoundToNearest nearest;
    take_colours(l, w.relit);
    w.relit_n += static_cast<uint32_t>(w.relit.size());
    g_gpu.renderer->change(w.relit, l.cap.wind, w.moved);
    w.relit.clear(), w.moved.clear();
    l.view = view_for(l.cap, view_proj, fog_colour);
    l.view.detail_error = knobs().steps * 2.0f * l.view.tan_x / 1920.0f;
    cull_world(l.made, l.view, l.list);
    if (knobs().near_first) g_gpu.renderer->near_first(l.view, l.list);
    g_gpu.renderer->prepare(l.view, l.list, w.seen);
    if (seen != nullptr && g_wiiu_view.first) {
        // Relighting writes back to the game. Keep its visibility identical
        // to the unsplit camera, even for portrait or ultrawide halves.
        const DrawList* lighting = &l.list;
        if (g_wiiu_view.count > 1) {
            static DrawList full;
            View camera = l.view;
            camera.tan_x *= g_view_draw_widen / g_wiiu_view.widen(g_view_draw_widen);
            cull_world(l.made, camera, full);
            lighting = &full;
        }
        for (const Group& g : lighting->groups) {
            std::vector<uint32_t>& out = (*seen)[kind_of(l.cap.classes[g.cls].kind)];
            for (uint32_t i = g.first; i < g.first + g.count; ++i) out.push_back(w.things[lighting->items[i].instance].own);
        }
    }
    w.prepared = g_frame;
    w.ms_prepare += ms_since(start);
    return true;
}

// The level's plainer shapes (world_steps.h), some seconds' work: done while it is played, on the time core 0 has left, by a thread behind all others there, from what the
// load lets go. Until then every thing is drawn in its own shape, which is the same picture.
struct Plainer {
    rac1::PinnedThread thread;
    std::atomic<bool> stop{false}, done{false};
    bool busy = false;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<Range> ranges;
    std::vector<Mesh> meshes;
    std::vector<WorldClass> classes;       // (each with one instance: its first)
    std::vector<WorldInstance> instances;
    std::vector<Placement> placements;
    WorldSteps steps;
    StillMeshes still;
    gpu::Buffer* buffer = nullptr;
    std::chrono::steady_clock::time_point from;
    double ms = 0;
};
Plainer g_plainer;

void plainer_work() {
    Plainer& p = g_plainer;
    const auto start = std::chrono::steady_clock::now();
    const RoundToNearest nearest;
    const WorldLevel level{p.classes, p.instances, p.placements, {}, 0};
    WorldMeshes m{p.vertices, {}, p.indices, p.ranges, p.meshes, {}, {}, {}};
    if (world_steps(level, m, p.steps, &p.stop)) {
        m.step_indices = p.steps.indices, m.step_ranges = p.steps.ranges;
        still_meshes(level, m, p.still);
        const size_t bytes = 4 * p.still.step_indices.size();
        if (bytes != 0 && !p.stop && ::rac::platform::memory_left() > bytes + kLoadFloor) p.buffer = g_gpu.device->make_buffer(gpu::BufferKind::Index, bytes);
        if (p.buffer != nullptr) std::memcpy(p.buffer->ptr, p.still.step_indices.data(), bytes), DCFlushRange(p.buffer->ptr, static_cast<uint32_t>(bytes));
    }
    std::vector<Vertex>().swap(p.vertices);
    std::vector<uint32_t>().swap(p.indices);
    std::vector<uint32_t>().swap(p.steps.indices);
    std::vector<StillVertex>().swap(p.still.vertices);
    std::vector<uint32_t>().swap(p.still.indices);
    p.ms = ms_since(start);
    p.done.store(true, std::memory_order_release);
}
void plainer_start(Capture& c) {
    Plainer& p = g_plainer;
    if (::rac::platform::memory_left() < 16 * c.mesh.indices.size() + kLoadFloor) return;  // (its lists, and what it makes)
    p.vertices = std::move(c.mesh.vertices), p.indices = std::move(c.mesh.indices);
    p.ranges = c.mesh.ranges, p.meshes = c.mesh.meshes, p.classes = c.classes;
    p.instances.resize(p.classes.size()), p.placements.resize(p.classes.size());
    for (size_t k = 0; k < p.classes.size(); ++k) {
        WorldClass& w = p.classes[k];
        if (w.instance_count != 0) p.instances[k] = c.instances[w.first_instance], p.placements[k] = c.placements[w.first_instance], w.first_instance = static_cast<uint32_t>(k), w.instance_count = 1;
    }
    p.stop = false, p.done = false, p.busy = true;
    p.from = std::chrono::steady_clock::now();
    if (knobs().steps_now) plainer_work();
    else if (!p.thread.start(0, 29, "native world shapes", plainer_work, 128u * 1024u)) p.busy = false;
}
// The shapes of the level at hand from the next frame on, once they are there
void plainer_take(Live& l) {
    Plainer& p = g_plainer;
    if (!p.busy || !p.done.load(std::memory_order_acquire)) return;
    if (p.thread.joinable()) p.thread.join();
    p.busy = false;
    if (gpu::Buffer* const b = std::exchange(p.buffer, nullptr); b != nullptr) {
        g_gpu.device->wrote(b, 0, b->size);
        g_gpu.renderer->set_steps(b, std::move(p.still.steps), true);
        for (size_t k = 0; k < l.cap.classes.size(); ++k) std::copy_n(p.steps.shapes.begin() + static_cast<ptrdiff_t>(k * kWorldSteps), kWorldSteps, l.cap.classes[k].steps);
    }
    std::printf("[native world] level %d: plainer shapes after %.1f s, %.0f ms from first to last, %zu indices, %.1f MB left\n", l.level, ms_since(p.from) / 1000.0, p.ms, p.still.step_indices.size(),
                mb(::rac::platform::memory_left()));
    std::vector<uint32_t>().swap(p.still.step_indices);
}
void plainer_stop() {
    Plainer& p = g_plainer;
    if (!p.busy) return;
    p.stop = true;
    if (p.thread.joinable()) p.thread.join();
    p.busy = false;
    if (gpu::Buffer* const b = std::exchange(p.buffer, nullptr); b != nullptr) g_gpu.device->destroy(b);
}

// The level's buffers and textures made, what they were made from let go
bool load_level_gx2(Live& l, void (*room)()) {
    Capture& c = l.cap;
    const auto start = std::chrono::steady_clock::now();
    if (room != nullptr && knobs().stage >= 4) room();
    uint64_t texels = 0, largest = 0;
    for (const auto& t : c.texels) texels += 4 * t.size(), largest = std::max<uint64_t>(largest, 4 * t.size());
    const std::shared_ptr<Made> made = std::move(g_made_now);  // (what is left of it goes at the end)
    uint64_t images = 0;  // (its arrays' that have none yet)
    if (made != nullptr)
        for (const Made::Array& a : made->arrays)
            if (a.image == nullptr) images += a.how.layer * static_cast<uint64_t>(a.layers);
    const uint64_t buffers = (made != nullptr ? images : c.mesh.vertices.size() * sizeof(Vertex) + c.mesh.terrain.size() * sizeof(TerrainVertex) + 4 * c.mesh.indices.size()) +
                             kSlots * (4 * c.colours.size() + sizeof(Placement) * c.instances.size()) + 4 * c.colours.size();
    // (each array's texels go once it is made: what is taken more than now is the largest one's image, a few layers' staging and linear copy)
    if (!room_for(largest + 2 * kUploadStep + buffers + (4ull << 20), "loading it takes", l.level, kLoadFloor)) return false;
    g_gpu.device->wait_idle();
    std::string note = "out of memory";
    std::vector<Relit> taken;  // (in the colours it is loaded with)
    take_colours(l, taken);
    bool ok = true;
    for (size_t i = 0; ok && i < c.mesh.arrays.size(); ++i) {
        TexArray& a = c.mesh.arrays[i];
        a.image = a.packed ? ::rac::gx2::packed_image(a.packed) :
                  made != nullptr && i < made->arrays.size() ? ahead_image(a, c.mips[i], made->arrays[i])
                                                             : make_array(a.w, a.h, static_cast<uint32_t>(a.textures.size()), c.mips[i], c.texels[i]);
        ok = a.image != nullptr;
        std::vector<uint32_t>().swap(c.texels[i]);
    }
    if (ok) {
        const std::vector<Texture> images = textures_of(c);
        l.made = {c.classes, c.instances, c.placements, c.boxes, ++g_generation};
        const WorldMeshes meshes{c.mesh.vertices, c.mesh.terrain, c.mesh.indices, c.mesh.ranges, c.mesh.meshes, images, c.stand_ins, c.colours};
        if (made != nullptr) g_ready_buffers = ahead_buffers(*made, c.mesh);
        ok = g_gpu.renderer->load(l.made, meshes, note);
    }
    if (!ok) {
        std::fprintf(stderr, "[native world] level %d is the game's to draw: %s\n", l.level, note.c_str());
        return false;
    }
    if (knobs().steps > 0.0f) plainer_start(c);
    std::vector<Vertex>().swap(c.mesh.vertices);  // (the renderer has its own)
    std::vector<TerrainVertex>().swap(c.mesh.terrain);
    std::vector<uint32_t>().swap(c.mesh.indices);
    std::printf("[native world] level %d: loaded%s, %.1f MB of textures, %.1f of buffers, %.0f ms, %.1f MB left\n", l.level, made != nullptr ? " (made ahead)" : "", mb(texels), mb(buffers), ms_since(start),
                mb(::rac::platform::memory_left()));
    std::fflush(stdout);
    return true;
}

void drop_level(Live& l) {
    plainer_stop();
    g_made_now.reset();
    if (g_gpu.device != nullptr) {
        g_gpu.device->wait_idle();
        drop_textures(l.cap);
    }
    g_gpu.renderer.reset();
    Live next;
    next.rebuilds = l.rebuilds, next.draws = l.draws, next.colours = l.colours;
    l = std::move(next);
    g_wiiu = WiiuLevel{};
}
void give_up(Live& l) {  // (none of it is needed any more: the game draws this level)
    const void* const world = l.world;
    const int level = l.level;
    drop_level(l);
    l.world = world, l.level = level, l.failed = true;
}
bool ready_gx2(Live& l, void (*room)()) {
    if (!drawing() || !l.cap.ready || l.failed || l.frame != g_frame) return false;
    if (l.loaded) return true;
    if (!start_gpu() || !load_level_gx2(l, room)) return give_up(l), false;
    return l.loaded = true;
}
void figures(Live& l, WiiuLevel& w) {
    const uint32_t every = knobs().log;
    if (++w.frames < every || every == 0) return;
    const WorldRenderer::Stats& s = g_gpu.renderer->stats();
    const double n = w.frames;
    std::printf("[native world] %u frames, ms each: read %.2f, worked out %.2f, drawn %.2f; %u colours (%u by turns) and %u places changed; now %s, %llu of them the terrain's, %llu from the small vertices (%u draws); %.0f MB left\n", w.frames, w.ms_read / n, w.ms_prepare / n,
                w.ms_draw / n, w.relit_n, w.turns_n, w.moved_n, account(l.list.visible, s).c_str(), static_cast<unsigned long long>(s.terrain_triangles), static_cast<unsigned long long>(s.still_triangles), s.still, mb(::rac::platform::memory_left()));
    w.frames = w.relit_n = w.moved_n = w.turns_n = 0;
    w.ms_read = w.ms_prepare = w.ms_draw = 0;
}
}  // namespace

// orig: (host) see world_adapter.h
bool g_hurried = false;

// orig: (host) see world_adapter.h
void update(const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level, const std::vector<uint32_t>* const (&notes)[3]) {
    const std::lock_guard<std::mutex> hold(g_wiiu_lock);
    if (g_gpu.failed || knobs().stage < 1) return;
    const auto start = std::chrono::steady_clock::now();
    Live& l = g_live;
    WiiuLevel& w = g_wiiu;
    l.frame = ~0ull;
    if (l.world != nullptr && (l.world != &world || l.level != level)) {  // (it cannot be: begin_gx2 comes before another level's load)
        w.again = true;
        return;
    }
    if (l.failed) {
        if (g_retry.at != 0 && g_retry.level == level && g_frame >= g_retry.at) g_retry.at = 0, w.again = true;
        return;
    }
    const uint32_t quick = tables_quick();
    if (quick == 0) return;  // (no level in memory: the game's to draw)
    if (l.world == nullptr) {
        read_level(l, w, quick, world, textures, level);
        if (!l.cap.ready) return;
    } else {
        read_frame(l.cap);
        // The extra view takes fresh camera zones and fog above, then builds
        // its own visible list. Level tables, colours and movement are shared.
        if (g_wiiu_view.count > 1 && !g_wiiu_view.first) {
            l.frame = g_frame;
            return;
        }
        if (quick == w.quick) {
            w.other_for = 0;
            read_classes(l.cap, w);
            bool all = false;
            for (int k = 0; k < 3; ++k) {
                if (notes[k] == nullptr) {  // (too many to be noted)
                    all = true;
                    continue;
                }
                const std::vector<uint32_t>& of = w.source_of[k];
                for (const uint32_t own : *notes[k])
                    if (own < of.size() && of[own] != kNone) look_at_colours(l, of[own]);
            }
            const auto things = static_cast<uint32_t>(w.things.size()), sources = static_cast<uint32_t>(l.cap.sources.size()), every = knobs().every * (g_hurried ? knobs().hurried : 1);
            look_around(l, w, (things + every - 1) / every, all ? sources : (sources + 2 * every - 1) / (2 * every));
        } else {  // (other tables: the level drawn as it was read until they stay the same for a while, then followed or read again)
            if (quick != w.other) w.other = quick, w.other_for = 0;
            if (++w.other_for == 8 && same_things(l.cap)) {
                follow(l, w, quick);
            } else if (w.other_for == 8) {
                std::printf("[native world] frame %llu, level %d: its tables are others, read again\n", static_cast<unsigned long long>(g_frame), level);
                w.again = true;
            }
        }
        w.ms_read += ms_since(start);
    }
    l.frame = g_frame;
}

// orig: (host) see world_adapter.h
void begin_gx2(bool new_level) {
    const std::lock_guard<std::mutex> hold(g_wiiu_lock);
    if (new_level) g_retry = Retry{};
    if ((new_level || g_wiiu.again) && (g_live.world != nullptr || g_live.loaded)) drop_level(g_live);
    if (knobs().stage >= 1 && g_gpu.renderer == nullptr && !g_gpu.failed) start_gpu();  // (without its shaders nothing is read either)
}
// orig: (host) see world_adapter.h
std::shared_ptr<void> ahead(const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level) {
    if (!drawing() || knobs().stage < 4 || knobs().ahead == 0 || pack::enabled() || texture_mods::on()) return nullptr;
    {
        const std::lock_guard<std::mutex> hold(g_wiiu_lock);
        if (g_gpu.failed || g_gpu.device == nullptr) return nullptr;  // (the first level of all: made at its first frame)
    }
    return make_ahead(world, textures, level);
}
// orig: (host) see world_adapter.h
void give_ahead(std::shared_ptr<void> made) {
    const std::lock_guard<std::mutex> hold(g_wiiu_lock);
    g_made_next = std::static_pointer_cast<Made>(std::move(made));
}
// orig: (host) see world_adapter.h
bool loaded_gx2() { return knobs().stage >= 4 && g_live.loaded && !g_live.failed && g_live.frame == g_frame; }
// orig: (host) see world_adapter.h
bool to_load_gx2() { return knobs().stage >= 4 && g_live.cap.ready && !g_live.failed && g_live.frame == g_frame; }
// orig: (host) see world_adapter.h
bool draws_gx2() { return drawing() && knobs().stage >= 4 && !g_gpu.failed && g_gpu.renderer != nullptr && !texture_mods::on(); }

// orig: (host) see world_adapter.h
bool prepare_gx2(const float view_proj[16], uint32_t fog_colour, std::vector<uint32_t> (*seen)[3]) {
    const std::lock_guard<std::mutex> hold(g_wiiu_lock);
    return prepare(g_live, g_wiiu, view_proj, fog_colour, seen);
}

// orig: (host) see world_adapter.h
bool ready() {
    const std::lock_guard<std::mutex> hold(g_wiiu_lock);
    return ready_gx2(g_live, nullptr);
}

// orig: (host) see world_adapter.h
bool draw_gx2(const GameTarget& t, int x, int y, int w, int h, const float view_proj[16], uint32_t fog_colour) {
    const std::lock_guard<std::mutex> hold(g_wiiu_lock);
    Live& l = g_live;
    WiiuLevel& s = g_wiiu;
    if (w <= 0 || h <= 0 || knobs().stage < 1) return false;
    g_wiiu_restore = t.restore;  // (the load's uploads change the GPU's state behind the game's context)
    if (!ready_gx2(l, t.room) || knobs().stage < 2) return false;
    if (s.prepared != g_frame && !prepare(l, s, view_proj, fog_colour, nullptr)) return false;  // (the level's first frame, just loaded)
    if (knobs().stage < 3) return figures(l, s), false;
    const auto start = std::chrono::steady_clock::now();
    plainer_take(l);
    ++g_wiiu_frames;
    const int slot = static_cast<int>(evk::frame_index());
    const ::rac::gx2::Gx2Target target{static_cast<const GX2ColorBuffer*>(t.colour), static_cast<GX2DepthBuffer*>(t.depth), t.after, t.user};
    g_wiiu_target = &target;
    const Rect4 at{x, y, w, h};
    const bool sky_late = knobs().sky_late && t.sky != nullptr;
    if (!sky_late && t.sky != nullptr) t.sky();
    const auto over_sky = [&] {  // (after what covers: the game's sky with its own states, then the rest with ours again)
        if (t.mark != nullptr) t.mark(0);
        if (!sky_late) return true;
        gpu::Device& d = *g_gpu.device;
        d.leave_rendering();
        d.end_external();
        t.sky();
        d.begin_external(&target, slot, false);
        if (!d.join_rendering(0, 0, 0)) return false;
        d.set_viewport(static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f);
        const int x0 = std::max(x, 0), y0 = std::max(y, 0);
        d.set_scissor({x0, y0, static_cast<uint32_t>(std::max(x + w - x0, 0)), static_cast<uint32_t>(std::max(y + h - y0, 0))});
        return true;
    };
    const bool ok = in_game(at, slot, true, [&] { return g_gpu.renderer->begin_frame(slot, {}, l.cap.wind), true; }, [&] {
        if (knobs().stage < 4) return false;
        const bool drawn = g_gpu.renderer->draw(l.view, l.list, over_sky, s.seen);
        if (t.mark != nullptr) t.mark(1);
        return drawn;
    });
    g_wiiu_target = nullptr;
    s.ms_draw += ms_since(start);
    ++l.draws;
    figures(l, s);
    return ok;
}

// orig: (host) see world_adapter.h
void give_up_gx2() {
    const std::lock_guard<std::mutex> hold(g_wiiu_lock);
    if (g_live.world == nullptr || g_live.failed) return;
    std::fprintf(stderr, "[native world] level %d is the game's to draw from here on: a frame of it was not drawn\n", g_live.level);
    give_up(g_live);
}
