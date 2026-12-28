// See texture_mods.h.
#include <game/render/texture_mods.h>

#include <runtime/kernel/mods.h>

#include <platform/platform.h>

#include <stb_image.h>        // (its implementation: static_skinned_render.cpp, with TinyGLTF's)
#include <stb_image_write.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rac1::texture_mods {

namespace {
std::mutex g_lock;
bool g_indexed = false;
bool g_details = false;
std::unordered_map<uint64_t, std::filesystem::path> g_pngs;                 // the mods' textures by hash
std::unordered_map<uint64_t, BorrowedTexture> g_borrowed;                   // and those borrowed from another game, in place of a PNG
// decoded (null: the PNG could not be read), those used last kept: find
struct Loaded {
    std::shared_ptr<const Image> img;
    size_t bytes = 0;
    uint64_t used = 0;
};
std::unordered_map<uint64_t, Loaded> g_loaded;
size_t g_loaded_bytes = 0;
uint64_t g_uses = 0;
std::atomic<bool> g_dump{false};
std::atomic<int> g_on{-1};  // -1: not decided yet
std::set<uint64_t> g_dumped;
std::atomic<size_t> g_replaced{0};
std::set<uint64_t> g_replaced_seen, g_generated;
constexpr size_t kMaxDumps = 20000;  // (a guard: a screen that makes new pictures every frame)

// orig: (none) — enhancement: "0123456789abcdef.png" (any case) to its hash; false for other names
bool name_hash(const std::string& file, uint64_t& out) {
    if (file.size() != 20) return false;
    std::string ext = file.substr(16);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext != ".png") return false;
    uint64_t v = 0;
    for (size_t i = 0; i < 16; ++i) {
        const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(file[i])));
        if (c >= '0' && c <= '9') v = v << 4 | static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v = v << 4 | static_cast<uint64_t>(c - 'a' + 10);
        else return false;
    }
    out = v;
    return true;
}

// orig: (none) — enhancement: the mods' textures indexed (once; g_lock held)
void index_pngs() {
    if (g_indexed) return;
    g_indexed = true;
    for (const auto& [rel, path] : mods_files("textures")) {
        uint64_t h = 0;
        if (!name_hash(path.filename().string(), h)) continue;
        if (!g_pngs.emplace(h, path).second)
            std::fprintf(stderr, "[mods] texture %016llx twice: %s kept, %s ignored\n", static_cast<unsigned long long>(h), g_pngs[h].string().c_str(),
                         path.string().c_str());
    }
    // Explicit texture replacements take priority over generated details.
    if (g_details) {
        for (const auto& entry : mods_files("detail/textures")) {
            uint64_t h = 0;
            if (name_hash(entry.second.filename().string(), h) && g_pngs.emplace(h, entry.second).second) g_generated.insert(h);
        }
    }
    for (BorrowedTexture& b : mods_borrowed_textures()) {
        g_pngs.erase(b.hash);  // (a later mod's, or a generated detail)
        g_generated.erase(b.hash);
        const uint64_t h = b.hash;
        g_borrowed.emplace(h, std::move(b));
    }
    if (!g_borrowed.empty()) std::printf("[mods] %zu textures from other games\n", g_borrowed.size());
    if (!g_pngs.empty()) std::printf("[mods] %zu replacement textures\n", g_pngs.size());
}

// orig: (none) — enhancement: the mips under the largest, each a 2 x 2 box of the one above (an odd size's last row / column counted once)
void make_mips(Image& img) {
    uint32_t cw = img.w, ch = img.h;
    while (cw > 1 || ch > 1) {
        const uint32_t nw = std::max(1u, cw / 2), nh = std::max(1u, ch / 2);
        const std::vector<uint32_t>& up = img.mips.back();
        std::vector<uint32_t> dn(static_cast<size_t>(nw) * nh);
        for (uint32_t y = 0; y < nh; ++y)
            for (uint32_t x = 0; x < nw; ++x) {
                uint32_t sum[4] = {0, 0, 0, 0};
                const uint32_t x0 = std::min(cw - 1, x * 2), x1 = std::min(cw - 1, x * 2 + 1), y0 = std::min(ch - 1, y * 2), y1 = std::min(ch - 1, y * 2 + 1);
                for (const uint32_t c : {up[y0 * cw + x0], up[y0 * cw + x1], up[y1 * cw + x0], up[y1 * cw + x1]})
                    for (int k = 0; k < 4; ++k) sum[k] += (c >> (8 * k)) & 0xff;
                dn[static_cast<size_t>(y) * nw + x] = (sum[0] + 2) / 4 | ((sum[1] + 2) / 4) << 8 | ((sum[2] + 2) / 4) << 16 | ((sum[3] + 2) / 4) << 24;
            }
        img.mips.push_back(std::move(dn));
        cw = nw;
        ch = nh;
    }
}

// orig: (none) — enhancement: a texture of another game as a replacement
std::shared_ptr<const Image> load(const BorrowedTexture& b) {
    auto img = std::make_shared<Image>();
    img->w = b.w;
    img->h = b.h;
    img->opaque = std::all_of(b.px->begin(), b.px->end(), [](uint32_t c) { return c >> 24 >= 0x80; });
    img->mips.push_back(*b.px);
    make_mips(*img);
    return img;
}

// orig: (none) — enhancement: a PNG decoded to RGBA with the GS's alpha (0..255 -> 0..0x80), its mip chain made
std::shared_ptr<const Image> load(const std::filesystem::path& path, bool generated) {
    std::FILE* f = platform::open_file(path, "rb");
    if (f == nullptr) return nullptr;
    int w = 0, h = 0, n = 0;
    stbi_uc* data = stbi_load_from_file(f, &w, &h, &n, 4);
    std::fclose(f);
    if (data == nullptr || w <= 0 || h <= 0 || w > 8192 || h > 8192) {
        std::fprintf(stderr, "[mods] %s: not a PNG the game reads (%s)\n", path.string().c_str(), data == nullptr ? stbi_failure_reason() : "past 8192 pixels");
        if (data != nullptr) stbi_image_free(data);
        return nullptr;
    }
    auto img = std::make_shared<Image>();
    img->generated = generated;
    img->w = static_cast<uint32_t>(w);
    img->h = static_cast<uint32_t>(h);
    std::vector<uint32_t> px(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < px.size(); ++i) {
        const stbi_uc* p = data + i * 4;
        const uint32_t a = (static_cast<uint32_t>(p[3]) * 128u + 127u) / 255u;
        if (a < 0x80) img->opaque = false;
        px[i] = static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | a << 24;
    }
    stbi_image_free(data);
    img->mips.push_back(std::move(px));
    make_mips(*img);
    return img;
}

// orig: (none) — enhancement: the replacements used least recently forgotten while those held pass 256 MB (RAC1_TEX_MODS_MB, testing),
// but the last one (g_lock held). A level's textures and the 2D's are asked for once each and then live on the GPU; who still holds an
// image keeps it, and one asked for again is read from its PNG again
void trim() {
    static const size_t kMost = [] {
        const char* e = std::getenv("RAC1_TEX_MODS_MB");
        const int mb = e != nullptr ? std::atoi(e) : 0;
        return static_cast<size_t>(mb > 0 ? mb : 256) << 20;
    }();
    if (g_loaded_bytes <= kMost) return;
    std::vector<std::pair<uint64_t, uint64_t>> order;  // (last use, hash)
    for (const auto& [h, l] : g_loaded)
        if (l.img != nullptr && l.used != g_uses) order.emplace_back(l.used, h);
    std::sort(order.begin(), order.end());
    for (const auto& [used, h] : order) {
        if (g_loaded_bytes <= kMost) break;
        const auto it = g_loaded.find(h);
        g_loaded_bytes -= it->second.bytes;
        g_loaded.erase(it);
    }
}

// orig: (none) — enhancement: a texture written to the dump (g_lock held)
void dump(uint64_t hsh, uint32_t w, uint32_t h, const uint32_t* px, const char* kind) {
    if (g_dumped.size() >= kMaxDumps || !g_dumped.insert(hsh).second) return;
    const std::filesystem::path dir = dump_dir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    char name[32];
    std::snprintf(name, sizeof name, "%016llx.png", static_cast<unsigned long long>(hsh));
    const std::filesystem::path path = dir / name;
    if (!std::filesystem::exists(path, ec)) {
        std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
        for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
            const uint32_t c = px[i];
            rgba[i * 4 + 0] = static_cast<uint8_t>(c);
            rgba[i * 4 + 1] = static_cast<uint8_t>(c >> 8);
            rgba[i * 4 + 2] = static_cast<uint8_t>(c >> 16);
            rgba[i * 4 + 3] = static_cast<uint8_t>(std::min(255u, (c >> 24) * 255u / 128u));
        }
        std::vector<uint8_t> png;
        stbi_write_png_to_func([](void* ctx, void* data, int size) {
            auto* out = static_cast<std::vector<uint8_t>*>(ctx);
            out->insert(out->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
        }, &png, static_cast<int>(w), static_cast<int>(h), 4, rgba.data(), static_cast<int>(w) * 4);
        if (png.empty() || !platform::write_file_replace(path, png.data(), png.size())) {
            std::fprintf(stderr, "[mods] cannot write %s\n", path.string().c_str());
            return;
        }
        if (std::FILE* f = platform::open_file(dir / "index.txt", "a")) {
            std::fprintf(f, "%016llx %s %ux%u\n", static_cast<unsigned long long>(hsh), kind, w, h);
            std::fclose(f);
        }
    }
    if (g_dumped.size() == kMaxDumps) std::fprintf(stderr, "[mods] %zu textures dumped: no more in this run\n", kMaxDumps);
}
}  // namespace

// orig: (none) — enhancement (texture_mods.h)
void enable_details(bool enabled) {
    std::scoped_lock lock(g_lock);
    g_details = enabled;
}

// orig: (none) — enhancement (texture_mods.h)
bool on() {
    int v = g_on.load(std::memory_order_acquire);
    if (v < 0) {
        std::scoped_lock lock(g_lock);
        index_pngs();
        static const bool env_dump = [] {
            const char* e = std::getenv("RAC1_TEX_DUMP");
            return e != nullptr && *e != 0 && std::strcmp(e, "0") != 0;
        }();
        if (env_dump) g_dump = true;
        v = !g_pngs.empty() || !g_borrowed.empty() ? 1 : 0;
        g_on.store(v, std::memory_order_release);
    }
    return v != 0 || g_dump.load(std::memory_order_relaxed);
}

// orig: (none) — enhancement (texture_mods.h)
uint64_t hash(uint32_t w, uint32_t h, const uint32_t* px) {
    uint64_t v = 14695981039346656037ull;
    auto mix = [&v](uint32_t x) { v = (v ^ x) * 1099511628211ull; };
    mix(w);
    mix(h);
    const size_t n = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < n; ++i) mix(px[i]);
    return v;
}

// orig: (none) — enhancement (texture_mods.h)
std::shared_ptr<const Image> find(uint32_t w, uint32_t h, const uint32_t* px, const char* kind) {
    if (!on() || w == 0 || h == 0 || px == nullptr) return nullptr;
    const uint64_t hsh = hash(w, h, px);
    std::scoped_lock lock(g_lock);
    if (kind != nullptr && g_dump.load(std::memory_order_relaxed)) dump(hsh, w, h, px, kind);
    const auto it = g_pngs.find(hsh);
    const auto other = g_borrowed.find(hsh);
    if (it == g_pngs.end() && other == g_borrowed.end()) return nullptr;
    auto [l, fresh] = g_loaded.try_emplace(hsh);
    l->second.used = ++g_uses;
    if (fresh) {
        l->second.img = other != g_borrowed.end() ? load(other->second) : load(it->second, g_generated.contains(hsh));
        if (l->second.img != nullptr)
            for (const auto& m : l->second.img->mips) l->second.bytes += m.size() * sizeof m[0];
        g_loaded_bytes += l->second.bytes;
    }
    const std::shared_ptr<const Image> img = l->second.img;
    if (fresh) trim();
    if (img != nullptr && g_replaced_seen.insert(hsh).second) {
        ++g_replaced;
        std::printf("[mods] texture %016llx (%s %ux%u) replaced: %s (%ux%u)\n", static_cast<unsigned long long>(hsh), kind != nullptr ? kind : "2d", w, h, (other != g_borrowed.end() ? other->second.from : it->second.string()).c_str(),
                    img->w, img->h);
    }
    return img;
}

// orig: (none) — box filter at upload time. A destination pixel spans k
// subunits, a source pixel spans s. Integral scale keeps every cell of a
// sprite sheet inside its own boundaries, including 3x and 5x artwork.
std::shared_ptr<const Image> prefilter_2d(std::shared_ptr<const Image> src, uint32_t w, uint32_t h, uint32_t s) {
    if (!src || !src->generated || !w || !h || !s || src->w % w || src->h % h) return src;
    const auto k = src->w / w;
    if (k <= s || k > 8 || src->h / h != k || src->w > 1024 || src->h > 1024) return src;
    auto out = std::make_shared<Image>();
    out->generated = true;
    out->w = w * s;
    out->h = h * s;
    auto& pixels = out->mips.emplace_back(size_t(out->w) * out->h);
    for (unsigned y = 0; y < out->h; ++y) {
        const unsigned top = y * k, bottom = top + k;
        for (unsigned x = 0; x < out->w; ++x) {
            const unsigned left = x * k, right = left + k;
            unsigned alpha = 0, rgb[3]{};
            for (unsigned j = top / s; j * s < bottom; ++j) {
                const auto dy = std::min(bottom, (j+1)*s) - std::max(top, j*s);
                for (unsigned i = left / s; i * s < right; ++i) {
                    const auto dx = std::min(right, (i+1)*s) - std::max(left, i*s);
                    const auto pixel = src->mips[0][j * src->w + i];
                    const auto weight = (pixel >> 24) * dx * dy;
                    alpha += weight;
                    for (int c = 0; c < 3; ++c) rgb[c] += ((pixel >> (c*8)) & 255) * weight;
                }
            }
            const auto a = (alpha + k*k/2) / (k*k);
            if (a < 0x80) out->opaque = false;
            auto& dst = pixels[y * out->w + x];
            dst = a << 24;
            if (alpha)
                for (int c = 0; c < 3; ++c) dst |= ((rgb[c] + alpha/2) / alpha) << (c*8);
        }
    }
    return out;
}

// orig: (none) — enhancement (texture_mods.h)
void dump_set(bool on_) {
    on();  // (the index first: g_on decided)
    g_dump = on_;
    if (on_) std::printf("[mods] dumping the textures into %s\n", dump_dir().string().c_str());
}

// orig: (none) — enhancement (texture_mods.h)
bool dump_on() {
    on();
    return g_dump.load(std::memory_order_relaxed);
}

// orig: (none) — enhancement (texture_mods.h)
std::filesystem::path dump_dir() {
    const char* e = std::getenv("RAC1_TEX_DUMP");
    if (e != nullptr && *e != 0 && std::strcmp(e, "0") != 0 && std::strcmp(e, "1") != 0) return e;
    return mods_dir() / "_dump" / "textures";
}

// orig: (none) — enhancement (texture_mods.h)
size_t replaced_count() { return g_replaced.load(); }

}  // namespace rac1::texture_mods
