// orig: (host) see effect_reader.h
#include <native/effect_reader.h>

#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/aridia_ocean.h>
#include <game/ovl/particles_draw.h>
#include <game/ovl/quad_draw.h>
#include <game/ovl/sparkles_draw.h>
#include <game/render/mrp_lod.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace rac1::native_world {

namespace {

using namespace rac::scene;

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

// 256 colours through their palette, whose opacity is 0x80
void texels(const uint8_t* tex, const uint8_t* pal, size_t n, uint32_t* out) {
    for (size_t k = 0; k < n; ++k) {
        const uint32_t c = tex[k];
        const uint32_t p = get<uint32_t>(pal, 4 * (((c & 8) != 0) != ((c & 16) != 0) ? c ^ 0x18u : c));  // (CSM1's order)
        out[k] = (p & 0xffffff) | std::min(255u, 2 * (p >> 24)) << 24;
    }
}

Effects g_own, g_wide;
Effects& now() { return mrp_lod_in_effects_shadow() ? g_wide : g_own; }

// A record (particles_draw.cpp has its fields), as the pass and its VU1 program draw it
void quad_of(const uint8_t* p, const uint8_t* sine, float far_clip, Effects& out) {
    EffectQuad q;
    const uint32_t shape = p[1] & 3, range = p[9];
    const auto wave = [&](uint32_t step) { return get<float>(sine, 4 * (step & 255)); };
    const float s = wave(p[8]), c = wave(p[8] + 192u);  // (as the pass takes them: a quarter of a turn back)
    const Vec3 from = get<Vec3>(p, 0x10), to = get<Vec3>(p, 0x20);
    q.fade_near = 0.25f * static_cast<float>(range & 15), q.fade_in = 1;
    q.fade_far = std::min(32.0f * static_cast<float>(range >> 4), far_clip), q.fade_out = 16;
    for (uint32_t& v : q.rgba) v = get<uint32_t>(p, 4);
    q.texture = p[2];
    q.adds = p[3] == 0x48;
    if (!q.adds && p[3] != 0x44 && shape != 2) ++out.unknown;
    if (shape < 2) {
        q.at = from;
        if (shape == 0) {  // turned to the view; the screen's rows go down, the corners' y up
            const float h = get<float>(p, 0xc) / 210000.0f;
            q.shape = EffectQuad::Shape::Facing, q.ease = 0.5f;
            q.corner[0] = {s * h, -c * h, 0}, q.corner[1] = {-c * h, -s * h, 0}, q.corner[2] = {c * h, s * h, 0}, q.corner[3] = {-s * h, c * h, 0};
        } else {  // flat on the ground
            const float h = get<float>(p, 0xc) * u2f(0x361fc873u);
            q.corner[0] = {s * h, c * h, 0}, q.corner[1] = {-c * h, s * h, 0}, q.corner[2] = {c * h, -s * h, 0}, q.corner[3] = {-s * h, -c * h, 0};
            q.nearest = h + 0.0625f;
        }
    } else {
        q.at = {(from.x + to.x) * 0.5f, (from.y + to.y) * 0.5f, (from.z + to.z) * 0.5f};
        q.corner[0] = {from.x - q.at.x, from.y - q.at.y, from.z - q.at.z}, q.corner[1] = {to.x - q.at.x, to.y - q.at.y, to.z - q.at.z};
        q.rgba[1] = get<uint32_t>(p, 0xc);
        if (shape == 2) {  // (a line covers, whatever its record says, and is there or not)
            q.shape = EffectQuad::Shape::Line, q.texture = -1, q.adds = false;
            q.fade_in = q.fade_out = 0;
            q.width = 1.0f / 448.0f;  // (a row of the original's picture)
        } else {
            q.shape = EffectQuad::Shape::Ribbon;
            q.width = get<float>(p, 0x1c), q.width_end = q.width * get<float>(p, 0x2c);
        }
    }
    out.particles.push_back(q);
}

// orig: (host) the pass's list: `count` halfwords at `list`, indices in the pool, far to near
void obs_list(uint32_t list, uint32_t count) {
    Effects& out = now();
    out.particles.clear(), out.unknown = 0;
    const uint8_t* sine = bytes(OV(0x00166880u), 0x400);
    const float far_clip = static_cast<float>(lw(OV(0x0016017cu))) / 4096.0f;
    const uint32_t pool = lwu(OV(0x0016016cu));
    if (sine == nullptr) return;
    for (uint32_t i = 0; i < count; ++i)
        if (const uint8_t* p = bytes(pool + (static_cast<uint32_t>(lhu(list + 2 * i)) << 6), 0x40)) quad_of(p, sine, far_clip, out);
}

// orig: (host) ari_ocean_tex_upload_l2's: both through the first one's palette, as the original does by its own slip
struct Blend {
    uint32_t dst, idx0, clut, idx1, count;
    float way;
};
std::vector<Blend> g_blends;  // the frame's
void obs_blend(uint32_t dst, uint32_t idx0, uint32_t clut, uint32_t idx1, uint32_t count, float way) { g_blends.push_back({dst, idx0, clut, idx1, count, way}); }

// The table of effect textures (hud.cpp effect_tex0): 16 bytes each, the GS's name for it while a block of draws has it, then where its
// texels and its palette are from the textures' start, x 16, and its sides' log2
struct QuadTable {
    const uint8_t* at = nullptr;
    uint32_t count = 0;
};
QuadTable quad_table() {
    const uint32_t n = std::min(static_cast<uint32_t>(std::max(lw(OV(0x0015f41cu)), 0)), 112u);  // (0x700 bytes)
    return {bytes(OV(0x0016d180u), 16 * n), n};
}

// orig: (host) 0x1fd228's arguments (quad_draw.h)
void obs_quad(uint32_t desc, uint32_t matrix) {
    Effects& out = now();
    EffectQuad q;
    uint8_t strange = 0;  // (why not: 1 a clamp to a region, 2 a blend, 8 a texture of its own)
    uint8_t d[0x90];
    for (uint32_t i = 0; i < sizeof d; i += 4) {  // (it may be on the scratchpad)
        const uint32_t w = lwu(desc + i);
        std::memcpy(d + i, &w, 4);
    }
    Vec3 p[4];
    for (uint32_t k = 0; k < 4; ++k) {
        p[k] = get<Vec3>(d, 16 * k);
        if (matrix != 0) {
            const float v[4] = {p[k].x, p[k].y, p[k].z, get<float>(d, 16 * k + 12)};
            float o[3] = {};
            for (uint32_t c = 0; c < 4; ++c)
                for (uint32_t l = 0; l < 3; ++l) o[l] += lwc1(matrix + 16 * c + 4 * l) * v[c];
            p[k] = {o[0], o[1], o[2]};
        }
    }
    q.at = {(p[0].x + p[1].x + p[2].x + p[3].x) * 0.25f, (p[0].y + p[1].y + p[2].y + p[3].y) * 0.25f, (p[0].z + p[1].z + p[2].z + p[3].z) * 0.25f};
    for (uint32_t k = 0; k < 4; ++k) {
        q.corner[k] = {p[k].x - q.at.x, p[k].y - q.at.y, p[k].z - q.at.z};
        q.rgba[k] = get<uint32_t>(d, 0x40 + 4 * k);
        q.uv[k][0] = get<float>(d, 0x50 + 8 * k), q.uv[k][1] = get<float>(d, 0x54 + 8 * k);
    }
    const uint64_t clamp = get<uint64_t>(d, 0x70), tex0 = get<uint64_t>(d, 0x78), tex1 = get<uint64_t>(d, 0x80), alpha = get<uint64_t>(d, 0x88);
    if ((clamp & 2) != 0 || (clamp & 8) != 0) strange |= 1;
    if ((alpha & 0xff) != 0x44 && (alpha & 0xff) != 0x48) strange |= 2;
    q.adds = (alpha & 0xff) == 0x48;
    // (the fog's term is Q x w, the same at any depth; its byte as 0x1fd228 clamps it)
    q.clear = std::floor(std::clamp(lwc1(OV(0x0016cbecu)) + lwc1(OV(0x00160bf0u)), 0.0f, 255.0f)) / 255.0f;
    const QuadTable t = quad_table();
    q.texture = -1;
    for (uint32_t i = 0; t.at != nullptr && i < t.count && q.texture < 0; ++i)
        if (const uint64_t have = get<uint64_t>(t.at, 16 * i); have != 0 && have == tex0)
            q.texture = kQuadTextures + static_cast<int32_t>(8 * i) + ((clamp & 1) == 0 ? kTexRepeatU : 0) + ((clamp & 4) == 0 ? kTexRepeatV : 0) + ((tex1 & 0x20) == 0 ? kTexNearest : 0);
    if (q.texture < 0) strange |= 8;
    out.quads.push_back(q), out.strange.push_back(strange);
}

// orig: (host) the sparkles' 16 slots (sparkles_draw.cpp): the size is the screen's, as it was on the original's picture
void obs_sparkles() {
    Effects& out = now();
    float rows[4][4];  // [row][column] of the world seen by the camera (0x166cc0)
    for (uint32_t c = 0; c < 4; ++c)
        for (uint32_t l = 0; l < 4; ++l) rows[l][c] = lwc1(OV(0x00166cc0u) + 16 * c + 4 * l);
    const auto length = [&](int l) { return std::sqrt(rows[l][0] * rows[l][0] + rows[l][1] * rows[l][1] + rows[l][2] * rows[l][2]); };
    const float k = lwc1(OV(0x0016cc50u));
    const Vec3 eye{lwc1(OV(0x00166dc0u)), lwc1(OV(0x00166dc4u)), lwc1(OV(0x00166dc8u))};
    for (uint32_t i = 0; i < 16; ++i) {
        const uint32_t e = OV(0x0016ea40u) + 32 * i;
        if (lh(e + 0x10) <= 0) continue;
        EffectQuad q;
        q.at = {lwc1(e), lwc1(e + 4), lwc1(e + 8)};
        const Vec3 d{q.at.x - eye.x, q.at.y - eye.y, q.at.z - eye.z};
        const float away = std::clamp(std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z), 2.0f, 18.0f);
        const float w = rows[3][0] * d.x + rows[3][1] * d.y + rows[3][2] * d.z;
        const float size = lwc1(e + 0x1c) * static_cast<float>(lh(e + 0x12) + 0x10) * 0.015625f * (24.0f - away);  // (the picture's pixels)
        const float s = size * std::sin(lwc1(e + 0x18)), c = size * std::cos(lwc1(e + 0x18));
        const float px = w / (k * length(0)), py = w / (k * length(1));
        q.shape = EffectQuad::Shape::Facing, q.adds = true;
        q.corner[0] = {s * px, -c * py, 0}, q.corner[1] = {c * px, s * py, 0}, q.corner[2] = {-c * px, -s * py, 0}, q.corner[3] = {-s * px, c * py, 0};
        for (uint32_t& v : q.rgba) v = static_cast<uint32_t>(lh(e + 0x12)) << 24 | 0x808080u;
        q.texture = kQuadTextures + 8 * 0x13;
        out.quads.push_back(q), out.strange.push_back(quad_table().count > 0x13 ? 0 : 1);
    }
}

// The textures' table: 8 bytes each, the palette's address x 16 + its format, the texels' x 16 + their side's log2
struct Table {
    const uint8_t* at = nullptr;
    uint32_t count = 0;
};
Table table() {
    const uint32_t n = std::min(static_cast<uint32_t>(std::max(lw(OV(0x00160180u)), 0)), 128u);
    return {bytes(OV(0x001b1a80u), 8 * n), n};
}

}  // namespace

// orig: (host) see effect_reader.h
void effects_install() { g_particles_observer = obs_list, g_quad_observer = obs_quad, g_sparkles_observer = obs_sparkles, g_texture_blend_observer = obs_blend; }
const Effects& effects(bool widened) { return widened ? g_wide : g_own; }
void noted_begin() {
    g_blends.clear();
    for (Effects* e : {&g_own, &g_wide}) e->quads.clear(), e->strange.clear();
}
uint32_t noted() { return static_cast<uint32_t>(now().quads.size()); }

// orig: (host) see effect_reader.h
uint64_t effect_textures_sum() {
    const Table t = table();
    const QuadTable quads = quad_table();
    if (t.at == nullptr) return 0;
    uint64_t v = 0xcbf29ce484222325ull;
    const auto add = [&](const uint8_t* p, uint32_t n) {
        for (; n >= 8; n -= 8, p += 8) v = (v ^ get<uint64_t>(p)) * 0x100000001b3ull, v ^= v >> 32;
    };
    add(t.at, 8 * t.count);
    for (uint32_t i = 0; i < t.count; ++i)  // (a line of each: a level brings them all at once)
        for (const uint32_t word : {get<uint32_t>(t.at, 8 * i), get<uint32_t>(t.at, 8 * i + 4)})
            if (const uint8_t* p = bytes((word >> 4) + 0x180, 0x40)) add(p, 0x40);
    const uint32_t from = lwu(OV(0x0015f420u));
    for (uint32_t i = 0; quads.at != nullptr && i < quads.count; ++i) {
        add(quads.at + 16 * i + 8, 8);
        for (const uint32_t word : {8u, 10u})
            if (const uint8_t* p = bytes(from + 16u * get<uint16_t>(quads.at, 16 * i + word) + 0x80, 0x40)) add(p, 0x40);
    }
    return v | 1;
}

// orig: (host) see effect_reader.h
std::vector<EffectTexels> read_quad_textures() {
    const QuadTable t = quad_table();
    std::vector<EffectTexels> all(t.at != nullptr ? t.count : 0);
    const uint32_t from = lwu(OV(0x0015f420u));
    for (uint32_t i = 0; i < all.size(); ++i) {
        const uint32_t wl = get<uint16_t>(t.at, 16 * i + 12), hl = get<uint16_t>(t.at, 16 * i + 14);
        if (wl > 9 || hl > 9) continue;
        const uint8_t *tex = bytes(from + 16u * get<uint16_t>(t.at, 16 * i + 8), 1u << (wl + hl)), *pal = bytes(from + 16u * get<uint16_t>(t.at, 16 * i + 10), 0x400);
        if (tex == nullptr || pal == nullptr) continue;
        all[i].w = 1u << wl, all[i].h = 1u << hl;
        all[i].px.resize(size_t{1} << (wl + hl));
        texels(tex, pal, all[i].px.size(), all[i].px.data());
    }
    return all;
}

// orig: (host) see effect_reader.h
TurningTexture turning_texture(const std::vector<uint32_t>& texels) {
    for (const Blend& b : g_blends) {
        if (b.count != texels.size() || b.count % 64 != 0) continue;
        // (drawn as 24 bits a texel it has no alpha)
        const bool bare = std::all_of(texels.begin(), texels.end(), [](uint32_t t) { return t >> 24 == 0; });
        const uint32_t seen = bare ? 0xffffffu : ~0u;
        const uint8_t *now = bytes(b.dst, 4 * b.count), *from = bytes(b.idx0, b.count), *to = bytes(b.idx1, b.count), *pal = bytes(b.clut, 0x400);
        if (now == nullptr || from == nullptr || to == nullptr || pal == nullptr) continue;
        bool same = true;
        for (uint32_t i = 0; same && i < b.count; i += 61) same = (get<uint32_t>(now, 4 * i) & seen) == texels[i];
        if (!same) {
            static int said = 0;  // (a dozen)
            if (said++ < 12) {
                uint32_t at = 0;
                while (at + 1 < b.count && (get<uint32_t>(now, 4 * at) & seen) == texels[at]) ++at;
                std::printf("[native surfaces] a texture between two at %x (%zu this frame, %u texels): texel %u is %08x, drawn with %08x\n", b.dst, g_blends.size(), b.count, at, get<uint32_t>(now, 4 * at), texels[at]);
            }
            continue;
        }
        TurningTexture t;
        t.count = b.count, t.turned = b.way, t.from = b.idx0, t.to = b.idx1, t.palette = b.clut;
        t.bare = bare;
        uint64_t v = 0xcbf29ce484222325ull ^ b.count ^ (bare ? 1ull << 40 : 0);
        const auto add = [&](const uint8_t* p, uint32_t n) {
            for (; n >= 8; n -= 8, p += 8) v = (v ^ get<uint64_t>(p)) * 0x100000001b3ull, v ^= v >> 32;
        };
        add(from, b.count), add(to, b.count), add(pal, 0x400);
        t.key = v | 1;
        return t;
    }
    return {};
}

// orig: (host) see effect_reader.h
bool read_turning_texture(const TurningTexture& t, const std::vector<uint32_t>& now, std::vector<uint32_t>& px) {
    const uint8_t *from = bytes(t.from, t.count), *to = bytes(t.to, t.count), *pal = bytes(t.palette, 0x400);
    if (from == nullptr || to == nullptr || pal == nullptr || now.size() != t.count) return false;
    px.resize(2 * static_cast<size_t>(t.count));
    texels(from, pal, t.count, px.data()), texels(to, pal, t.count, px.data() + t.count);
    if (t.bare)
        for (uint32_t& p : px) p &= 0xffffff;
    for (uint32_t i = 0; i < t.count; ++i)  // (what the game made of them this frame)
        for (int l = 0; l < 4; ++l) {
            const float a = static_cast<float>(px[i] >> 8 * l & 255), b = static_cast<float>(px[t.count + i] >> 8 * l & 255);
            const float was = static_cast<float>(now[i] >> 8 * l & 255) * (l == 3 ? 2.0f : 1.0f);
            if (std::fabs(a + (b - a) * t.turned - std::min(was, 255.0f)) > (l == 3 ? 3.0f : 1.5f)) {
                static int said = 0;  // (two dozen)
                if (said++ < 24)
                    std::printf("[native surfaces] two textures of %u at %x and %x, palette %x, turned %.4f%s: texel %u, channel %d from %.0f to %.0f, drawn %.0f\n", t.count, t.from, t.to, t.palette, t.turned,
                                t.bare ? ", bare" : "", i, l, a, b, was);
                return false;
            }
        }
    return true;
}

// orig: (host) see effect_reader.h
bool read_particle_textures(std::vector<uint32_t>& px, uint32_t& count) {
    constexpr uint32_t kPixels = kParticleSide * kParticleSide;
    const Table t = table();
    if (t.at == nullptr) return false;
    count = t.count;
    px.assign(static_cast<size_t>(count) * kPixels, 0);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t a = get<uint32_t>(t.at, 8 * i), b = get<uint32_t>(t.at, 8 * i + 4);
        const uint8_t *pal = bytes(a >> 4, 0x400), *tex = bytes(b >> 4, kPixels);
        if ((a & 15) != 0 || (b & 15) != 5 || pal == nullptr || tex == nullptr) return false;
        texels(tex, pal, kPixels, px.data() + static_cast<size_t>(i) * kPixels);
    }
    return true;
}

}  // namespace rac1::native_world
