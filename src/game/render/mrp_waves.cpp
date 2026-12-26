// See mrp_waves.h: Reactive Water, what the game gives the engine's waves and where they go.
#include <game/render/mrp_waves.h>

#include <game/hero/hero.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/render/mrp_lighting.h>
#include <game/render/mrp_moby_renderer.h>
#include <game/render/render_view.h>
#include <profiler/host_profiler.h>
#include <rac/water/waves.h>
#include <runtime/kernel/ee_copy.h>
#include <runtime/vk/vk_context.h>

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <unordered_map>
#include <vector>

namespace rac1 {

int g_reactive_water = [] {
    const char* e = std::getenv("RAC1_REACTIVE_WATER");
    return e != nullptr && std::atoi(e) != 0 ? 1 : 0;
}();
int g_reactive_water_strength = [] {
    const char* e = std::getenv("RAC1_REACTIVE_WATER_STRENGTH");
    return e != nullptr ? std::clamp(std::atoi(e), 0, 300) : 100;
}();

namespace {
// Whether a circle touches the waves' grid: Waves::near up to engine 0.1.29, Waves::touches after it (the pin and a newer engine
// both build; once the pin is past 0.1.29, call touches)
template <class W>
bool on_grid(const W& waves, float x, float y, float radius) {
    if constexpr (requires { waves.touches(x, y, radius); }) return waves.touches(x, y, radius);
    else return waves.near(x, y, radius);
}

constexpr int kWavesUnit = 31;           // (OpenGL: its texture unit, mrp_materials_glsl.inc RAC1_WAVES_FS)
constexpr float kStrength = 1.0f;        // the waves' slope as it is seen
constexpr float kBend = 0.6f;            // what lies under: bent a little less than by water (1), which tore the ground apart near a splash
constexpr float kBendDepth = 3.0f;       // over at most this many units of it (deeper, a wave threw the picture across the screen)
constexpr float kFlatHide = 0.6f;        // how much the water hides at the flattest angle
constexpr float kBiggest = 4.0f;         // a moby whose sphere is larger is no body in the water (a ship, a platform, the scenery)
constexpr size_t kMostTriangles = 4096;  // the seas' triangles kept for a frame

constexpr int16_t kSplashClass = 0x307;  // the game's splash (spawn_moby_307)

constexpr float kSplashRadius = 1.6f;    // its ring: wide, to be seen from 30 units away (a narrower one is finer than the shader draws there)
constexpr float kSplashHeight = -0.6f;
constexpr float kHeroSplash = 1.5f;      // one that starts nearer to Ratchet than this is his

struct Splash { float x, y; uint8_t left; bool hero; };  // (left: its byte +0x23, down by 3 a frame; hero: Ratchet's own)

struct Waves {
    std::mutex m;             // (guards `noted`, `seas` and the window's place: build_vu7 runs on several threads)
    rac::water::Surface noted;  // the seas' triangles as this frame draws them
    std::set<uint32_t> seas;  // (the seas' own moby classes: no body in the water)
    float lo[2] = {}, hi[2] = {};
    bool on = false;

    rac::water::Surface water;  // the last frame's: how high the water stands
    rac::water::Waves waves;
    rac::water::Bodies bodies;
    std::unordered_map<uint32_t, Splash> splashes;  // the game's splashes there are (by their moby), each already answered
    uint32_t light[8] = {};  // the game's point lights in use at the last tick (their ids)
    uint64_t frame = ~0ull;  // the game frame the waves are at
    bool fresh = false;      // moved since they were sent
    int moving = 0;
    // (the hero as last drawn: his sphere's middle over his place, its radius; 0: not drawn yet)
    float hero_off[3] = {}, hero_radius = 0.0f;
    float cpu_ms = 0.0f;

    GLuint gl_tex = 0;
    vk::GpuImage vk_img;
};
// orig: (host) made when first asked for: the option off keeps nothing
Waves*& state() {
    static Waves* w = nullptr;
    return w;
}
bool active() { return g_reactive_water != 0 && g_surface_detail > 0 && g_modern_shadows != 0; }

// orig: (host) where the waves are wanted: around the hero, or before the camera when it is far from him (a cutscene)
glm::vec3 middle() {
    const glm::mat4 I = glm::inverse(render_view_matrix());
    const glm::vec3 cam(I[3]), ahead = -glm::normalize(glm::vec3(I[2]));
    const glm::vec3 hero(draw_lwc1(hero_view().pos.ee_addr()), draw_lwc1(hero_view().pos.y.ee_addr()), draw_lwc1(hero_view().pos.z.ee_addr()));
    if (std::isfinite(hero.x + hero.y + hero.z) && glm::length(hero - cam) < 35.0f) return hero;
    return cam + ahead * 8.0f;
}

// orig: (host) the game's own splashes: where a bomb, a mine or an enemy goes into the water it puts a moby 0x307 on the surface for
// some 40 frames. Each makes a ring when it is first seen. The thing itself is too small to (a bomb's own hollow is a cell or two wide),
// and is not always drawn as it meets the water. Ratchet's makes none: he is a body and makes his own
void splashes(Waves& S) {
    const uint32_t first = draw_lwu(OV(0x0015ffd8u)), last = draw_lwu(OV(0x0015ffe0u));
    const float hx = draw_lwc1(hero_view().pos.ee_addr()), hy = draw_lwc1(hero_view().pos.y.ee_addr());
    std::unordered_map<uint32_t, Splash> now;
    for (uint32_t m = first; m != 0 && m < 0x01fe0000u && m <= last && draw_lbu(m + 0x20) != 0xff; m += 0x100) {
        if (draw_lh(m + 0xa6) != kSplashClass || draw_lbu(m + 0x20) >= 0x80) continue;  // (another class; a free slot)
        Splash p{draw_lwc1(m + 0x10), draw_lwc1(m + 0x14), draw_lbu(m + 0x23), false};
        const auto was = S.splashes.find(m);  // (the same slot may hold the next splash)
        const bool seen = was != S.splashes.end() && was->second.x == p.x && was->second.y == p.y && p.left <= was->second.left;
        const float z = draw_lwc1(m + 0x18), dx = p.x - hx, dy = p.y - hy;
        p.hero = seen ? was->second.hero : dx * dx + dy * dy < kHeroSplash * kHeroSplash;
        now[m] = p;
        float level = 0.0f;
        if (!seen && !p.hero && S.water.level(p.x, p.y, z, 1.5f, &level)) S.waves.drop(p.x, p.y, kSplashRadius, kSplashHeight);
    }
    S.splashes.swap(now);
}

// orig: (host) the frame's drawn mobys near the water: each an upright capsule inside its class's bounding sphere (which is wide: it
// holds the arms and what the hands carry), the sea's own classes and the large ones left out
void move_bodies(Waves& S) {
    static std::vector<MobySphere> mobys;
    mrp_moby_drawn_spheres(mobys);
    // (the hero is always a body, drawn or not: in a fall he was missing from the drawn mobys for some frames just as he met the water,
    // and in first person he is never there. Then where the game has him, his sphere as when he was last drawn)
    const uint32_t hero = hero_view().moby;
    const float at[3] = {draw_lwc1(hero_view().pos.ee_addr()), draw_lwc1(hero_view().pos.y.ee_addr()), draw_lwc1(hero_view().pos.z.ee_addr())};
    bool drawn = false;
    for (const MobySphere& b : mobys) {
        if (b.moby != hero || !(b.radius > 0.05f) || b.radius > kBiggest) continue;
        drawn = true;
        S.hero_radius = b.radius;
        for (int k = 0; k < 3; ++k) S.hero_off[k] = std::clamp(b.centre[k] - at[k], -2.0f, 2.0f);
        break;
    }
    if (!drawn && hero != 0 && S.hero_radius > 0.0f) {
        MobySphere b;
        b.moby = hero;
        b.class_id = 0;
        b.radius = S.hero_radius;
        for (int k = 0; k < 3; ++k) b.centre[k] = at[k] + S.hero_off[k];
        mobys.push_back(b);
    }
    S.moving = 0;
    S.bodies.begin();
    for (const MobySphere& b : mobys) {
        if (b.class_id == kSplashClass) {  // (its ring is made: splashes. Ratchet's is a body, part of how his dive looks)
            const auto it = S.splashes.find(b.moby);
            if (it != S.splashes.end() && !it->second.hero) continue;
        }
        if (!(b.radius > 0.05f) || b.radius > kBiggest || !std::isfinite(b.centre[0] + b.centre[1] + b.centre[2])) continue;
        if (!on_grid(S.waves, b.centre[0], b.centre[1], b.radius)) continue;
        if (S.seas.count(static_cast<uint32_t>(static_cast<uint16_t>(b.class_id))) != 0) continue;
        rac::water::Body q;
        q.x = b.centre[0];
        q.y = b.centre[1];
        q.radius = std::clamp(0.45f * b.radius, 0.05f, 1.2f);
        const float half = std::max(0.8f * b.radius - q.radius, 0.0f);
        q.z0 = b.centre[2] - half;
        q.z1 = b.centre[2] + half;
        // (the hero one body whatever he is drawn as)
        const uint64_t key = b.moby == hero ? ~0ull : static_cast<uint64_t>(b.moby) << 16 | static_cast<uint16_t>(b.class_id);
        float level = 0.0f;
        if (S.water.level(q.x, q.y, b.centre[2], b.radius + 4.0f, &level)) {
            S.bodies.move(S.waves, key, q, level);
            ++S.moving;
        } else {
            S.bodies.dry(key, q);
        }
    }
    S.bodies.end();
}

// orig: (host) an explosion: the game gives it a point light of its own (explosion_effect: a radius of 5 and more, a shot's flash is
// smaller). A new one near the water pushes it down, the more the nearer
void explosions(Waves& S) {
    for (uint32_t i = 0; i < 8; ++i) {
        const uint32_t rec = OV(0x001802c0u) + i * 0x20, id = draw_lwu(OV(0x001804c0u) + i * 0x30 + 0x10);
        const bool fresh = id != 0 && id != S.light[i];
        S.light[i] = id;
        if (!fresh) continue;
        const float x = draw_lwc1(rec + 0x10), y = draw_lwc1(rec + 0x14), z = draw_lwc1(rec + 0x18), r = draw_lwc1(rec + 0x1c);
        float level = 0.0f;
        if (!(r >= 4.0f) || r > 60.0f || !S.water.level(x, y, z, 0.4f * r, &level)) continue;
        const float k = 1.0f - std::fabs(z - level) / (0.4f * r);
        S.waves.drop(x, y, std::clamp(0.2f * r, 0.8f, 2.5f), -0.35f * k);
    }
}

// orig: (host) the heights and the foam sent to the GPU
void send(Waves& S) {
    const int n = S.waves.size();
    static std::vector<float> texels;
    S.waves.texels(texels);
    if (vk::is_active()) {
        if (S.vk_img.image == VK_NULL_HANDLE) {
            if (!vk::create_image(static_cast<uint32_t>(n), static_cast<uint32_t>(n), VK_FORMAT_R32G32_SFLOAT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                  VK_IMAGE_ASPECT_COLOR_BIT, S.vk_img))
                return;
            vk::register_shutdown_callback([] {
                if (state() == nullptr) return;
                vk::destroy_image_now(state()->vk_img);
                state()->vk_img = vk::GpuImage{};
                state()->fresh = true;
            });
        }
        vk::upload_image_2d(S.vk_img, texels.data(), texels.size() * sizeof(float));
        return;
    }
    GLint active = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    glActiveTexture(GL_TEXTURE0 + kWavesUnit);  // (its own: it stays bound there)
    if (S.gl_tex == 0) {
        glGenTextures(1, &S.gl_tex);
        rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &S.gl_tex, "Reactive water: heights");
        glBindTexture(GL_TEXTURE_2D, S.gl_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RG32F, n, n, 0, GL_RG, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, S.gl_tex);
    GLint align = 0, row = 0, pbo = 0;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH, &row);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &pbo);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, n, n, GL_RG, GL_FLOAT, texels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, align);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, row);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(pbo));
    glActiveTexture(static_cast<GLenum>(active));
}
}  // namespace

// orig: (host) see mrp_waves.h
void mrp_waves_frame(uint64_t game_frame) {
    Waves*& s = state();
    if (!active()) {
        if (s != nullptr && s->on) mrp_waves_level_reset();
        return;
    }
    if (s == nullptr) s = new Waves;  // (kept to the end: the renderers' threads may ask)
    Waves& S = *s;
    if (game_frame != S.frame) {
        const auto t0 = std::chrono::steady_clock::now();
        const glm::vec3 c = middle();
        S.waves.centre(c.x, c.y);
        {
            const std::lock_guard<std::mutex> lg(S.m);
            // (none noted: the camera looks away from the sea; it is where it was)
            if (S.noted.size() != 0) std::swap(S.water, S.noted);
            S.noted.clear();
            const float half = 0.5f * static_cast<float>(S.waves.size()) * S.waves.cell() + 2.0f;
            S.lo[0] = c.x - half, S.lo[1] = c.y - half, S.hi[0] = c.x + half, S.hi[1] = c.y + half;
            S.on = true;
            splashes(S);
            move_bodies(S);
        }
        explosions(S);
        const bool was = !S.waves.quiet();
        // (one step a game frame; frames the drawing skipped caught up with, a few at most)
        const uint64_t behind = S.frame < game_frame ? game_frame - S.frame : 1;
        for (uint64_t k = std::min<uint64_t>(behind, 4); k > 0; --k) S.waves.step();
        S.frame = game_frame;
        S.fresh |= was || !S.waves.quiet();
        S.cpu_ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    if (S.fresh && !S.waves.quiet()) send(S), S.fresh = false;
}

// orig: (host) see mrp_waves.h
void mrp_waves_uniforms(float box[4], float look[4]) {
    std::fill(box, box + 4, 0.0f);
    std::fill(look, look + 4, 0.0f);
    if (!active()) return;
    look[0] = kBend;
    look[1] = kBendDepth;
    look[2] = kFlatHide;
    look[3] = 0.01f * static_cast<float>(g_reactive_water_strength);
    const Waves* s = state();
    if (s == nullptr || (vk::is_active() ? mrp_waves_vk() == nullptr : s->gl_tex == 0)) return;
    const auto b = s->waves.box(kStrength);
    std::copy(b.begin(), b.end(), box);
}

// orig: (host) see mrp_waves.h
const vk::GpuImage* mrp_waves_vk() {
    const Waves* s = state();
    return s != nullptr && s->vk_img.image != VK_NULL_HANDLE && s->vk_img.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ? &s->vk_img : nullptr;
}

// orig: (host) see mrp_waves.h
bool mrp_waves_wants_water() { return active() && state() != nullptr; }

// orig: (host) see mrp_waves.h
void mrp_waves_note_water(uint32_t o_class, const float* xyz, size_t triangles) {
    Waves* s = state();
    if (s == nullptr) return;
    const std::lock_guard<std::mutex> lg(s->m);
    if (!s->on) return;
    s->seas.insert(o_class);
    for (size_t t = 0; t < triangles && s->noted.size() < kMostTriangles; ++t) {
        const float *a = xyz + 9 * t, *b = a + 3, *c = a + 6;
        bool near = true;
        for (int k = 0; k < 2; ++k) near = near && std::min({a[k], b[k], c[k]}) <= s->hi[k] && std::max({a[k], b[k], c[k]}) >= s->lo[k];
        if (near) s->noted.triangle(a, b, c);
    }
}

// orig: (host) see mrp_waves.h
void mrp_waves_level_reset() {
    Waves* s = state();
    if (s == nullptr) return;
    const std::lock_guard<std::mutex> lg(s->m);
    s->noted.clear();
    s->seas.clear();
    s->water.clear();
    s->waves.reset();
    s->bodies.clear();
    s->splashes.clear();
    s->hero_radius = 0.0f;
    s->on = false;
    s->frame = ~0ull;
}

// orig: (host) see mrp_waves.h
void mrp_waves_stats(int* bodies, int* triangles, float* cpu_ms) {
    const Waves* s = active() ? state() : nullptr;
    *bodies = s != nullptr ? s->moving : 0;
    *triangles = s != nullptr ? static_cast<int>(s->water.size()) : 0;
    *cpu_ms = s != nullptr ? s->cpu_ms : 0.0f;
}

}  // namespace rac1
