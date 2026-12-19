// Skins (skins.h; rac-engine docs/skins.md S2).
#include <game/render/skins.h>

#include <game/net/players.h>
#include <game/render/texture_mods.h>
#include <runtime/kernel/mods.h>
#include <platform/platform.h>

#include <rac/skin/skin.h>

#include <stb_image.h>  // (its implementation: static_skinned_render.cpp, with TinyGLTF's)

#include <algorithm>
#include <array>
#include <atomic>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

namespace rac1::skins {
namespace {

std::once_flag g_once;
std::unique_ptr<rac::skin::Catalog> g_catalog;
std::mutex g_lock;
std::map<std::pair<int, uint64_t>, std::shared_ptr<const Texture>> g_made;  // (slot, texture hash)
std::vector<std::string> g_worn_sp, g_worn_mp;  // per player 1..4: an id or "original"
std::vector<std::string> g_chosen;              // per player 1..4: RAC1_SKIN_P<n>, empty when not chosen
std::vector<rac::skin::Offer> g_offers_mp;      // what multiplayer hands out
// a network game (session_frame): written by the game's thread, read by the renderer's
std::atomic<bool> g_session{false};
std::array<std::atomic<int>, 4> g_session_worn;  // per hero 1..4: the skin's slot, -1 the original's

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

// orig: (none) — enhancement: the skins read once: the mods on (their load order: the first wins), the players' choices
void start() {
    const char* off = std::getenv("RAC1_SKINS");
    if (off != nullptr && off[0] == '0') return;
    std::vector<std::filesystem::path> roots;
    for (const ModInfo* m : mods_active()) roots.push_back(m->dir);
    if (roots.empty()) return;
    auto cat = std::make_unique<rac::skin::Catalog>("rac1", load_png);
    std::vector<std::string> log;
    cat->scan(roots, log);
    for (const std::string& l : log) std::printf("%s\n", l.c_str());
    if (cat->skins().empty()) return;
    std::vector<std::string> chosen(4);
    for (int p = 1; p <= 4; ++p) {
        const std::string name = "RAC1_SKIN_P" + std::to_string(p);
        if (const char* v = std::getenv(name.c_str())) chosen[static_cast<size_t>(p - 1)] = v;
    }
    std::vector<rac::skin::Offer> offers = cat->offers("hero");
    g_worn_sp = rac::skin::assign(chosen, offers, false, 0);
    // multiplayer: the game's own look is player 1's unless a skin is made for player 1
    if (std::none_of(offers.begin(), offers.end(), [](const rac::skin::Offer& o) { return o.slot_default == 1; }))
        offers.insert(offers.begin(), rac::skin::Offer{std::string(rac::skin::kOriginal), 1});
    g_worn_mp = rac::skin::assign(chosen, offers, true, 0);
    g_chosen = std::move(chosen);
    g_offers_mp = std::move(offers);
    for (int p = 1; p <= 4; ++p)
        std::printf("[skins] player %d: %s alone, %s in multiplayer\n", p, g_worn_sp[static_cast<size_t>(p - 1)].c_str(), g_worn_mp[static_cast<size_t>(p - 1)].c_str());
    g_catalog = std::move(cat);
}

int slot_of(const std::string& id) {
    const auto& s = g_catalog->skins();
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i].id == id) return static_cast<int>(i);
    return -1;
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
int worn_slot(int player) {
    if (!on() || player < 1 || player > 4) return -1;
    if (g_session.load(std::memory_order_acquire)) return g_session_worn[static_cast<size_t>(player - 1)].load(std::memory_order_relaxed);
    const std::vector<std::string>& worn = mp::players_on() ? g_worn_mp : g_worn_sp;
    return slot_of(worn[static_cast<size_t>(player - 1)]);
}

// orig: (none) — enhancement (skins.h)
std::shared_ptr<const Texture> texture(int slot, uint32_t w, uint32_t h, const uint32_t* px) {
    if (!on() || slot < 0 || slot >= count() || w == 0 || h == 0 || px == nullptr) return nullptr;
    const rac::skin::Skin& skin = g_catalog->skins()[static_cast<size_t>(slot)];
    const uint64_t hsh = texture_mods::hash(w, h, px);
    {
        std::scoped_lock lock(g_lock);
        if (const auto it = g_made.find({slot, hsh}); it != g_made.end()) return it->second;
    }
    // the original as rac::skin takes it (alpha 0..255, as the texture dump writes it), the result back to the GS's alpha
    rac::skin::Image orig{w, h, std::vector<uint32_t>(static_cast<size_t>(w) * h)};
    for (size_t i = 0; i < orig.rgba.size(); ++i) orig.rgba[i] = (px[i] & 0xffffffu) | std::min(255u, (px[i] >> 24) * 255u / 128u) << 24;
    std::shared_ptr<Texture> out;
    if (const auto img = g_catalog->texture(skin, hsh, &orig)) {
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

// orig: (none) — enhancement (skins.h)
int hero_of(uint32_t moby) { return mp::players_hero_number(moby); }

// orig: (none) — enhancement (skins.h)
std::string own_look() {
    if (!on() || g_chosen[0].empty()) return {};
    if (g_chosen[0] == rac::skin::kOriginal) return ":" + g_chosen[0];
    const rac::skin::Skin* s = g_catalog->find(g_chosen[0]);
    if (s == nullptr) return {};
    char stamp[20];
    std::snprintf(stamp, sizeof stamp, "%016llx:", static_cast<unsigned long long>(s->stamp));
    return stamp + s->id;
}

// orig: (none) — enhancement (skins.h)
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
        // a player's choice counts when this machine has the same skin, by its files' stamp; else that player gets a default
        std::vector<std::string> chosen(4);
        for (size_t i = 0; i < 4; ++i) {
            const std::string& look = view->looks[i];
            const size_t at = look.find(':');
            if (look.empty() || at == std::string::npos) continue;
            const std::string id = look.substr(at + 1);
            const rac::skin::Skin* s = g_catalog->find(id);
            if (id == rac::skin::kOriginal || (s != nullptr && std::strtoull(look.substr(0, at).c_str(), nullptr, 16) == s->stamp)) chosen[i] = id;
            else std::printf("[skins] session slot %zu's skin %s here: that player wears a default\n", i, s == nullptr ? "is not" : "is another version");
        }
        s_worn = rac::skin::assign(chosen, g_offers_mp, true, view->seed);
    }
    for (size_t h = 0; h < 4; ++h) {
        const int slot = view->hero_slot[h];
        g_session_worn[h].store(slot < 0 || slot >= 4 ? -1 : slot_of(s_worn[static_cast<size_t>(slot)]), std::memory_order_relaxed);
        if (slot >= 0 && slot < 4) std::printf("[skins] network: hero %zu is session slot %d, wears %s\n", h + 1, slot, s_worn[static_cast<size_t>(slot)].c_str());
    }
    std::fflush(stdout);
    s_last = *view;
    s_on = true;
    g_session.store(true, std::memory_order_release);
}

}  // namespace rac1::skins
