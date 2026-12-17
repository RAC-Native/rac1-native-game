// See region_materials.h.
#include <game/render/region_materials.h>

#include <game/render/texture_mods.h>
#include <runtime/kernel/mods.h>
#include <platform/platform.h>

#include <stb_image.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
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
            // Strict RFC 8259 JSON number grammar, parsed independently of process LC_NUMERIC.
            const size_t start = pos;
            if (s[pos] == '-') ++pos;
            if (pos >= n || s[pos] < '0' || s[pos] > '9') {
                err = "bad number";
                return false;
            }
            if (s[pos] == '0') {
                ++pos;
                if (pos < n && s[pos] >= '0' && s[pos] <= '9') {
                    err = "leading zero in number";
                    return false;
                }
            } else {
                while (pos < n && s[pos] >= '0' && s[pos] <= '9') ++pos;
            }
            if (pos < n && s[pos] == '.') {
                ++pos;
                if (pos >= n || s[pos] < '0' || s[pos] > '9') {
                    err = "bad fractional number";
                    return false;
                }
                while (pos < n && s[pos] >= '0' && s[pos] <= '9') ++pos;
            }
            if (pos < n && (s[pos] == 'e' || s[pos] == 'E')) {
                ++pos;
                if (pos < n && (s[pos] == '+' || s[pos] == '-')) ++pos;
                if (pos >= n || s[pos] < '0' || s[pos] > '9') {
                    err = "bad exponent";
                    return false;
                }
                while (pos < n && s[pos] >= '0' && s[pos] <= '9') ++pos;
            }
            double val = 0.0;
            const auto res = std::from_chars(s + start, s + pos, val, std::chars_format::general);
            if (res.ec != std::errc{} || res.ptr != s + pos || !std::isfinite(val)) {
                err = "bad number";
                return false;
            }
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
    std::filesystem::path aux_path;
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

    std::vector<ParsedTexture> parsed;
    std::string err;
    if (!parse_manifest_text(text, path.parent_path(), parsed, &err, true)) {
        std::fprintf(stderr, "[materials] %s: %s\n", path.string().c_str(), err.c_str());
        return;
    }
    for (auto& pt : parsed) {
        if (g_entries.contains(pt.hash)) continue;  // higher-priority mod already won this hash
        PendingEntry pe;
        pe.mask_path = std::move(pt.mask_path);
        pe.aux_path = std::move(pt.aux_path);
        pe.max_region_id = pt.max_region_id;
        pe.entries = std::move(pt.entries);
        pe.has_entry = std::move(pt.has_entry);
        g_entries.emplace(pt.hash, std::move(pe));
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
    if (!pe.aux_path.empty()) {
        std::FILE* fa = platform::open_file(pe.aux_path, "rb");
        if (fa != nullptr) {
            int aw = 0, ah = 0, an = 0;
            // Force 4 channels so both compact 2-channel LA PNGs (L->R, A->A) and legacy RGBA PNGs (R, A) pack cleanly into RG8.
            stbi_uc* adata = stbi_load_from_file(fa, &aw, &ah, &an, 4);
            std::fclose(fa);
            if (adata != nullptr && aw > 0 && ah > 0 && aw <= 4096 && ah <= 4096) {
                tr->aux_w = static_cast<uint32_t>(aw);
                tr->aux_h = static_cast<uint32_t>(ah);
                const size_t n_px = static_cast<size_t>(aw) * static_cast<size_t>(ah);
                tr->aux_rg8.resize(n_px * 2);
                for (size_t i = 0; i < n_px; ++i) {
                    tr->aux_rg8[2 * i + 0] = adata[4 * i + 0];  // height (128 neutral)
                    tr->aux_rg8[2 * i + 1] = adata[4 * i + 3];  // interior flag (255 inside, 0 near border)
                }
            } else {
                std::fprintf(stderr, "[materials] %s: ignoring invalid aux PNG (%s)\n", pe.aux_path.string().c_str(),
                             adata == nullptr ? stbi_failure_reason() : "past 4096 pixels");
            }
            if (adata != nullptr) stbi_image_free(adata);
        }
    }
    return tr;
}

}  // namespace

bool resolve_safe_mask_path(const std::filesystem::path& base_dir, const std::string& rel, std::filesystem::path& out) {
    if (rel.empty() || rel.find('\0') != std::string::npos) return false;
    // Refuse POSIX/Windows absolute roots and Windows drive prefixes (e.g. C:\foo or /etc/passwd).
    if (rel[0] == '/' || rel[0] == '\\') return false;
    if (rel.size() >= 2 && std::isalpha(static_cast<unsigned char>(rel[0])) && rel[1] == ':') return false;

    // Split on both '/' and '\\' and reject any '..' traversal segment on every OS.
    std::filesystem::path clean_rel;
    size_t i = 0;
    while (i < rel.size()) {
        while (i < rel.size() && (rel[i] == '/' || rel[i] == '\\')) ++i;
        if (i >= rel.size()) break;
        size_t j = i;
        while (j < rel.size() && rel[j] != '/' && rel[j] != '\\') ++j;
        const std::string seg = rel.substr(i, j - i);
        if (seg == "..") return false;
        if (seg != ".") clean_rel /= seg;
        i = j;
    }
    if (clean_rel.empty() || clean_rel.is_absolute() || clean_rel.has_root_name() || clean_rel.has_root_directory())
        return false;

    const std::filesystem::path norm = clean_rel.lexically_normal();
    if (norm.empty() || norm.is_absolute() || *norm.begin() == "..") return false;

    out = base_dir / norm;
    return true;
}

bool parse_manifest_text(const std::string& text,
                         const std::filesystem::path& base_dir,
                         std::vector<ParsedTexture>& out,
                         std::string* err,
                         bool check_exists) {
    out.clear();
    JsonParser jp{text.c_str(), text.size(), 0, {}};
    JsonVal root;
    if (!jp.parse_value(root) || !root.is_obj()) {
        if (err != nullptr) *err = "invalid JSON (" + jp.err + " at byte " + std::to_string(jp.pos) + ")";
        return false;
    }
    jp.ws();
    if (jp.pos != jp.n) {
        if (err != nullptr) *err = "trailing data after JSON at byte " + std::to_string(jp.pos);
        return false;
    }
    const auto& robj = root.obj();
    const auto vit = robj.find("version");
    if (vit == robj.end() || !vit->second.is_num() || static_cast<int>(vit->second.num()) != 1) {
        if (err != nullptr) *err = "unsupported version (expected 1)";
        return false;
    }
    const auto tit = robj.find("textures");
    if (tit == robj.end() || !tit->second.is_obj()) {
        if (err != nullptr) *err = "missing 'textures' object";
        return false;
    }

    for (const auto& [hex, tval] : tit->second.obj()) {
        uint64_t hsh = 0;
        if (!parse_hex16(hex, hsh) || !tval.is_obj()) {
            std::fprintf(stderr, "[materials] skipping invalid texture key '%s'\n", hex.c_str());
            continue;
        }
        const auto& tobj = tval.obj();
        const auto mit = tobj.find("mask");
        const auto rit = tobj.find("regions");
        if (mit == tobj.end() || !mit->second.is_str() || rit == tobj.end() || !rit->second.is_arr()) {
            std::fprintf(stderr, "[materials] texture %s missing 'mask' or 'regions'\n", hex.c_str());
            continue;
        }
        std::filesystem::path mask_path;
        if (!resolve_safe_mask_path(base_dir, mit->second.str(), mask_path)) {
            std::fprintf(stderr, "[materials] texture %s refused unsafe mask path '%s'\n",
                         hex.c_str(), mit->second.str().c_str());
            continue;
        }
        if (check_exists) {
            std::error_code ec;
            if (!std::filesystem::is_regular_file(mask_path, ec)) {
                std::fprintf(stderr, "[materials] texture %s mask not found: %s\n",
                             hex.c_str(), mask_path.string().c_str());
                continue;
            }
        }

        std::filesystem::path aux_path;
        if (const auto ait = tobj.find("aux"); ait != tobj.end() && ait->second.is_str()) {
            if (!resolve_safe_mask_path(base_dir, ait->second.str(), aux_path)) {
                std::fprintf(stderr, "[materials] texture %s refused unsafe aux path '%s'\n",
                             hex.c_str(), ait->second.str().c_str());
                continue;
            }
            if (check_exists) {
                std::error_code ec;
                if (!std::filesystem::is_regular_file(aux_path, ec)) {
                    std::fprintf(stderr, "[materials] texture %s aux not found: %s\n",
                                 hex.c_str(), aux_path.string().c_str());
                    aux_path.clear();
                }
            }
        }

        ParsedTexture pt;
        pt.hash = hsh;
        pt.mask_path = std::move(mask_path);
        pt.aux_path = std::move(aux_path);
        pt.entries.resize(1);
        pt.has_entry.resize(1, 0);
        for (const JsonVal& rval : rit->second.arr()) {
            if (!rval.is_obj()) continue;
            const auto& r = rval.obj();
            const auto id_it = r.find("id");
            if (id_it == r.end() || !id_it->second.is_num()) continue;
            const int rid = static_cast<int>(id_it->second.num() + 0.5);
            if (rid < 1 || rid > 255) {
                std::fprintf(stderr, "[materials] texture %s invalid region id %d (must be 1..255)\n", hex.c_str(), rid);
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
            e.p1[1] = read_clamped(sh, "env_strength", 0.0f, 0.0f, 2.5f);
            e.p1[2] = read_clamped(sh, "normal_strength", 0.0f, 0.0f, 1.0f);
            e.p1[3] = read_clamped(sh, "f0", 0.04f, 0.0f, 1.0f);
            e.p2[0] = read_clamped(sh, "fur_weight", 0.0f, 0.0f, 1.0f);
            e.p2[1] = read_clamped(sh, "wrap_light", 0.0f, 0.0f, 1.0f);
            e.p2[2] = read_clamped(sh, "aniso_strength", 0.0f, 0.0f, 1.5f);
            e.p2[3] = read_clamped(sh, "height_strength", 0.0f, 0.0f, 2.0f);

            const size_t idx = static_cast<size_t>(rid);
            if (idx >= pt.entries.size()) {
                pt.entries.resize(idx + 1);
                pt.has_entry.resize(idx + 1, 0);
            }
            pt.entries[idx] = e;
            pt.has_entry[idx] = 1;
            pt.max_region_id = std::max<uint8_t>(pt.max_region_id, static_cast<uint8_t>(rid));
        }

        if (pt.max_region_id == 0) continue;
        out.push_back(std::move(pt));
    }
    return true;
}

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
