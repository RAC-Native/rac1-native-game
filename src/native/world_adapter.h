#pragma once
// src/native/world_adapter.h: RAC1's level as the engine's native world renderer takes it (engine: rac/facade/scene.h,
// rac/scene/world_renderer.h, docs/native-engine.md), beside the renderer the game has. Off unless asked.
//
// RAC1_NATIVE_WORLD=check with RAC1_NATIVE_WORLD_AT=f1,f2,..: at those game frames the level's terrain, ties and shrubs are drawn
// twice into pictures of their own, by the game's world renderer (without the sky) and by the engine's, from the same camera:
// native_world_<f>_game.ppm, native_world_<f>_engine.ppm and a line with how far apart they are; the mobys too, alone, into
// native_mobys_<f>_*.ppm (rac/scene/object_renderer.h). Nothing is drawn into the game's frame and nothing of the game's state is written. Vulkan only.
#include <formats/moby_mrp.h>
#include <formats/world_mrp.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace rac1::native_world {

extern uint64_t g_frame;  // the game frame the host is capturing (src/host/orig_main.cpp)
extern bool g_hurried;    // (the Wii U) the frame waits for the game's own thread, which reads the level for this: what it looks at by turns, less a frame

// orig: (host) whether this game frame is one to check
bool wanted();
// orig: (host) the level and the frame's tables read from the game's memory; on the host's thread while the game's state is frozen
void capture(const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level);
// orig: (host) a capture waits for its check
bool captured();
// orig: (host) inside the frame's drawing: `game_draw` draws the game's world into the target in force, a picture of `w` x `h`;
// `view_proj`: its world to clip (column by column); `fog_colour`: FOGCOL
void check(int w, int h, const float view_proj[16], uint32_t fog_colour, const std::function<void()>& game_draw);


// ---- RAC1_NATIVE_WORLD=draw: the engine draws the world in the game's frame, the game its sky ----
bool drawing();
// orig: (host) each game frame, on the host's thread while the game's state is frozen: the level read when it changed, else its colours,
// wind and fog
#if defined(__WIIU__)
// (`notes`: the terrain's, ties' and shrubs' places the game lit again since the last frame, their colours in memory changed; null: all may be)
void update(const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level, const std::vector<uint32_t>* const (&notes)[3]);
#else
void update(const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level);
#endif
// orig: (host) before ready() and draw(): whether the game's renderer keeps the world's colours as they were (a light lit per pixel is not to
// be in them too); the engine's are kept in the same frames
void keep_colours(bool keep);
// orig: (host) testing: how many of the game's own (`game`: those at an address) are not the engine's
void compare_colours(const std::function<const uint32_t*(uint32_t at, uint32_t n)>& game);
// orig: (host) whether the world of this frame is the engine's to draw (its buffers made if they are not: the GPU waited for)
bool ready();
// orig: (host) whether draw() of this frame draws the sky too (its buffers made if they are not): the game's is not to be drawn
bool sky_ready();
// orig: (host) after update(): the engine has all it draws this frame's world and sky with, made for a frame before: the game's own scene
// need not be built
bool whole();
// orig: (host) the world into the target in force, after the game's sky or with its own. False: not drawn, the game's to draw
bool draw(int x, int y, int w, int h, const float view_proj[16], uint32_t fog_colour);
#if defined(__WIIU__)
// (the Wii U: ports/wiiu/game/wiiu_native_world.cpp, world_adapter_wiiu.inc) the game's GX2 drawing the engine's world joins, in the
// game's context state: its colour (const GX2ColorBuffer*) and depth (GX2DepthBuffer*) buffers
struct GameTarget {
    const void* colour = nullptr;
    void* depth = nullptr;
    void (*after)(void* user) = nullptr;  // called with `user` after the engine's draws: the states the game's drawing expects, put back
    void* user = nullptr;
    void (*restore)() = nullptr;          // the game's context state set again (after the engine's uploads)
    void (*sky)() = nullptr;              // draws the game's sky of the frame, once; null: already drawn
    void (*mark)(int part) = nullptr;     // testing: a time taken after what covers (0) and after the rest (1)
    void (*room)() = nullptr;             // before a level's load: what the game's own renderer holds of it on the GPU let go
};
// A frame: begin_gx2() first (the drawing's thread, no other of these running); update(), then prepare_gx2() (the head's: the second while
// the game goes on); draw_gx2() (the drawing's).
// orig: (host) what is left of the last level let go before another's load, or one whose tables became others; the device made if it is not
void begin_gx2(bool new_level);
// orig: (host) after update(): the engine has this frame's level and will draw it, so the game's scene of it need not be built
bool loaded_gx2();
// orig: (host) after update(): it has read this frame's level, and the frame's draw_gx2() will load and draw it (a level's first frame)
bool to_load_gx2();
// orig: (host) before a level's load: its worlds are the engine's to draw, as far as can be told before one is read
bool draws_gx2();
// orig: (host) on the thread that has read a level's files, the level before still played: what its world has from them alone, made (meshes, texels, the GPU's
// buffers). Null: not made, its first frame does all of it. `world` and `textures` stay where they are until give_ahead()
std::shared_ptr<void> ahead(const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level);
// orig: (host) `world`'s level is loaded: the next update() of it takes what ahead() made; null: nothing was
void give_ahead(std::shared_ptr<void> made);
// orig: (host) what the view sees worked out; `seen`: of each kind (terrain, ties, shrubs), the places of what is drawn, for the game's marks
bool prepare_gx2(const float view_proj[16], uint32_t fog_colour, std::vector<uint32_t> (*seen)[3]);
// orig: (host) the world into the game's drawing `t`. False: not drawn, the game's to draw (its sky too, if t.sky was not called)
bool draw_gx2(const GameTarget& t, int x, int y, int w, int h, const float view_proj[16], uint32_t fog_colour);
// orig: (host) after a draw_gx2() that did not draw what loaded_gx2() said it would: the level is the game's from here on, its memory let go
void give_up_gx2();
#endif

// ---- the enhanced lighting's sun (src/game/render/mrp_lighting.h; rac/facade/scene.h's SunLight) ----
struct Sun {
    float to_sun[3], to_key[3];  // unit: to our sun; to the game's key light
    float key[4];                // its colour (1: the surface's own), what it takes from the faces turned away
    float weight, strength;
    float sky[3], clock;         // what the materials mirror; the seconds those that move go by
    struct Cascade {
        float to_map[16], texel, part;
        int res;  // its side in texels
    } cascades[3];
    int cascade_count;
    void (*cast)(int cascade, bool mobys);  // draws the game's casters into a cascade's map as the target in force; null: not all of them are made
    float cut;                              // along to_sun: nothing past it casts
    struct Point {  // rac/facade/scene.h's PointLight
        float at[3], radius, colour[3], down, aim[3], cone;
        bool on_objects;
    };
    const Point* points;  // until the next set_sun
    int point_count;
    const void* map;  // the cascades' rac::vk::GpuImage, kept by its owner, whose layout it follows
};
// orig: (host) before the frame's world is drawn or checked; null: the original's lighting
void set_sun(const Sun* sun);
// What a texture is under it: shining by itself (a strength and the brightness it starts from), of a material (rac/facade/scene.h's)
struct Shine {
    float strength = 0, from = 0;
    int material = 0;
    float p[3] = {};
    bool operator==(const Shine&) const = default;
};
// orig: (host) after set_sun: the world's. `slots`: by table (tfrag, tie, shrub) and texture, its slot in `shines` (0 none), which has
// 256; null: none
void set_glows(const std::vector<uint8_t>* slots, const Shine* shines);
// orig: (host) whether the engine draws the world and the mobys of this frame lit by it: RAC1_NATIVE_LIGHTING=1. Testing:
// the grass, the reflections and a point light's own shadows are not the engine's yet: a frame with them is the game's
bool lights();

// ---- the effects (src/native/effect_reader.h): the particles, the quads (glows, beams, decals), the sparkles ----
// Drawn with the world (RAC1_NATIVE_WORLD=draw). RAC1_NATIVE_EFFECTS=0: the game draws them; =check: it does, and what the engine would draw is compared corner by corner
enum class EffectKind : uint8_t { Particles, Quads };  // (Quads: the sparkles too)
struct EffectRange {  // of the frame's effects, in the engine's list
    uint32_t first = 0, count = 0;
};
// orig: (host) the game's thread: a frame's effects begin; how many quads the pass running now has asked for
void effects_frame_begin();
uint32_t effects_noted();
// orig: (host) the passes' quads [from, to) as they were noted (Particles: all of them), the game's own or (`widened`) those for a wider
// view. False: the game's to draw
bool effects_range(bool widened, EffectKind kind, uint32_t from, uint32_t to, EffectRange& out);
// orig: (host) into the target in force, over what is there. False: not drawn
bool draw_effects(const EffectRange& range, int x, int y, int w, int h);
// a triangle or a line as the game's renderer has it
struct EffectPrim {
    int corners = 3;
    float at[3][3];   // in the world
    float uv[3][2];
    uint8_t rgba[3][4];
    uint32_t alpha = 0, test = 0, prim = 0, clamp = 0;  // the GS's registers (ALPHA's, CLAMP's, TEST's low bits)
    uint8_t fog = 0;
    bool writes_z = false;
    const std::vector<uint32_t>* texels = nullptr;  // (alpha 0x80 = 1)
};
// orig: (host) whether the engine will have all of this frame's particles when they are drawn, as far as their records and textures say
bool particles_certain();
bool checking_effects();       // (=check, this frame)
bool effects_are_the_games();  // (=check)
void check_effects(EffectKind kind, const EffectRange& range, const std::vector<EffectPrim>& prims);

// ---- the interface: the HUD, the menus, the text (mrp_2d.cpp finds them in the frame's lists) ----
// RAC1_NATIVE_UI=1: the engine draws what it can of them
struct UiPoint {
    float at[2];  // on the game's frame
    float uv[2];
    float cell[4];  // (the first more than the third: none)
    uint32_t rgba;  // 0x80 = 1
    float depth;    // the window's, nearer is less (UiRun::tests_depth)
    float over;     // one over its distance, its triangle's first 1
};
struct UiRun {  // triangles of one state
    uint32_t first = 0, count = 0;  // points
    int scissor[4] = {0, 0, 0, 0};  // the target's columns and rows: x, y, w, h (its first row is the picture's lowest)
    float narrow = 1;               // the frame's width in the window's, about its middle
    bool blends = false;
    uint32_t alpha = 0;             // ALPHA's low byte
    float opacity = -1;             // ALPHA's constant, where it goes by that (1 = all of it)
    float cut = 0, depth_cut = 0;   // (depth_cut: the colour wherever `cut` lets it, the depth only here)
    bool tests_depth = false, writes_depth = false, nearer_alone = false;
    bool texture_alpha = true, plain = false;  // (plain: the texture's colour as it is)
    bool linear = false, repeat_u = false, repeat_v = false;
    uint64_t texture = 0;           // the game's number for the texels
    uint32_t w = 0, h = 0;
    const std::vector<uint32_t>* texels = nullptr;
    const void* panel = nullptr;    // in the texels' place: the VkImage of a picture the interface was drawn into (RGBA8, w x h, to be sampled)
};
bool ui_wanted();
// orig: (host) runs of the game's `fb_w` x `fb_h` frame into the target in force, over the window's x, y, w, h. False: not drawn.
// `panel`: the target is one of the interface's own pictures, its first row the highest; its alpha is left as it is
bool draw_ui(const std::vector<UiPoint>& points, const std::vector<UiRun>& runs, float fb_w, float fb_h, int x, int y, int w, int h, bool panel = false);
// orig: (host) images UiRun::panel named are about to be destroyed
void ui_panels_gone();
// orig: (host) a run left to the game's renderer: named once, counted
void ui_refused(const char* why, uint64_t triangles);
void ui_report();

// ---- the surfaces: what else the game draws as triangles in the world (VU1 program 7's seas, lava, sand and glows; the primitive lists) ----
// Drawn with the world (RAC1_NATIVE_WORLD=draw). RAC1_NATIVE_SURFACES=0: the game draws them
struct SurfacePoint {
    float at[3];
    float uv[2];
    uint8_t rgba[4];
    float fog;  // (0..255: what it leaves)
};
struct SurfaceRun {  // triangles of one state
    uint32_t first = 0, count = 0;  // points
    uint32_t flags = 0;             // as the game's renderer packs the GS's state (mrp_fx.cpp key_and_flags)
    uint32_t fog_colour = 0;
    float fog_least = 0, fog_most = 255;
    uint64_t alpha = 0;             // (ALPHA, when it is neither 0x44 nor 0x48)
    bool tests_depth = true, writes_depth = false;
    const std::vector<uint32_t>* texels = nullptr;                       // (alpha 0x80 = 1) kept until the call returns
    uint32_t w = 0, h = 0;
    uint64_t texture = 0;  // a number for them
};
bool surfaces_wanted();
// orig: (host) surfaces given to the engine for this frame. False: the game's to draw (the engine lacks such a state, or has no world now)
bool add_surfaces(const std::vector<SurfacePoint>& points, const std::vector<SurfaceRun>& runs, EffectRange& out);
bool draw_surfaces(const EffectRange& range, int x, int y, int w, int h);

// ---- the mobys, as the game's renderer has them when it draws them (src/game/render/mrp_moby_renderer.cpp fills it) ----
struct MobyVertex {
    float pos[3];
    float normal[3];
    float u, v;
    uint32_t rgba;
    uint8_t joint[3], joints;  // how many of them (0: no matrix found, not drawn)
    float weight[3];
};
struct MobyRun {  // triangles of one texture
    uint32_t first_index = 0, count = 0;
    int texture = -1;  // the game's level texture; -1: none (white)
    bool repeat_u = false, repeat_v = false, linear = true;
    bool texture_alpha = true;  // (TCC)
    bool tinted = false;
    Shine shine;
    uint32_t function = 0;      // (TFX: 0 modulate)
    uint32_t levels = 4;        // how many of the texture's mips are its own (MXL + 1)
};
struct Moby {
    uint32_t moby = 0;          // its address
    int o_class = 0;
    const void* model = nullptr;  // the same for two of the same class
    float world[16];            // column by column
    uint32_t joint_first = 0, joint_count = 0;
    float light[8][4];          // the skinning record's rows (+0x40)
    float sub[4];               // the tinted parts' colour
    float centre[3], radius = 0;
    uint64_t alpha = 0, test = 0;
    bool deferred = false;        // drawn after the drop shadows (it casts one, and is not under it)
    bool unseen = false;          // out of the view, as it was last drawn: it only casts
    std::vector<MobyRun> runs;
};
struct Mobys {
    std::function<void(std::vector<MobyVertex>&)> read_vertices;  // all of the game's, when a model not seen yet needs them
    uint64_t epoch = 0;            // another: the models, vertices and textures are not what they were
    const std::vector<uint32_t>* indices = nullptr;
    const std::vector<mrp::Texture>* textures = nullptr;
    std::vector<float> joints;  // 4 rows of 4 each
    std::vector<Moby> mobys;
};
// orig: (host) inside the frame's drawing, after the world's check of the same frame (its camera and fog): the mobys alone
void check_mobys(const Mobys& mobys, int w, int h, const std::function<void()>& game_draw);

// orig: (host) RAC1_NATIVE_WORLD=draw, after draw() of the same frame: the mobys that are drawn before the drop shadows. False: not
// drawn, all of them the game's to draw
// `mark`: their pixels in the stencil's bit 0, for the ambient occlusion (the rendering in force has a stencil)
bool draw_mobys(const Mobys& mobys, int x, int y, int w, int h, bool mark = false);

// What the water mirrors (Water Reflections), drawn by the engine: into the target in force, cleared to nothing; its alpha what was drawn.
// The mobys' colours and the world's are the game's, without the enhanced lighting, as its own reflections are
struct Mirror {
    float view_proj[16];     // the world to the whole target, a mirrored view or a cube's face
    float above = 0;         // nothing below this height
    int w = 0, h = 0;        // the target
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // the part of it that is drawn
    bool world = true, sky = true;
    bool all_zones = false;  // not only what the frame's camera sees of the level
    const Mobys* mobys = nullptr;
};
bool mirrors_wanted();  // (RAC1_NATIVE_MIRRORS=0: the game's, whose scene is built then)
bool mirrors();         // after draw() of the same frame: it can
bool draw_mirror(const Mirror& mirror);  // False: not drawn, the game's to draw

// orig: (host) the sun's maps, in the lighting's shadow pass (RAC1_NATIVE_CAST=1 beside RAC1_NATIVE_LIGHTING=1; off by default). begin:
// once a frame, before the first map and outside any target, after keep_colours(); false: the game casts this frame. The others draw
// into the target in force, a cascade's map: what is past `cut` along the sun does not cast. `scissor`: x0 y0 x1 y1; `around`: a
// sphere, only the mobys that reach into it; `within`: the same, how far from the camera a moby casts
bool lights_wanted();  // (RAC1_NATIVE_LIGHTING=1, whatever this frame has)
bool casting_wanted();
bool begin_casting(const Mobys& mobys, const float view_proj[16], uint32_t fog_colour);
bool cast_world(const Sun::Cascade& k, float cut);
bool cast_mobys(const Sun::Cascade& k, float cut, const int* scissor, const float* around, const float* within);
// orig: (host) after draw_mobys(), over what it drew: the frame's drop shadows. False: not drawn, the game's to draw
bool draw_shadows();
// orig: (host) the others, after the shadows; false: nothing drawn now, the rendering as it was
bool draw_deferred_mobys(bool mark = false);

// ---- the models the interface draws into its pictures (RAC1_NATIVE_UI=1) ----
struct PanelMoby {            // as the VU1 program has them: p = rows * (posed x, y, z, 1), on the picture p.xyz * (proj / p.w) + offset
    Moby moby;                // (its `world` is not used: lights and normals in the posed model's space)
    float rows[16];           // a row for x, y, z and the constant
    float proj = 0, offset[4] = {}, fog_min = 0;
};
struct PanelMobys {
    Mobys all;                // (its `mobys` empty)
    std::vector<PanelMoby> mobys;  // of this frame, whatever picture they are for
};
struct PanelPlace {
    float w = 0, h = 0, x0 = 0, y0 = 0;  // the picture in the GS's pixels, its XYOFFSET in them
    float depth_a = 0, depth_b = 0;      // the depth buffer's value from the GS's Z
    uint32_t fog_colour = 0;
    int scale = 1;                       // its pixels for one of the GS's
};
// orig: (host) one of them into the target in force; `read` fills the frame's when the first is drawn. False: the game's to draw
bool draw_panel_moby(uint32_t moby, const PanelPlace& at, const std::function<void(PanelMobys&)>& read);

// The engine's device and renderers gone, before the window's Vulkan device
void shutdown();

}  // namespace rac1::native_world
