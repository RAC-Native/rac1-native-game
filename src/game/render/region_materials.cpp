// See region_materials.h.
#include <game/render/region_materials.h>

#include <game/render/texture_mods.h>
#include <runtime/kernel/mods.h>
#include <platform/platform.h>

#include <stb_image.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace rac1::region_materials {

namespace {

// ---- minimal strict JSON parser (no external dependency) ----------------------------------------

struct JsonVal;
using JsonObj = std::map<std::string, JsonVal>;
using JsonArr = std::vector<JsonVal>;

struct JsonVal {
    std::variant<std::nullptr_t, bool, double, std::string, JsonArr, JsonObj> v = nullptr;
    bool is_obj() const { return std::holds_alternative<JsonObj>(v); }
    bool is_arr() const { return std::holds_alternative<JsonArr>(v); }
    bool is_str() const { return std::holds_alternative<std::string>(v); }
    bool is_num() const { return std::holds_alternative<double>(v); }
    const JsonObj& obj() const { return std::get<JsonObj>(v); }
    const JsonArr& arr() const { return std::get<JsonArr>(v); }
    const std::string& str() const { return std::get<std::string>(v); }
    double num() const { return std::get<double>(v); }
};

struct JsonParser {
    const char* s = nullptr;
    size_t n = 0;
    size_t pos = 0;
    std::string err;

    void ws() {
        while (pos < n && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) ++pos;
    }

    bool parse_string(std::string& out) {
        if (pos >= n || s[pos] != '"') {
            err = "expected '\"'";
            return false;
        }
        ++pos;
        out.clear();
        while (pos < n) {
            char c = s[pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos >= n) {
                    err = "unterminated escape";
                    return false;
                }
                char e = s[pos++];
                switch (e) {
                    case '"': case '\\': case '/': out.push_back(e); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: err = "unsupported escape"; return false;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "unterminated string";
        return false;
    }

    bool parse_value(JsonVal& out, int depth = 0) {
        if (depth > 32) {
            err = "nesting too deep";
            return false;
        }
        ws();
        if (pos >= n) {
            err = "unexpected end of file";
            return false;
        }
        const char c = s[pos];
        if (c == '{') {
            ++pos;
            JsonObj obj;
            ws();
            if (pos < n && s[pos] == '}') {
                ++pos;
                out.v = std::move(obj);
                return true;
            }
            for (;;) {
                ws();
                std::string k;
                if (!parse_string(k)) return false;
                ws();
                if (pos >= n || s[pos] != ':') {
                    err = "expected ':'";
                    return false;
                }
                ++pos;
                JsonVal val;
                if (!parse_value(val, depth + 1)) return false;
                obj[std::move(k)] = std::move(val);
                ws();
                if (pos < n && s[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (pos < n && s[pos] == '}') {
                    ++pos;
                    out.v = std::move(obj);
                    return true;
                }
                err = "expected ',' or '}'";
                return false;
            }
        }
        if (c == '[') {
            ++pos;
            JsonArr arr;
            ws();
            if (pos < n && s[pos] == ']') {
                ++pos;
                out.v = std::move(arr);
                return true;
            }
            for (;;) {
                JsonVal val;
                if (!parse_value(val, depth + 1)) return false;
                arr.push_back(std::move(val));
                ws();
                if (pos < n && s[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (pos < n && s[pos] == ']') {
                    ++pos;
                    out.v = std::move(arr);
                    return true;
                }
                err = "expected ',' or ']'";
                return false;
            }
        }
        if (c == '"') {
            std::string str;
            if (!parse_string(str)) return false;
            out.v = std::move(str);
            return true;
        }
        if (c == 't' && pos + 4 <= n && std::memcmp(s + pos, "true", 4) == 0) {
            pos += 4;
            out.v = true;
            return true;
        }
        if (c == 'f' && pos + 5 <= n && std::memcmp(s + pos, "false", 5) == 0) {
            pos += 5;
            out.v = false;
            return true;
        }
        if (c == 'n' && pos + 4 <= n && std::memcmp(s + pos, "null", 4) == 0) {
            pos += 4;
            out.v = nullptr;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            char* end = nullptr;
            const double val = std::strtod(s + pos, &end);
            if (end == s + pos || !std::isfinite(val)) {
                err = "bad number";
                return false;
            }
            pos = static_cast<size_t>(end - s);
            out.v = val;
            return true;
        }
        err = "unexpected character";
        return false;
    }
};

bool parse_hex16(const std::string& hex, uint64_t& out) {
    if (hex.size() != 16) return false;
    uint64_t v = 0;
    for (size_t i = 0; i < 16; ++i) {
        const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(hex[i])));
        if (c >= '0' && c <= '9') v = (v << 4) | static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v = (v << 4) | static_cast<uint64_t>(c - 'a' + 10);
        else return false;
    }
    out = v;
    return true;
}

float read_clamped(const JsonObj& obj, const char* key, float def, float lo, float hi) {
    const auto it = obj.find(key);
    if (it == obj.end() || !it->second.is_num()) return def;
    return std::clamp(static_cast<float>(it->second.num()), lo, hi);
}

struct PendingEntry {
    std::filesystem::path mask_path;
    uint8_t max_region_id = 0;
    std::vector<PackedEntry> entries;
    std::vector<uint8_t> has_entry;
};

std::mutex g_lock;
bool g_indexed = false;
std::atomic<int> g_has_any{-1};
std::unordered_map<uint64_t, PendingEntry> g_entries;
std::unordered_map<uint64_t, std::shared_ptr<const TextureRegions>> g_loaded;

void load_manifest(const std::filesystem::path& path) {
    std::FILE* f = platform::open_file(path, "rb");
    if (f == nullptr) return;
    std::fseek(f, 0, SEEK_END);
    const long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (len <= 0 || len > 16 * 1024 * 1024) {
        std::fclose(f);
        std::fprintf(stderr, "[materials] %s: empty or too large\n", path.string().c_str());
        return;
    }
    std::string text(static_cast<size_t>(len), '\0');
    const size_t got = std::fread(text.data(), 1, text.size(), f);
    std::fclose(f);
    text.resize(got);

    JsonParser jp{text.c_str(), text.size(), 0, {}};
    JsonVal root;
    if (!jp.parse_value(root) || !root.is_obj()) {
        std::fprintf(stderr, "[materials] %s: invalid JSON (%s at byte %zu)\n", path.string().c_str(), jp.err.c_str(), jp.pos);
        return;
    }
    const auto& robj = root.obj();
    const auto vit = robj.find("version");
    if (vit == robj.end() || !vit->second.is_num() || static_cast<int>(vit->second.num()) != 1) {
        std::fprintf(stderr, "[materials] %s: unsupported version (expected 1)\n", path.string().c_str());
        return;
    }
    const auto tit = robj.find("textures");
    if (tit == robj.end() || !tit->second.is_obj()) {
        std::fprintf(stderr, "[materials] %s: missing 'textures' object\n", path.string().c_str());
        return;
    }

    const std::filesystem::path base_dir = path.parent_path();
    for (const auto& [hex, tval] : tit->second.obj()) {
        uint64_t hsh = 0;
        if (!parse_hex16(hex, hsh) || !tval.is_obj()) {
            std::fprintf(stderr, "[materials] %s: skipping invalid texture key '%s'\n", path.string().c_str(), hex.c_str());
            continue;
        }
        if (g_entries.contains(hsh)) continue;  // higher-priority mod already won this hash

        const auto& tobj = tval.obj();
        const auto mit = tobj.find("mask");
        const auto rit = tobj.find("regions");
        if (mit == tobj.end() || !mit->second.is_str() || rit == tobj.end() || !rit->second.is_arr()) {
            std::fprintf(stderr, "[materials] %s: texture %s missing 'mask' or 'regions'\n", path.string().c_str(), hex.c_str());
            continue;
        }
        const std::filesystem::path mask_path = base_dir / mit->second.str();
        std::error_code ec;
        if (!std::filesystem::is_regular_file(mask_path, ec)) {
            std::fprintf(stderr, "[materials] %s: texture %s mask not found: %s\n", path.string().c_str(), hex.c_str(), mask_path.string().c_str());
            continue;
        }

        PendingEntry pe;
        pe.mask_path = mask_path;
        pe.entries.resize(1);
        pe.has_entry.resize(1, 0);
        for (const JsonVal& rval : rit->second.arr()) {
            if (!rval.is_obj()) continue;
            const auto& r = rval.obj();
            const auto id_it = r.find("id");
            if (id_it == r.end() || !id_it->second.is_num()) continue;
            const int rid = static_cast<int>(id_it->second.num() + 0.5);
            if (rid < 1 || rid > 255) {
                std::fprintf(stderr, "[materials] %s: texture %s invalid region id %d (must be 1..255)\n", path.string().c_str(), hex.c_str(), rid);
                continue;
            }
            const auto sh_it = r.find("shader");
            if (sh_it == r.end() || !sh_it->second.is_obj()) continue;
            const auto& sh = sh_it->second.obj();

            PackedEntry e;
            e.p0[0] = read_clamped(sh, "roughness", 0.85f, 0.03f, 1.0f);
            e.p0[1] = read_clamped(sh, "specular", 0.0f, 0.0f, 2.0f);
            e.p0[2] = read_clamped(sh, "metallic", 0.0f, 0.0f, 1.0f);
            e.p0[3] = read_clamped(sh, "rim_sheen", 0.0f, 0.0f, 1.5f);
            e.p1[0] = read_clamped(sh, "rim_power", 3.0f, 0.5f, 8.0f);
            e.p1[1] = read_clamped(sh, "env_strength", 0.0f, 0.0f, 2.0f);
            e.p1[2] = read_clamped(sh, "normal_strength", 0.0f, 0.0f, 1.0f);
            e.p1[3] = read_clamped(sh, "f0", 0.04f, 0.0f, 1.0f);

            const size_t idx = static_cast<size_t>(rid);
            if (idx >= pe.entries.size()) {
                pe.entries.resize(idx + 1);
                pe.has_entry.resize(idx + 1, 0);
            }
            pe.entries[idx] = e;
            pe.has_entry[idx] = 1;
            pe.max_region_id = std::max<uint8_t>(pe.max_region_id, static_cast<uint8_t>(rid));
        }

        if (pe.max_region_id == 0) continue;
        g_entries.emplace(hsh, std::move(pe));
    }
}

void index_manifests() {
    if (g_indexed) return;
    g_indexed = true;
    if (!mods_on()) return;
    for (const ModInfo* m : mods_active()) {
        if (m == nullptr) continue;
        // Standalone `materials/` takes priority over `detail/materials/` inside the same mod.
        const std::filesystem::path p1 = m->dir / "materials" / "materials.json";
        const std::filesystem::path p2 = m->dir / "detail" / "materials" / "materials.json";
        std::error_code ec;
        if (std::filesystem::is_regular_file(p1, ec)) load_manifest(p1);
        if (std::filesystem::is_regular_file(p2, ec)) load_manifest(p2);
    }
    if (!g_entries.empty())
        std::printf("[materials] %zu texture region masks indexed from active mods\n", g_entries.size());
}

std::shared_ptr<const TextureRegions> decode_mask(uint64_t hsh, const PendingEntry& pe) {
    std::FILE* f = platform::open_file(pe.mask_path, "rb");
    if (f == nullptr) {
        std::fprintf(stderr, "[materials] cannot open mask %s\n", pe.mask_path.string().c_str());
        return nullptr;
    }
    int w = 0, h = 0, n = 0;
    stbi_uc* data = stbi_load_from_file(f, &w, &h, &n, 1);
    std::fclose(f);
    if (data == nullptr || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        std::fprintf(stderr, "[materials] %s: not a valid mask PNG (%s)\n", pe.mask_path.string().c_str(),
                     data == nullptr ? stbi_failure_reason() : "past 4096 pixels");
        if (data != nullptr) stbi_image_free(data);
        return nullptr;
    }
    auto tr = std::make_shared<TextureRegions>();
    tr->hash = hsh;
    tr->mask_w = static_cast<uint32_t>(w);
    tr->mask_h = static_cast<uint32_t>(h);
    tr->mask_r8.assign(data, data + static_cast<size_t>(w) * h);
    stbi_image_free(data);
    tr->max_region_id = pe.max_region_id;
    tr->entries = pe.entries;
    tr->has_entry = pe.has_entry;
    return tr;
}

}  // namespace

bool has_any() {
    int v = g_has_any.load(std::memory_order_acquire);
    if (v < 0) {
        std::scoped_lock lock(g_lock);
        index_manifests();
        v = !g_entries.empty() ? 1 : 0;
        g_has_any.store(v, std::memory_order_release);
    }
    return v != 0;
}

std::shared_ptr<const TextureRegions> find(uint64_t hash) {
    if (!has_any()) return nullptr;
    if (texture_mods::is_explicit_override(hash)) return nullptr;
    std::scoped_lock lock(g_lock);
    const auto it = g_entries.find(hash);
    if (it == g_entries.end()) return nullptr;
    auto [slot, fresh] = g_loaded.try_emplace(hash);
    if (fresh) slot->second = decode_mask(hash, it->second);
    return slot->second;
}

}  // namespace rac1::region_materials
