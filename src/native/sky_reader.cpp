// orig: (host) see sky_reader.h
#include <native/sky_reader.h>

#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/sky_ee.h>
#include <game/render/texture_mods.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace rac1::native_world {

namespace {

using namespace rac::scene;

// The asset: +6 its shells, +8 its sprites, +0xc its textures, +0x10 the textures' records (0x10 each: +8 / +0xa the texels and the
// palette from +0x14 in 16 bytes, +0xc / +0xe the sides' log2), +0x1c the sprites (0x20 each), +0x20 the shells. A shell: its parts'
// count, not 0 when it has no texture, then from +0x10 the parts (0x20 each: +0x10 their data, +0x14 / +0x16 vertices and triangles,
// +0x18 / +0x1a / +0x1c the positions, the texture coordinates or colours and the triangles in the data, +0x1e its bytes)
constexpr uint32_t kMostShells = 8, kMostParts = 1024, kMostSprites = 1024, kMostTextures = 64;

const uint8_t* bytes(uint32_t at, uint32_t n) {
    const auto* p = static_cast<const uint8_t*>(ee_ram_ptr_read(at));
    return p != nullptr && n != 0 && at + n > at && ee_ram_ptr_read(at + n - 1) == p + n - 1 ? p : nullptr;
}
template <class T>
T get(const uint8_t* p, uint32_t at = 0) {
    T v;
    std::memcpy(&v, p + at, sizeof v);
    return v;
}
const uint8_t* asset() {
    const uint8_t* p = bytes(OV(0x0016051cu), 4);
    const uint32_t at = p != nullptr ? get<uint32_t>(p) : 0;
    return at != 0 ? bytes(at, 0x40) : nullptr;
}

SkyFrame g_frame_sky;

void obs_begin() { g_frame_sky.parts.clear(), g_frame_sky.sprites.clear(); }
void obs_shell(uint32_t index) {
    SkyPart p;
    p.shell = static_cast<int32_t>(index);
    if (const uint8_t* m = bytes(OV(0x001bd7e0u), 0x30)) {
        Vec3* const axis[3] = {&p.x, &p.y, &p.z};
        for (uint32_t c = 0; c < 3; ++c) *axis[c] = get<Vec3>(m, 0x10 * c);
    }
    g_frame_sky.parts.push_back(p);
}
// The stars' size on the screen is +0x1c x 0x16cc4c over their depth, in the pixels the sprite program scales by 0x160794; a direction
// one up for one ahead is so many of those pixels from the middle (the view's rows 0x166cc0 and 0x16cc50): their size from the eye
float star_scale() {
    const uint8_t *rows = bytes(OV(0x00166cc0u), 0x30), *q = bytes(OV(0x0016cc50u), 4), *k = bytes(OV(0x0016cc4cu), 4), *s = bytes(OV(0x00160790u), 0x10);
    if (rows == nullptr || q == nullptr || k == nullptr || s == nullptr) return 0;
    const auto length = [&](uint32_t lane) { return std::hypot(get<float>(rows, 4 * lane), get<float>(rows, 0x10 + 4 * lane), get<float>(rows, 0x20 + 4 * lane)); };
    const float up = length(1) * std::fabs(get<float>(q)), ahead = length(3);
    return up > 0 && ahead > 0 ? std::fabs(get<float>(k) * get<float>(s, 4)) * ahead / up : 0;
}
void obs_sprites() {
    const uint8_t* sky = asset();
    if (sky == nullptr) return;
    const uint32_t n = std::min<uint32_t>(get<uint16_t>(sky, 8), kMostSprites);
    const uint8_t* s = bytes(get<uint32_t>(sky, 0x1c), 0x20 * n);
    const float scale = star_scale();
    if (s == nullptr || !(scale > 0)) return;
    for (uint32_t i = 0; i < n; ++i, s += 0x20) {
        const auto texture = static_cast<int8_t>(s[2]);
        if (texture >= 0) g_frame_sky.sprites.push_back({get<Vec3>(s, 0x10), get<float>(s, 0x1c) * scale, get<float>(s, 8), get<uint32_t>(s, 4), texture});
    }
    g_frame_sky.parts.push_back({});
}

// FNV-1a by words
struct Sum {
    uint64_t v = 0xcbf29ce484222325ull;
    void add(uint64_t w) { v = (v ^ w) * 0x100000001b3ull, v ^= v >> 32; }
    void add(const uint8_t* p, uint32_t n) {
        for (; n >= 8; n -= 8, p += 8) add(get<uint64_t>(p));
    }
};

// Each part of each shell with the data it has in the memory: `f`(shell, whether it has textures, the part's record, its data, how long)
template <class F>
bool each_part(const uint8_t* sky, F f) {
    const uint32_t shells = get<uint16_t>(sky, 6);
    if (shells > kMostShells) return false;
    for (uint32_t s = 0; s < shells; ++s) {
        const uint32_t at = get<uint32_t>(sky, 0x20 + 4 * s);
        const uint8_t* head = bytes(at, 0x10);
        const uint32_t parts = head != nullptr ? get<uint32_t>(head) : 0;
        if (head == nullptr || parts > kMostParts) return false;
        const uint8_t* rec = parts != 0 ? bytes(at + 0x10, 0x20 * parts) : head;
        if (rec == nullptr) return false;
        for (uint32_t i = 0; i < parts; ++i, rec += 0x20) {
            const uint32_t n = get<uint16_t>(rec, 0x1e);
            const uint8_t* data = bytes(get<uint32_t>(rec, 0x10), n);
            if (data == nullptr) return false;
            f(s, get<uint32_t>(head, 4) == 0, rec, data, n);
        }
    }
    return true;
}

uint32_t doubled_alpha(uint32_t a) { return std::min(255u, 2 * a) << 24; }

bool read_image(const uint8_t* rec, uint32_t data, SkyAsset::Image& out) {
    const uint32_t lw = get<uint16_t>(rec, 0xc), lh = get<uint16_t>(rec, 0xe);
    if (lw > 10 || lh > 10) return false;
    out.w = 1u << lw, out.h = 1u << lh;
    const uint32_t n = out.w * out.h;
    const uint8_t *px = bytes(data + (static_cast<uint32_t>(get<uint16_t>(rec, 8)) << 4), n), *pal = bytes(data + (static_cast<uint32_t>(get<uint16_t>(rec, 0xa)) << 4), 0x400);
    if (px == nullptr || pal == nullptr) return false;
    out.px.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t c = px[i];
        out.px[i] = get<uint32_t>(pal, 4 * (((c & 8) != 0) != ((c & 16) != 0) ? c ^ 0x18u : c));  // (CSM1's order)
    }
    if (texture_mods::on()) {  // (a mod's replacement: its level 0)
        if (const auto rep = texture_mods::find(out.w, out.h, out.px.data(), "sky")) out.px = rep->mips[0], out.w = rep->w, out.h = rep->h;
    }
    for (uint32_t& p : out.px) p = (p & 0xffffff) | doubled_alpha(p >> 24);
    return true;
}

}  // namespace

// orig: (host) see sky_reader.h
void sky_install() { g_sky_observer = {obs_begin, obs_shell, obs_sprites}; }
const SkyFrame& sky_frame() { return g_frame_sky; }

// orig: (host) see sky_reader.h
uint64_t sky_sum() {
    const uint8_t* sky = asset();
    if (sky == nullptr) return 0;
    Sum s;
    s.add(get<uint32_t>(sky, 0x10) | static_cast<uint64_t>(get<uint32_t>(sky, 0x14)) << 32);
    s.add(get<uint16_t>(sky, 0xc));
    const bool ok = each_part(sky, [&](uint32_t shell, bool textured, const uint8_t* rec, const uint8_t* data, uint32_t n) {
        s.add(shell | (textured ? 0x100u : 0u) | static_cast<uint64_t>(n) << 32);
        s.add(rec + 0x10, 0x10);
        s.add(data, n);
    });
    return ok ? s.v | 1 : 0;
}

// orig: (host) see sky_reader.h
bool read_sky(SkyAsset& out) {
    out = {};
    const uint8_t* sky = asset();
    if (sky == nullptr) return false;
    const uint32_t textures = get<uint16_t>(sky, 0xc);
    if (textures > kMostTextures) return false;
    if (textures != 0) {
        const uint8_t* rec = bytes(get<uint32_t>(sky, 0x10), 0x10 * textures);
        if (rec == nullptr) return false;
        for (uint32_t i = 0; i < textures; ++i)
            if (!read_image(rec + 0x10 * i, get<uint32_t>(sky, 0x14), out.images.emplace_back())) return false;
    }
    const uint32_t shells = get<uint16_t>(sky, 6);
    std::vector<std::map<int32_t, std::vector<uint32_t>>> triangles(std::min(shells, kMostShells));  // by shell and texture
    bool good = true;
    const bool ok = each_part(sky, [&](uint32_t shell, bool textured, const uint8_t* rec, const uint8_t* data, uint32_t n) {
        const uint32_t nv = get<uint16_t>(rec, 0x14), nt = get<uint16_t>(rec, 0x16), pos = get<uint16_t>(rec, 0x18), uv = get<uint16_t>(rec, 0x1a), tri = get<uint16_t>(rec, 0x1c);
        if (pos + 8 * nv > n || uv + 4 * nv > n || tri + 4 * nt > n) {
            good = false;
            return;
        }
        const auto first = static_cast<uint32_t>(out.vertices.size());
        for (uint32_t i = 0; i < nv; ++i) {
            const uint8_t *p = data + pos + 8 * i, *c = data + uv + 4 * i;
            SkyVertex v;
            v.pos = {static_cast<float>(get<int16_t>(p)), static_cast<float>(get<int16_t>(p, 2)), static_cast<float>(get<int16_t>(p, 4))};
            if (textured) {
                v.rgba = 0xffffffu | doubled_alpha(p[6]);
                v.u = static_cast<float>(get<uint16_t>(c)) / 4096.0f, v.v = static_cast<float>(get<uint16_t>(c, 2)) / 4096.0f;
            } else {
                v.rgba = (get<uint32_t>(c) & 0xffffff) | doubled_alpha(c[3]);
            }
            out.vertices.push_back(v);
        }
        for (uint32_t i = 0; i < nt; ++i) {
            const uint8_t* t = data + tri + 4 * i;
            if (t[0] >= nv || t[1] >= nv || t[2] >= nv || (textured && t[3] >= textures)) {
                good = false;
                return;
            }
            std::vector<uint32_t>& to = triangles[shell][textured ? t[3] : -1];
            to.insert(to.end(), {first + t[0], first + t[1], first + t[2]});
        }
    });
    if (!ok || !good) return false;
    for (const auto& shell : triangles) {
        out.shells.push_back({static_cast<uint32_t>(out.ranges.size()), static_cast<uint32_t>(shell.size())});
        for (const auto& [texture, list] : shell) {
            out.ranges.push_back({static_cast<uint32_t>(out.indices.size()), static_cast<uint32_t>(list.size()), texture});
            out.indices.insert(out.indices.end(), list.begin(), list.end());
        }
    }
    return true;
}

}  // namespace rac1::native_world
