// orig: (host) see effect_reader.h
#include <native/effect_reader.h>

#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/particles_draw.h>
#include <game/render/mrp_lod.h>
#include <game/render/texture_mods.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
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

Particles g_own, g_wide;

// A record (particles_draw.cpp has its fields), as the pass and its VU1 program draw it
void quad_of(const uint8_t* p, const uint8_t* sine, float far_clip, Particles& out) {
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
    out.quads.push_back(q);
}

// orig: (host) the pass's list: `count` halfwords at `list`, indices in the pool, far to near
void obs_list(uint32_t list, uint32_t count) {
    Particles& out = mrp_lod_in_effects_shadow() ? g_wide : g_own;
    out.quads.clear(), out.unknown = 0;
    const uint8_t* sine = bytes(OV(0x00166880u), 0x400);
    const float far_clip = static_cast<float>(lw(OV(0x0016017cu))) / 4096.0f;
    const uint32_t pool = lwu(OV(0x0016016cu));
    if (sine == nullptr) return;
    for (uint32_t i = 0; i < count; ++i)
        if (const uint8_t* p = bytes(pool + (static_cast<uint32_t>(lhu(list + 2 * i)) << 6), 0x40)) quad_of(p, sine, far_clip, out);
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
void particles_install() { g_particles_observer = obs_list; }
const Particles& particles(bool widened) { return widened ? g_wide : g_own; }

// orig: (host) see effect_reader.h
uint64_t particle_textures_sum() {
    const Table t = table();
    if (t.at == nullptr) return 0;
    uint64_t v = 0xcbf29ce484222325ull;
    const auto add = [&](const uint8_t* p, uint32_t n) {
        for (; n >= 8; n -= 8, p += 8) v = (v ^ get<uint64_t>(p)) * 0x100000001b3ull, v ^= v >> 32;
    };
    add(t.at, 8 * t.count);
    for (uint32_t i = 0; i < t.count; ++i)  // (a line of each: a level brings them all at once)
        for (const uint32_t word : {get<uint32_t>(t.at, 8 * i), get<uint32_t>(t.at, 8 * i + 4)})
            if (const uint8_t* p = bytes((word >> 4) + 0x180, 0x40)) add(p, 0x40);
    return v | 1;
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
        uint32_t* out = px.data() + static_cast<size_t>(i) * kPixels;
        for (uint32_t k = 0; k < kPixels; ++k) {
            const uint32_t c = tex[k];
            const uint32_t p = get<uint32_t>(pal, 4 * (((c & 8) != 0) != ((c & 16) != 0) ? c ^ 0x18u : c));  // (CSM1's order)
            out[k] = (p & 0xffffff) | std::min(255u, 2 * (p >> 24)) << 24;
        }
    }
    return true;
}

}  // namespace rac1::native_world
