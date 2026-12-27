// See mods_borrow.h.
#include "mods_borrow.h"

#include <rac/borrow/borrow.h>

#include <json.hpp>  // (nlohmann::json, bundled with TinyGLTF)

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace rac1 {

namespace {
// orig: (none) — enhancement: a texture's name as a mod gives it, 16 hexadecimal digits of either case
bool read_hash(const std::string& s, uint64_t& out) {
    if (s.size() != 16) return false;
    out = 0;
    for (const char c : s) {
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        out = out << 4 | static_cast<uint64_t>(d);
    }
    return true;
}

struct Asked {
    std::vector<rac::borrow::Want> wants;
    std::vector<std::pair<uint64_t, size_t>> textures;  // (this game's texture, which want)
};
// orig: (none) — enhancement: a mod.json's "borrows" and "textures"; false, with why, when they are written wrong
bool read_asked(const std::string& text, Asked& out, std::string& error) {
    out = Asked{};
    if (!rac::borrow::read_wants(text, out.wants, error)) return false;
    if (out.wants.empty()) return true;  // (then "textures" is not ours)
    const nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    const auto t = j.find("textures");
    if (t == j.end()) return true;
    if (!t->is_object()) {
        error = "\"textures\" is not an object";
        return false;
    }
    for (const auto& [key, name] : t->items()) {
        uint64_t hash = 0;
        if (!read_hash(key, hash)) {
            error = "textures: \"" + key + "\" is not 16 hexadecimal digits";
            return false;
        }
        const auto w = std::find_if(out.wants.begin(), out.wants.end(), [&](const rac::borrow::Want& x) { return name.is_string() && x.name == name.get<std::string>(); });
        if (w == out.wants.end()) {
            error = "textures: " + key + " names nothing of \"borrows\"";
            return false;
        }
        for (const rac::borrow::Id& id : w->from)
            if (rac::borrow::to_string(id).find(":texture:") == std::string::npos) {  // (a sound, from an engine that has them)
                error = "textures: " + key + " is to be " + rac::borrow::to_string(id) + ", not a texture";
                return false;
            }
        out.textures.emplace_back(hash, static_cast<size_t>(w - out.wants.begin()));
    }
    return true;
}

// orig: (none) — enhancement: a borrowed texture's largest mip in this game's colours (RGBA, the GS's alpha)
std::shared_ptr<const std::vector<uint32_t>> pixels_of(const rac::formats::Texture& t) {
    auto px = std::make_shared<std::vector<uint32_t>>(t.mips[0].size());
    std::transform(t.mips[0].begin(), t.mips[0].end(), px->begin(), [&](uint8_t i) { return rac::formats::palette_colour(t, i); });
    return px;
}
}  // namespace

// orig: (none) — enhancement (mods_borrow.h)
bool mods_borrow_manifest(const std::string& text, ModInfo& m) {
    Asked asked;
    std::string error;
    if (!read_asked(text, asked, error)) {
        m.error = "mod.json: " + error;
        return false;
    }
    m.borrows = !asked.wants.empty();
    return true;
}

// orig: (none) — enhancement (mods_borrow.h)
void mods_borrow(std::vector<ModInfo>& mods, const std::filesystem::path& cache) {
    struct One {
        ModInfo* mod;
        Asked asked;
        size_t first;  // (its wants' place among all of them)
    };
    std::vector<One> all;
    std::vector<rac::borrow::Want> wants;
    for (ModInfo& m : mods) {
        if (!m.active || !m.borrows) continue;
        std::ifstream f(m.dir / "mod.json", std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        One one{&m, {}, wants.size()};
        std::string error;
        if (!read_asked(ss.str(), one.asked, error)) continue;  // (read well a moment ago: mods_borrow_manifest)
        wants.insert(wants.end(), one.asked.wants.begin(), one.asked.wants.end());
        all.push_back(std::move(one));
    }
    if (wants.empty()) return;
    const auto start = std::chrono::steady_clock::now();
    rac::borrow::Store store(cache);
    const std::vector<rac::borrow::Answer> got = store.get(wants);  // (all together: a level of a disc is read once)
    size_t there = 0;
    for (One& one : all) {
        ModInfo& m = *one.mod;
        for (size_t i = 0; i < one.asked.wants.size(); ++i) {
            const rac::borrow::Answer& a = got[one.first + i];
            if (a) {
                ++there;
                continue;
            }
            const bool needed = one.asked.wants[i].required;
            std::fprintf(stderr, "[mods] %s: \"%s\" not borrowed%s: %s\n", m.folder.c_str(), a.name.c_str(), needed ? ", and needed" : "", a.said.c_str());
            if (needed && m.borrow_wait.empty()) m.borrow_wait = a.said;
        }
        if (!m.borrow_wait.empty()) {
            m.active = false;
            continue;
        }
        std::vector<std::shared_ptr<const std::vector<uint32_t>>> made(one.asked.wants.size());  // (one may replace several)
        for (const auto& [hash, i] : one.asked.textures) {
            const rac::borrow::Answer& a = got[one.first + i];
            if (!a) continue;
            if (made[i] == nullptr) made[i] = pixels_of(a.texture);
            m.borrowed.push_back({hash, a.texture.width, a.texture.height, made[i], rac::borrow::to_string(a.id)});
        }
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    std::printf("[mods] %zu of %zu borrowed from other games, %zu levels of their discs read, %lld ms\n", there, wants.size(), store.levels_read(), static_cast<long long>(ms));
}

}  // namespace rac1
