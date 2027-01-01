// Skins (skins.h; rac-engine docs/skins.md S2).
#include <game/render/skins.h>

#include <game/enhance/advanced.h>
#include <game/net/players.h>
#include <game/render/texture_mods.h>
#include <runtime/kernel/mods.h>
#include <platform/platform.h>

#include <rac/skin/skin.h>

#include <stb_image.h>  // (its implementation: static_skinned_render.cpp, with TinyGLTF's)

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <unordered_set>
#include <utility>

#if defined(__WIIU__)
#include <platform/pinned_thread.h>

#include <chrono>
#include <cmath>
#endif

namespace rac1::skins {
namespace {

std::once_flag g_once;
std::unique_ptr<rac::skin::Catalog> g_catalog;
std::mutex g_lock;
std::map<std::pair<int, uint64_t>, std::shared_ptr<const Texture>> g_made;  // (slot, texture hash)
std::unordered_set<uint64_t> g_wanted;          // the textures some skin changes, by hash (written once, by start)
// the choices (start, then the game's thread), and what they come to, read by the renderer's thread
struct Choices {
    std::array<std::string, 4> saved, env;
    std::array<std::atomic<int>, 4> worn;
    std::vector<int> slots;
};
Choices g_ratchet, g_clank;
Choices& choices(Character c) { return c == Character::Clank ? g_clank : g_ratchet; }
std::array<std::atomic<int>, 4> g_worn_mp;  // Ratchet's automatic selection in multiplayer
std::atomic<uint32_t> g_look_changes{0}, g_clank_changes{0};
std::vector<rac::skin::Offer> g_offers_sp, g_offers_mp;  // (what multiplayer hands out: the original among them)
// a network game (session_frame): written by the game's thread, read by the renderer's
std::atomic<bool> g_session{false};
std::array<std::atomic<int>, 4> g_session_worn, g_session_clank;  // per hero 1..4: the skin's slot, -1 the original's

// The textures the later build of the game (the PAL disc 2.00) has with a few other pixels, each beside the first build's: a skin
// that names one changes the other too. {NTSC-U and PAL 1.00, PAL 2.00}
constexpr std::pair<uint64_t, uint64_t> SAME_TEXTURE[] = {
    {0x14e3ea5766389479ull, 0x16b2c5cfe0914d13ull},  // Ratchet's body
    {0xe968945d2d9fbd6cull, 0x18f0468205781547ull},  // his trousers and gloves
};
// orig: (none) — enhancement: the same texture's hash on the other build's discs, 0 when it is the same there
uint64_t other_build(uint64_t hsh) {
    for (const auto& [first, later] : SAME_TEXTURE) {
        if (hsh == first) return later;
        if (hsh == later) return first;
    }
    return 0;
}

// orig: (none) — enhancement: a PNG as 8-bit RGBA, alpha 0..255 (rac::skin's)
bool load_png(const std::filesystem::path& path, rac::skin::Image& out, std::string& error) {
    std::FILE* f = platform::open_file(path, "rb");
    if (f == nullptr) return error = path.string() + ": cannot be opened", false;
    int w = 0, h = 0, n = 0;
    stbi_uc* data = stbi_load_from_file(f, &w, &h, &n, 4);
    std::fclose(f);
    if (data == nullptr || w <= 0 || h <= 0 || w > 8192 || h > 8192) {
        error = path.string() + ": not a PNG the game reads";
        if (data != nullptr) stbi_image_free(data);
        return false;
    }
    out.w = static_cast<uint32_t>(w);
    out.h = static_cast<uint32_t>(h);
    out.rgba.resize(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < out.rgba.size(); ++i) {
        const stbi_uc* p = data + i * 4;
        out.rgba[i] = static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
    }
    stbi_image_free(data);
    return true;
}

int slot_of(const std::string& id, Character c = Character::Ratchet) {
    const auto& s = g_catalog->skins();
    for (int i : choices(c).slots)
        if (s[static_cast<size_t>(i)].id == id) return i;
    return -1;
}

// orig: (none) — enhancement: the choices' file, beside the other settings
std::filesystem::path choices_path() {
    const std::filesystem::path d = platform::config_dir();
    return d.empty() ? std::filesystem::path("skins.txt") : d / "skins.txt";
}

// orig: (none) — enhancement: "player<n> <id>" a line; a player not there is automatic
void choices_read() {
    std::FILE* f = platform::open_file(choices_path(), "rb");
    if (f == nullptr) return;
    char line[256];
    while (std::fgets(line, sizeof line, f) != nullptr) {
        int p = 0;
        char id[200] = {};
        if (std::sscanf(line, "player%d %199[^\r\n]", &p, id) == 2 && p >= 1 && p <= 4) g_ratchet.saved[static_cast<size_t>(p - 1)] = id;
        if (std::sscanf(line, "clank%d %199[^\r\n]", &p, id) == 2 && p >= 1 && p <= 4) g_clank.saved[static_cast<size_t>(p - 1)] = id;
    }
    std::fclose(f);
}

void choices_write() {
    std::string text;
    for (size_t p = 0; p < 4; ++p)
        if (!g_ratchet.saved[p].empty()) text += "player" + std::to_string(p + 1) + " " + g_ratchet.saved[p] + "\n";
    // Older readers ignore these lines and still see all four player<n> entries.
    for (size_t p = 0; p < 4; ++p)
        if (!g_clank.saved[p].empty()) text += "clank" + std::to_string(p + 1) + " " + g_clank.saved[p] + "\n";
    const std::filesystem::path path = choices_path();
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    if (!platform::write_file_replace(path, text)) std::fprintf(stderr, "[skins] cannot write %s\n", path.string().c_str());
}

// orig: (none) — enhancement: `player`'s (0..3) choice as it counts: a skin that is not here any more is the original's
// look, not another player's skin
std::string effective(size_t p, Character c = Character::Ratchet) {
    const Choices& state = choices(c);
    const std::string& id = state.env[p].empty() ? state.saved[p] : state.env[p];
    return id.empty() || id == rac::skin::kOriginal || slot_of(id, c) >= 0 ? id : std::string(rac::skin::kOriginal);
}

// orig: (none) — enhancement: who wears what on this machine alone, from the choices (start, then the game's thread)
void hand_out() {
    std::vector<std::string> chosen;
    for (size_t p = 0; p < 4; ++p) chosen.push_back(effective(p));
    const std::vector<std::string> sp = rac::skin::assign(chosen, g_offers_sp, false, 0), mp = rac::skin::assign(chosen, g_offers_mp, true, 0);
    for (size_t p = 0; p < 4; ++p) {
        g_clank.worn[p].store(slot_of(effective(p, Character::Clank), Character::Clank), std::memory_order_relaxed);
        g_ratchet.worn[p].store(slot_of(sp[p]), std::memory_order_relaxed);
        g_worn_mp[p].store(slot_of(mp[p]), std::memory_order_relaxed);
        std::printf("[skins] player %zu: %s alone, %s in multiplayer\n", p + 1, sp[p].c_str(), mp[p].c_str());
    }
}

// orig: (none) — enhancement: the skins read once: the mods on (their load order: the first wins), then the game's own
// (RAC1_SKINS_DIR, else data/skins: not with the enhancements off), the players' choices
void start() {
    const char* off = std::getenv("RAC1_SKINS");
    if (off != nullptr && off[0] == '0') return;
    std::vector<std::filesystem::path> roots;
    for (const ModInfo* m : mods_active()) roots.push_back(m->dir);
    if (!g_advanced_disabled) {
        const char* dir = std::getenv("RAC1_SKINS_DIR");  // (the folder that holds skins/)
        roots.emplace_back(dir != nullptr ? dir : "data");
    }
    if (roots.empty()) return;
    auto cat = std::make_unique<rac::skin::Catalog>("rac1", load_png);
    std::vector<std::string> log;
    cat->scan(roots, log);
    for (const std::string& l : log) std::printf("%s\n", l.c_str());
    for (size_t i = 0; i < cat->skins().size(); ++i) {
        const auto& skin = cat->skins()[i];
        if (skin.character != "hero" && skin.character != "clank") {
            std::printf("[skins] %s: unsupported character '%s' (expected hero or clank): skipped\n",
                        skin.id.c_str(), skin.character.c_str());
            continue;
        }
        (skin.character == "hero" ? g_ratchet : g_clank).slots.push_back(static_cast<int>(i));
        for (const auto& t : skin.textures) {
            g_wanted.insert(t.texture);
            if (const uint64_t other = other_build(t.texture)) g_wanted.insert(other);
        }
    }
    if (g_ratchet.slots.empty() && g_clank.slots.empty()) return;
    choices_read();
    for (size_t p = 0; p < 4; ++p) {
        if (const char* v = std::getenv(("RAC1_SKIN_P" + std::to_string(p + 1)).c_str())) g_ratchet.env[p] = v;
        if (const char* v = std::getenv(("RAC1_CLANK_SKIN_P" + std::to_string(p + 1)).c_str())) g_clank.env[p] = v;
    }
    g_offers_sp = g_offers_mp = cat->offers("hero");
    // multiplayer: the game's own look is player 1's unless a skin is made for player 1
    if (std::none_of(g_offers_mp.begin(), g_offers_mp.end(), [](const rac::skin::Offer& o) { return o.slot_default == 1; }))
        g_offers_mp.insert(g_offers_mp.begin(), rac::skin::Offer{std::string(rac::skin::kOriginal), 1});
    g_catalog = std::move(cat);
    hand_out();
}

#if defined(__WIIU__)
constexpr uint32_t kLargest = 512;
std::array<std::atomic<uint32_t>, 2> g_asked{};  // (a bit a slot, in two halves: this processor has no atomic of 64 bits)

// orig: (none) — enhancement: a picture larger than kLargest made that small, each texel the mean of what it covers (1254 x 1254, for a robot 100 lines tall, is
// 12 MB of the GPU's memory with its mips)
std::shared_ptr<const rac::skin::Image> smaller(std::shared_ptr<const rac::skin::Image> img) {
    if (img == nullptr || (img->w <= kLargest && img->h <= kLargest) || img->rgba.size() != static_cast<size_t>(img->w) * img->h) return img;
    const uint32_t most = std::max(img->w, img->h);
    auto out = std::make_shared<rac::skin::Image>();
    out->w = std::max(1u, img->w * kLargest / most);
    out->h = std::max(1u, img->h * kLargest / most);
    out->rgba.resize(static_cast<size_t>(out->w) * out->h);
    struct Span {  // (the texels one covers: the first and the last in part)
        uint32_t first, last;
        float head, tail;
    };
    const auto spans = [](uint32_t from, uint32_t to) {
        std::vector<Span> s(to);
        for (uint32_t i = 0; i < to; ++i) {
            const double a = static_cast<double>(i) * from / to, b = static_cast<double>(i + 1) * from / to;
            const auto first = static_cast<uint32_t>(a), last = std::min(from, static_cast<uint32_t>(std::ceil(b))) - 1;
            s[i] = {first, last, static_cast<float>(first == last ? b - a : first + 1 - a), static_cast<float>(b - last)};
        }
        return s;
    };
    const std::vector<Span> across = spans(img->w, out->w), down = spans(img->h, out->h);
    const float whole = static_cast<float>(out->w) * static_cast<float>(out->h) / (static_cast<float>(img->w) * static_cast<float>(img->h));
    std::vector<float> sum(static_cast<size_t>(out->w) * 4);
    for (uint32_t y = 0; y < out->h; ++y) {
        std::fill(sum.begin(), sum.end(), 0.0f);
        for (uint32_t r = down[y].first; r <= down[y].last; ++r) {
            const float part = r == down[y].first ? down[y].head : r == down[y].last ? down[y].tail : 1.0f;
            const uint32_t* const row = img->rgba.data() + static_cast<size_t>(r) * img->w;
            for (uint32_t x = 0; x < out->w; ++x) {
                const Span& s = across[x];
                float c0 = 0, c1 = 0, c2 = 0, c3 = 0;
                for (uint32_t k = s.first; k <= s.last; ++k) {
                    const float f = k == s.first ? s.head : k == s.last ? s.tail : 1.0f;
                    const uint32_t c = row[k];
                    c0 += f * static_cast<float>(c & 255), c1 += f * static_cast<float>((c >> 8) & 255), c2 += f * static_cast<float>((c >> 16) & 255), c3 += f * static_cast<float>(c >> 24);
                }
                float* const to = sum.data() + static_cast<size_t>(x) * 4;
                to[0] += part * c0, to[1] += part * c1, to[2] += part * c2, to[3] += part * c3;
            }
        }
        const auto byte = [whole](float v) { return std::min(255u, static_cast<uint32_t>(v * whole + 0.5f)); };
        for (uint32_t x = 0; x < out->w; ++x) {
            const float* const of = sum.data() + static_cast<size_t>(x) * 4;
            out->rgba[static_cast<size_t>(y) * out->w + x] = byte(of[0]) | byte(of[1]) << 8 | byte(of[2]) << 16 | byte(of[3]) << 24;
        }
    }
    return out;
}

// orig: (none) — enhancement: the picture already made of the file this skin also puts in place of the texture with hash `hsh` (a Clank skin's one file is his body's and
// his head's), which the skin knows as `named`; null: none
std::shared_ptr<const Texture> same_file(const rac::skin::Skin& skin, int slot, uint64_t hsh, uint64_t named) {
    const auto whole = [](const rac::skin::TextureRecipe& t) { return !t.png.empty() && t.recolour.empty() && t.overlay.empty() && t.layers.empty(); };
    const auto r = std::find_if(skin.textures.begin(), skin.textures.end(), [named](const auto& t) { return t.texture == named; });
    if (r == skin.textures.end() || !whole(*r)) return nullptr;
    std::scoped_lock lock(g_lock);
    for (const auto& t : skin.textures)
        if (t.texture != named && whole(t) && t.png == r->png)
            for (const uint64_t other : {t.texture, other_build(t.texture)})  // (as this disc has it)
                if (const auto it = g_made.find({slot, other}); it != g_made.end() && it->second != nullptr) return g_made[{slot, hsh}] = it->second;
    return nullptr;
}

#endif
// orig: (none) — enhancement: the skin in slot `slot` in place of the texture with hash `hsh`, null when it leaves it alone
std::shared_ptr<const Texture> made(int slot, uint64_t hsh, uint32_t w, uint32_t h, const uint32_t* px) {
    const rac::skin::Skin& skin = g_catalog->skins()[static_cast<size_t>(slot)];
    {
        std::scoped_lock lock(g_lock);
        if (const auto it = g_made.find({slot, hsh}); it != g_made.end()) return it->second;
    }
    auto has = [&skin](uint64_t texture) { return std::any_of(skin.textures.begin(), skin.textures.end(), [texture](const auto& t) { return t.texture == texture; }); };
    const uint64_t named = has(hsh) ? hsh : other_build(hsh);  // (as the skin names it)
    if (named == 0 || !has(named)) return nullptr;
#if defined(__WIIU__)
    if (auto twin = same_file(skin, slot, hsh, named)) return twin;
#endif
    // the original as rac::skin takes it (alpha 0..255, as the texture dump writes it), the result back to the GS's alpha
    rac::skin::Image orig{w, h, std::vector<uint32_t>(static_cast<size_t>(w) * h)};
    for (size_t i = 0; i < orig.rgba.size(); ++i) orig.rgba[i] = (px[i] & 0xffffffu) | std::min(255u, (px[i] >> 24) * 255u / 128u) << 24;
    std::shared_ptr<Texture> out;
#if defined(__WIIU__)
    const auto whole = smaller(g_catalog->texture(skin, named, &orig));
    g_catalog->forget_textures();  // (its own copy: g_made has what is asked again)
    if (const auto& img = whole) {
#else
    if (const auto img = g_catalog->texture(skin, named, &orig)) {
#endif
        out = std::make_shared<Texture>();
        out->w = img->w;
        out->h = img->h;
        std::vector<uint32_t> m0(img->rgba.size());
        for (size_t i = 0; i < m0.size(); ++i) m0[i] = (img->rgba[i] & 0xffffffu) | ((img->rgba[i] >> 24) * 128u + 127u) / 255u << 24;
        out->mips.push_back(std::move(m0));
        // the mips: each a 2 x 2 box of the one above (texture_mods' way)
        uint32_t cw = out->w, ch = out->h;
        while (cw > 1 || ch > 1) {
            const uint32_t nw = std::max(1u, cw / 2), nh = std::max(1u, ch / 2);
            const std::vector<uint32_t>& up = out->mips.back();
            std::vector<uint32_t> dn(static_cast<size_t>(nw) * nh);
            for (uint32_t y = 0; y < nh; ++y)
                for (uint32_t x = 0; x < nw; ++x) {
                    uint32_t sum[4] = {0, 0, 0, 0};
                    const uint32_t x0 = std::min(cw - 1, x * 2), x1 = std::min(cw - 1, x * 2 + 1), y0 = std::min(ch - 1, y * 2), y1 = std::min(ch - 1, y * 2 + 1);
                    for (const uint32_t c : {up[y0 * cw + x0], up[y0 * cw + x1], up[y1 * cw + x0], up[y1 * cw + x1]})
                        for (int k = 0; k < 4; ++k) sum[k] += (c >> (8 * k)) & 0xff;
                    dn[static_cast<size_t>(y) * nw + x] = (sum[0] + 2) / 4 | ((sum[1] + 2) / 4) << 8 | ((sum[2] + 2) / 4) << 16 | ((sum[3] + 2) / 4) << 24;
                }
            out->mips.push_back(std::move(dn));
            cw = nw;
            ch = nh;
        }
        std::printf("[skins] %s: texture %016llx (%ux%u) as %ux%u\n", skin.id.c_str(), static_cast<unsigned long long>(hsh), w, h, out->w, out->h);
    }
    for (const std::string& l : g_catalog->take_log()) std::printf("%s\n", l.c_str());
    std::scoped_lock lock(g_lock);
    auto& slot_ref = g_made[{slot, hsh}];
    if (!slot_ref) slot_ref = out;
    return slot_ref;
}
}  // namespace

// orig: (none) — enhancement (skins.h)
bool on() {
    std::call_once(g_once, start);
    return g_catalog != nullptr;
}

// orig: (none) — enhancement (skins.h)
int count() { return on() ? static_cast<int>(g_catalog->skins().size()) : 0; }

// orig: (none) — enhancement (skins.h)
const std::vector<int>& slots(Character c) {
    on();
    return choices(c).slots;
}

int worn_slot(int player, Character character) {
    if (!on() || player < 1 || player > 4) return -1;
    const size_t p = static_cast<size_t>(player - 1);
    if (g_session.load(std::memory_order_acquire))
        return (character == Character::Clank ? g_session_clank : g_session_worn)[p].load(std::memory_order_relaxed);
    if (character == Character::Clank) return g_clank.worn[p].load(std::memory_order_relaxed);
    return (mp::players_on() ? g_worn_mp : g_ratchet.worn)[static_cast<size_t>(player - 1)].load(std::memory_order_relaxed);
}

// orig: (none) — enhancement (skins.h)
std::vector<std::shared_ptr<const Texture>> textures(uint32_t w, uint32_t h, const uint32_t* px) {
    std::vector<std::shared_ptr<const Texture>> out;
    if (!on() || w == 0 || h == 0 || px == nullptr) return out;
    const uint64_t hsh = texture_mods::hash(w, h, px);
    if (!g_wanted.contains(hsh)) return out;
    out.resize(g_catalog->skins().size());
    for (const Choices* state : {&g_ratchet, &g_clank})
        for (int slot : state->slots) out[static_cast<size_t>(slot)] = made(slot, hsh, w, h, px);
    return out;
}

#if defined(__WIIU__)
// orig: (none) — enhancement (skins.h)
void read_aside() {
    static PinnedThread s_thread;
    s_thread.start(0, 28, "rac1 skins read", [] {
        const auto t0 = std::chrono::steady_clock::now();
        const bool any = on();
        std::printf("[skins] the skins' files read beside the start: %d skins, %.0f ms\n", any ? count() : 0,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    });
}

// orig: (none) — enhancement (skins.h)
bool changes(uint64_t hsh) { return on() && g_wanted.contains(hsh); }

// orig: (none) — enhancement (skins.h)
std::shared_ptr<const Texture> picture(int slot, uint64_t hsh, uint32_t w, uint32_t h, const uint32_t* px) {
    return slot >= 0 && slot < count() ? made(slot, hsh, w, h, px) : nullptr;
}

// orig: (none) — enhancement (skins.h)
uint64_t asked() {
    uint64_t r = g_asked[0].load(std::memory_order_relaxed) | static_cast<uint64_t>(g_asked[1].load(std::memory_order_relaxed)) << 32;
    for (int p = 1; p <= (g_session.load(std::memory_order_acquire) ? 4 : 1); ++p)
        for (const Character c : {Character::Ratchet, Character::Clank})
            if (const int s = worn_slot(p, c); s >= 0 && s < 64) r |= 1ull << s;
    return r;
}

// orig: (none) — enhancement (skins.h)
void ask(uint64_t slots) {
    for (int k = 0; k < 2; ++k)
        if (const auto bits = static_cast<uint32_t>(slots >> (32 * k)); (bits & ~g_asked[k].load(std::memory_order_relaxed)) != 0) g_asked[k].fetch_or(bits, std::memory_order_relaxed);
}

// orig: (none) — enhancement (skins.h)
void keep(uint64_t slots) {
    for (auto& half : g_asked) half.store(0, std::memory_order_relaxed);  // (what the level drawn now wears is asked again by its next frame)
    std::scoped_lock lock(g_lock);
    std::erase_if(g_made, [slots](const auto& e) { return e.first.first >= 64 || (slots >> e.first.first & 1) == 0; });
}

#endif
// orig: (none) — enhancement (skins.h)
bool clank_class(int class_id) {
    switch (class_id) {
    case 10: case 87: case 419: case 601: case 607: case 608: case 609: case 834: case 1365: return true;
    default: return false;
    }
}

std::optional<uint32_t> eye_colour(int slot) {
    if (slot < 0 || slot >= count()) return std::nullopt;
    return g_catalog->skins()[static_cast<size_t>(slot)].eyes;
}

int hero_of(uint32_t moby, int class_id) {
    if (class_id == 87 || class_id == 419) return mp::players_active_hero(moby);
    if (class_id == 10 || class_id == 834 || class_id == 1365) return mp::players_pad_player();
    if (clank_class(class_id)) {
        // The carried model and pack follow the player's block through a context exchange.
        const int n = mp::players_hero_number(moby), current = mp::players_in_place();
        return n == 1 ? current : n == current ? 1 : n;
    }
    if (const int n = mp::players_hero_number(moby); n != 0 || class_id != 0) return n;
    return mp::players_pad_player();  // (class 0 is Ratchet's: the actor of a level's cutscene)
}

// orig: (none) — enhancement (skins.h)
int menu_hero() { return mp::players_local_count() >= 2 ? mp::players_menu_player() : mp::players_pad_player(); }

// orig: (none) — enhancement (skins.h)
Info info(int slot) {
    if (!on() || slot < 0 || slot >= count()) return {};
    const rac::skin::Skin& s = g_catalog->skins()[static_cast<size_t>(slot)];
    return {s.id, s.name, s.author};
}

// orig: (none) — enhancement (skins.h)
std::string choice(int player, Character character) {
    if (!on() || player < 1 || player > 4) return {};
    auto& state = choices(character);
    const size_t p = static_cast<size_t>(player - 1);
    return state.env[p].empty() ? state.saved[p] : state.env[p];
}

// orig: (none) — enhancement (skins.h)
void choose(int player, Character character, const std::string& id) {
    if (!on() || player < 1 || player > 4) return;
    auto& state = choices(character);
    const size_t p = static_cast<size_t>(player - 1);
    state.env[p].clear();  // (a choice made in the menu goes over the one this run was started with)
    if (state.saved[p] != id) {
        state.saved[p] = id;
        choices_write();
    }
    hand_out();
    if (character == Character::Clank) g_clank_changes.fetch_add(1, std::memory_order_relaxed);
    else if (p == 0) g_look_changes.fetch_add(1, std::memory_order_relaxed);
}

// orig: (none) — enhancement (skins.h)
uint32_t clank_look_changes() { return g_clank_changes.load(std::memory_order_relaxed); }
uint32_t own_look_changes() { return g_look_changes.load(std::memory_order_relaxed); }

// orig: (none) — enhancement (skins.h)
static std::string stamped(const std::string& id) {
    const rac::skin::Skin* s = g_catalog->find(id);
    char stamp[20];
    std::snprintf(stamp, sizeof stamp, "%016llx:", static_cast<unsigned long long>(s->stamp));
    return stamp + s->id;
}

// orig: (none) — enhancement (skins.h)
std::string own_look() {
    if (!on()) return {};
    const std::string id = effective(0);
    if (id.empty()) return {};
    if (id == rac::skin::kOriginal) return ":" + id;
    return stamped(id);
}

std::string clank_look(int player) {
    if (!on() || player < 1 || player > 4) return {};
    const auto id = effective(static_cast<size_t>(player - 1), Character::Clank);
    return id.empty() || id == rac::skin::kOriginal ? std::string{} : stamped(id);
}

static int remote_clank(const std::string& look) {
    if (look.size() < 18 || look[16] != ':') return -1;
    const auto id = look.substr(17);
    const int slot = slot_of(id, Character::Clank);
    return slot >= 0 && stamped(id) == look ? slot : -1;
}

void session_frame(const SessionView* view) {
    static SessionView s_last;  // (the game's thread only)
    static bool s_on = false;
    if (view == nullptr || !on()) {
        s_on = false;
        g_session.store(false, std::memory_order_release);
        return;
    }
    if (s_on && *view == s_last) return;
    const bool looks_changed = !s_on || view->looks != s_last.looks || view->seed != s_last.seed;
    static std::vector<std::string> s_worn;  // per session slot
    if (looks_changed) {
        // a player's choice counts when this machine has the same skin, by its files' stamp; else that player is seen as the
        // original (no other skin in its place: the player did choose)
        std::vector<std::string> chosen(4);
        for (size_t i = 0; i < 4; ++i) {
            const std::string& look = view->looks[i];
            const size_t at = look.find(':');
            if (look.empty() || at == std::string::npos) continue;
            const std::string id = look.substr(at + 1);
            const rac::skin::Skin* s = g_catalog->find(id);
            if (id == rac::skin::kOriginal || (s && s->character == "hero" && stamped(id) == look)) chosen[i] = id;
            else {
                chosen[i] = rac::skin::kOriginal;
                std::printf("[skins] session slot %zu's skin %s here: that player is seen as the original\n", i, s == nullptr ? "is not" : "is another version");
            }
        }
        s_worn = rac::skin::assign(chosen, g_offers_mp, true, view->seed);
    }
    for (size_t h = 0; h < 4; ++h) {
        const int slot = view->hero_slot[h];
        const bool present = slot >= 0 && slot < 4;
        const int clank = present ? remote_clank(view->clank_looks[static_cast<size_t>(slot)]) : -1;
        g_session_clank[h].store(clank, std::memory_order_relaxed);
        g_session_worn[h].store(present ? slot_of(s_worn[static_cast<size_t>(slot)]) : -1, std::memory_order_relaxed);
        if (present) std::printf("[skins] network: hero %zu is session slot %d, wears %s, Clank %s\n", h + 1, slot,
                                 s_worn[static_cast<size_t>(slot)].c_str(), clank < 0 ? "original" : info(clank).id.c_str());
    }
    std::fflush(stdout);
    s_last = *view;
    s_on = true;
    g_session.store(true, std::memory_order_release);
}

}  // namespace rac1::skins
