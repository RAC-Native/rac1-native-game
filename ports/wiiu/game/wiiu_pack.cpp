// One sequential stream per planet. No PCSX2 names, decoding or copies at draw time.
#include "wiiu_pack.h"
#include "wiiu_heap.h"
#include <runtime/kernel/disc.h>
#include <platform/platform.h>
#include <sys/stat.h>
#include <host/level_slots.h>
#include <gx2/mem.h>
#include <gx2/surface.h>
#include <gx2/utils.h>
#include <coreinit/cache.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace rac1::pack {
struct Index {
    std::map<std::pair<unsigned, unsigned>, Match> slots;
};

namespace {
std::atomic<unsigned> live{0};

struct Header {
    char magic[4], serial[12];
    unsigned level, arrays, slots, bytes;
};
struct Descriptor {
    unsigned group, w, h, bc1, layers, bytes;
};
struct Slot {
    unsigned kind, id, w, h, array;
    uint16_t layer;
    uint8_t lo, hi;
};
static_assert(sizeof(Header) == 32 && sizeof(Descriptor) == 24 && sizeof(Slot) == 24);

bool read(FILE* f, void* dst, unsigned bytes) {
    auto* out = static_cast<unsigned char*>(dst);
    while (bytes) {
        const unsigned n = std::min(bytes, 512u << 10);
        if (std::fread(out, 1, n, f) != n) return false;
        out += n;
        bytes -= n;
    }
    return true;
}

bool layout(const Descriptor& d, GX2Texture& t) {
    if (d.group < 2 || d.group > 4 || !std::has_single_bit(d.w) || !std::has_single_bit(d.h) ||
        d.w > 512 || d.h > 512 || d.bc1 > 1 || (d.bc1 && d.group != 2) ||
        !d.layers || d.layers > 512 || (d.group == 4 && d.layers != 1)) return false;
    auto& s = t.surface;
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D_ARRAY;
    s.width = d.w;
    s.height = d.h;
    s.depth = t.viewNumSlices = d.layers;
    s.mipLevels = t.viewNumMips = std::bit_width(std::max(d.w, d.h));
    s.format = d.bc1 ? GX2_SURFACE_FORMAT_UNORM_BC1 : GX2_SURFACE_FORMAT_UNORM_BC3;
    s.use = GX2_SURFACE_USE_TEXTURE;
    s.tileMode = GX2_TILE_MODE_TILED_1D_THIN1;
    t.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
    GX2CalcSurfaceSizeAndAlignment(&s);
    GX2InitTextureRegs(&t);
    if (s.imageSize + s.mipmapSize != d.bytes || !s.alignment || s.imageSize % s.alignment) {
        std::printf("[pack] %ux%ux%u BC%u: %u file, %u + %u GX2, pitch %u align %u, %u levels\n",
                    d.w, d.h, d.layers, d.bc1 ? 1u : 3u, d.bytes, s.imageSize, s.mipmapSize, s.pitch, s.alignment, s.mipLevels);
        return false;
    }
    return true;
}

const char* parse(FILE* f, int id, Index& index) {
    Header h;
    if (!read(f, &h, sizeof h) || std::memcmp(h.magic, "TP02", 4) || h.level != unsigned(id) ||
        !h.arrays || h.arrays > 256 || !h.slots || h.slots > 4096 || h.bytes > (64u << 20))
        return "invalid or empty header";
    char serial[12]{};
    unsigned at = 0;
    for (char c : disc_boot_elf())
        if (c != '.' && at < sizeof serial) serial[at++] = c == '_' ? '-' : c;
    if (std::memcmp(serial, h.serial, sizeof serial)) return "different disc";
    if (wiiu_heap().left() < h.bytes + (104u << 20)) return "low memory";
    std::vector<Descriptor> desc(h.arrays);
    std::vector<Image> arrays;
    if (!read(f, desc.data(), h.arrays * sizeof(Descriptor))) return "short descriptors";
    unsigned left = h.bytes;
    for (const auto& d : desc) {
        auto a = std::make_shared<Array>();
        if (d.bytes > left || !layout(d, a->tex)) return "invalid GX2 layout";
        left -= d.bytes;
        if (d.group == 3) {
            a->least.resize(d.layers);
            a->most.resize(d.layers, 255);
        }
        arrays.push_back(std::move(a));
    }
    if (left) return "invalid total";
    for (unsigned i = 0; i < h.slots; ++i) {
        Slot r;
        if (!read(f, &r, sizeof r) || r.array >= arrays.size() || r.layer >= desc[r.array].layers ||
            std::max(2u, r.kind) != desc[r.array].group) return "invalid slot";
        if (r.kind == 3) {
            arrays[r.array]->least[r.layer] = r.lo;
            arrays[r.array]->most[r.layer] = r.hi;
        }
        index.slots[{r.kind, r.id}] = {arrays[r.array], r.layer, r.w, r.h};
    }
    for (const auto& a : arrays) {
        auto& s = a->tex.surface;
        const unsigned bytes = s.imageSize + s.mipmapSize;
        s.image = memalign(s.alignment, bytes);
        if (!s.image) return "out of memory";
        if (!read(f, s.image, bytes)) return "short payload";
        if (s.mipmapSize) s.mipmaps = static_cast<char*>(s.image) + s.imageSize;
        DCFlushRange(s.image, bytes);
    }
    for (const auto& a : arrays) a->resident = true;
    live += h.bytes;
    return nullptr;
}
} // namespace

Array::~Array() {
    auto& s = tex.surface;
    if (s.image) {
        std::free(s.image);
        if (resident && !(live -= s.imageSize + s.mipmapSize)) std::printf("[pack] released all arrays\n");
    }
}

GX2Texture Array::bind() const {
    const auto& s = tex.surface;
    GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, s.image, s.imageSize + s.mipmapSize);
    return tex;
}

namespace {
const std::string& setting() {
    static const std::string p = (platform::config_dir() / "texture_pack.txt").string();
    return p;
}
bool& choice() {
    static bool value = [] {
        FILE* f = std::fopen(setting().c_str(), "rb");
        if (!f) return false;
        const int c = std::fgetc(f);
        std::fclose(f);
        return c == '1';
    }();
    return value;
}
}

bool installed() {
    static const bool present = [] {
        struct stat st{};
        return stat("packs", &st) == 0 && S_ISDIR(st.st_mode);
    }();
    return present;
}

bool enabled() {
    static const bool on = [] {
        const char* e = std::getenv("RAC1_WIIU_PACK");
        return e ? std::atoi(e) != 0 : choice();
    }();
    return on;
}

bool selected() { return choice(); }

void select(bool on) {
    enabled();  // freeze the current launch before changing the next one
    if (platform::write_file_replace(setting(), on ? "1\n" : "0\n", 2)) choice() = on;
    else std::printf("[pack] could not save %s\n", setting().c_str());
}

Level load(int level) {
    if (!enabled()) return {};
    static std::mutex lock;
    static int current = -1;
    static Level loaded;
    std::scoped_lock guard(lock);
    if (level_slot() >= 19) level = -1;
    if (current == level) return loaded;
    current = level;
    loaded.reset();
    if (level < 0 || level >= 19) return {};
    const auto start = std::chrono::steady_clock::now();
    char name[64];
    std::snprintf(name, sizeof name, "packs/level%d.tp", level);
    auto index = std::make_shared<Index>();
    FILE* f = std::fopen(name, "rb");
    const char* error = f ? parse(f, level, *index) : "missing";
    if (f) std::fclose(f);
    if (error) {
        std::printf("[pack] %s: %s, using originals\n", name, error);
        return {};
    }
    loaded = index;
    const auto heap = wiiu_heap();
    std::printf("[pack] %s: %zu slots, %.0f ms, %u KiB live, %u KiB heap used, %u KiB free\n",
                name, index->slots.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()-start).count(),
                live.load() >> 10, (heap.small_used + heap.big_used) >> 10, heap.left() >> 10);
    return loaded;
}

const Match* find(const Level& level, unsigned kind, unsigned slot, unsigned w, unsigned h) {
    if (!level) return nullptr;
    auto it = level->slots.find({kind, slot});
    return it != level->slots.end() && it->second.w == w && it->second.h == h ? &it->second : nullptr;
}
} // namespace rac1::pack
