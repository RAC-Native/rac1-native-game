// rac/scene/world_renderer.cpp: see world_renderer.h.
// (The console's form of the engine's file, v0.1.33's: load() takes the buffers that were made before it, ../../../game/wiiu_world_ready.h. All the rest
// is the engine's)
#include "../../../game/wiiu_world_ready.h"

#include <rac/scene/cast.h>
#include <rac/scene/light.h>
#include <rac/scene/view_push.h>
#include <rac/scene/world_renderer.h>
#include <rac/scene/world_still.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <utility>
#include <vector>

namespace rac::scene {
namespace {

// The Wii U's separate shader table uses vertex attributes, not the storage-buffer shaders.
#if defined(__WIIU__)
constexpr bool kPullIndices = false;
#else
constexpr bool kPullIndices = true;
#endif

struct Seen {  // world.vert's
    std::uint32_t instance, colours;
    float morph;
    std::uint32_t alpha_clear;
    float sway_x, sway_y;
};
// The lean of a thing the wind moves, `d2` the square of its distance from the eye. The phase's multipliers are the original's
void sway_of(const Wind& w, const WorldClass& c, std::uint32_t phase, float d2, float& x, float& y) {
    x = y = 0;
    if (c.sway == 0 || d2 >= w.reach * w.reach) return;
    constexpr float kTurn = 6.2831853f / 256.0f;
    const auto angle = [&](std::uint32_t of, float speed) {  // (over two turns, which is where the halves close too)
        return std::fmod(static_cast<float>(of * phase & 511u) + std::fmod(w.time, 512.0f) * speed, 512.0f) * kTurn;
    };
    const float a = angle(67, 1), b = angle(123, c.sway > 1 ? 2.0f : 1.0f);
    const float gust = w.lean * (1.0f - w.gusts + w.gusts * std::sin(a) * std::sin(0.5f * a));
    const float much = (1.0f - d2 / (w.reach * w.reach)) * (c.sway > 1 ? 1.0f : w.stiff);
    x = (std::cos(b) * w.flutter + gust * w.gust_x) * much;
    y = (std::sin(0.5f * b) * w.flutter + gust * w.gust_y) * much;
}
std::uint32_t unorm16(float v) { return static_cast<std::uint32_t>(std::clamp(v, 0.0f, 1.0f) * 65535.0f + 0.5f); }

}  // namespace

struct WorldRenderer::Impl {
    gpu::Device& dev;
    gpu::ShaderId first;
    int slots;
    gpu::Buffer *vertices = nullptr, *terrain = nullptr, *indices = nullptr, *stand_ins = nullptr;
    gpu::Buffer *shine_vertices = nullptr, *shine_indices = nullptr;
    gpu::Buffer *still_vertices = nullptr, *still_indices = nullptr;
    std::vector<IndexRange> still_ranges;
    gpu::Buffer* step_indices[2] = {};  // the plainer shapes', the second in the small vertices
    std::vector<IndexRange> step_ranges[2];
    struct Slot {
        gpu::Buffer *colours = nullptr, *places = nullptr, *seen = nullptr;
        std::vector<gpu::Buffer*> old;  // outgrown this frame: the draws already recorded still read them
        std::vector<std::pair<std::uint32_t, std::uint32_t>> stale;  // the colours this slot's copy lacks
        std::vector<std::uint32_t> stale_places;
    };
    std::vector<Slot> slot;
    int now = 0;
    std::size_t used = 0;
    std::vector<std::uint32_t> colours;
    WorldLevel level;
    std::vector<Placement> places;  // the level's, and where the game moved some of them since
    std::vector<Vec3> middles;      // their bounds'
    std::vector<Range> ranges;
    bool adds = false;  // (a range of Surface::Add)
    std::vector<Mesh> meshes;
    std::vector<Texture> textures;
    std::vector<ShineRange> shine_ranges;
    std::vector<Mesh> shines;
    Wind wind;
    SunLight sun;
    gpu::ShaderId lit = 0, cut = 0, shine = 0, still = 0;
    const gpu::Image* cascades = nullptr;
    std::vector<PointLight> points;
    std::vector<Glow> glows;
    std::vector<std::uint32_t> range_glows;
    FrameData memory;  // (the views' point lights, the glows)
    float cutout = 0;
    Stats stats;

    Impl(gpu::Device& d, gpu::ShaderId f, int n) : dev(d), first(f), slots(n), slot(static_cast<std::size_t>(n)), memory(d, n) {}
    void drop(gpu::Buffer*& b) {
        if (b != nullptr) dev.destroy(b);
        b = nullptr;
    }
    void clear() {
        dev.wait_idle();
        drop(vertices), drop(terrain), drop(indices), drop(stand_ins), drop(shine_vertices), drop(shine_indices);
        drop(still_vertices), drop(still_indices), still_ranges.clear();
        for (int i = 0; i < 2; ++i) drop(step_indices[i]), step_ranges[i].clear();
        for (Slot& s : slot) {
            drop(s.colours), drop(s.places), drop(s.seen);
            for (gpu::Buffer*& b : s.old) drop(b);
            s.old.clear();
            s.stale.clear(), s.stale_places.clear();
        }
    }
    template <class T>
    gpu::Buffer* make(gpu::BufferKind kind, std::span<const T> data) {
        gpu::Buffer* b = dev.make_buffer(kind, std::max<std::size_t>(data.size_bytes(), 16));
        if (b != nullptr && !data.empty()) std::memcpy(b->ptr, data.data(), data.size_bytes()), dev.wrote(b, 0, data.size_bytes());
        return b;
    }
    // NEAR addresses whole triangles with the first vertex number. Align just the ranges starting partway through a triple.
    template <class R>
    gpu::Buffer* index_buffer(std::span<const std::uint32_t> indices, std::vector<R>& ranges) {
        std::vector<std::uint32_t> packed;
        for (R& a : ranges) {
            if (std::size_t{a.first_index} + a.index_count > indices.size()) return nullptr;
            if (!kPullIndices || a.first_index % 3 == 0) continue;
            if (packed.empty()) packed.assign(indices.begin(), indices.end());
            while (packed.size() % 3 != 0) packed.push_back(0);
            const auto part = indices.subspan(a.first_index, a.index_count);
            a.first_index = static_cast<std::uint32_t>(packed.size());
            packed.insert(packed.end(), part.begin(), part.end());
        }
        return make(gpu::BufferKind::Index, packed.empty() ? indices : std::span<const std::uint32_t>(packed));
    }
    // Room for `n` more in the slot's list; what the frame already wrote stays where its draws read it
    bool room(std::size_t n) {
        Slot& s = slot[static_cast<std::size_t>(now)];
        if (s.seen != nullptr && (used + n) * sizeof(Seen) <= s.seen->size) return true;
        const std::size_t want = std::max<std::size_t>(std::max<std::size_t>(n, 4096), s.seen != nullptr ? 2 * s.seen->size / sizeof(Seen) : 0);
        gpu::Buffer* b = dev.make_buffer(gpu::BufferKind::Storage, want * sizeof(Seen));
        if (b == nullptr) return false;
        if (s.seen != nullptr) s.old.push_back(s.seen);
        s.seen = b;
        used = 0;
        return true;
    }
};

WorldRenderer::WorldRenderer(gpu::Device& device, gpu::ShaderId first, int slots) : p_(std::make_unique<Impl>(device, first, slots)) {}
WorldRenderer::~WorldRenderer() { p_->clear(); }
const WorldRenderer::Stats& WorldRenderer::stats() const { return p_->stats; }

ReadyBuffers* g_ready_buffers = nullptr;

bool WorldRenderer::load(const WorldLevel& level, const WorldMeshes& m, std::string& error) {
    Impl& r = *p_;
    ReadyBuffers* const ready = std::exchange(g_ready_buffers, nullptr);
    r.clear();
    r.level = level;
    r.colours.assign(m.colours.begin(), m.colours.end());
    r.ranges.assign(m.ranges.begin(), m.ranges.end());
    r.adds = std::any_of(r.ranges.begin(), r.ranges.end(), [](const Range& a) { return a.surface == Surface::Add; });
    r.meshes.assign(m.meshes.begin(), m.meshes.end());
    r.textures.assign(m.textures.begin(), m.textures.end());
    if (ready != nullptr) {
        static_assert(!kPullIndices);  // (its indices are the level's as they are)
        r.vertices = std::exchange(ready->vertices, nullptr);
        r.terrain = std::exchange(ready->terrain, nullptr);
        r.indices = std::exchange(ready->indices, nullptr);
    } else {
        r.vertices = r.make(gpu::BufferKind::Storage, m.vertices);
        r.terrain = r.make(gpu::BufferKind::Storage, m.terrain);
        r.indices = r.index_buffer(m.indices, r.ranges);
    }
    static_assert(sizeof(Placement) == 48);  // (world.vert's Place)
    r.places.assign(level.placements.begin(), level.placements.end());
    r.places.resize(level.instances.size());
    r.middles.clear();
    for (const WorldInstance& in : level.instances) r.middles.push_back(in.bounds.centre);
    static_assert(sizeof(StandIn) == 16);  // (world.vert's)
    std::vector<StandIn> pictures(m.stand_ins.begin(), m.stand_ins.end());
    if (!pictures.empty()) pictures.resize(level.instances.size());
    r.stand_ins = r.make(gpu::BufferKind::Storage, std::span<const StandIn>(pictures));
    r.cutout = m.cutout;
    r.shine_ranges.assign(m.shine_ranges.begin(), m.shine_ranges.end());
    r.shines.assign(m.shines.begin(), m.shines.end());
    if (!r.shines.empty()) {
        r.shine_vertices = r.make(gpu::BufferKind::Storage, m.shine_vertices);
        r.shine_indices = r.index_buffer(m.shine_indices, r.shine_ranges);
    }
    if (r.still != 0 && ready != nullptr && ready->still_vertices != nullptr && ready->still_indices != nullptr) {
        r.still_vertices = std::exchange(ready->still_vertices, nullptr);
        r.still_indices = std::exchange(ready->still_indices, nullptr);
        r.still_ranges = std::move(ready->still_ranges);
    } else if (r.still != 0) {
        StillMeshes still;
        still_meshes(level, m, still);
        r.still_vertices = r.make(gpu::BufferKind::Storage, std::span<const StillVertex>(still.vertices));
        r.still_indices = r.make(gpu::BufferKind::Index, std::span<const std::uint32_t>(still.indices));
        if (r.still_vertices != nullptr && r.still_indices != nullptr) {  // (no memory: drawn as ever)
            r.still_ranges = std::move(still.ranges);
            if (!still.step_indices.empty()) set_steps(r.make(gpu::BufferKind::Index, std::span<const std::uint32_t>(still.step_indices)), std::move(still.steps), true);
        }
    }
    if (r.still_ranges.empty() && !m.step_indices.empty()) set_steps(r.make(gpu::BufferKind::Index, m.step_indices), {m.step_ranges.begin(), m.step_ranges.end()}, false);
    bool ok = r.stand_ins != nullptr && r.vertices != nullptr && r.terrain != nullptr && r.indices != nullptr && (r.shines.empty() || (r.shine_vertices != nullptr && r.shine_indices != nullptr));
    for (Impl::Slot& s : r.slot) {
        s.colours = r.make(gpu::BufferKind::Storage, std::span<const std::uint32_t>(r.colours));
        s.places = r.make(gpu::BufferKind::Storage, std::span<const Placement>(r.places));
        ok &= s.colours != nullptr && s.places != nullptr;
    }
    if (!ok) {
        r.clear();
        error = "no memory for the level's buffers";
    }
    return ok;
}

void WorldRenderer::change(std::span<const Relit> relit, const Wind& wind, std::span<const Moved> moved) {
    Impl& r = *p_;
    r.wind = wind;
    for (const Relit& c : relit) {
        if (c.first >= r.colours.size()) continue;
        const std::size_t n = std::min(c.rgba.size(), r.colours.size() - c.first);
        std::copy_n(c.rgba.begin(), n, r.colours.begin() + c.first);
        for (Impl::Slot& s : r.slot) s.stale.emplace_back(c.first, static_cast<std::uint32_t>(n));
    }
    for (const Moved& m : moved) {
        if (m.instance >= r.places.size()) continue;
        r.places[m.instance] = m.at, r.middles[m.instance] = m.bounds.centre;
        for (Impl::Slot& s : r.slot) s.stale_places.push_back(m.instance);
    }
}

void WorldRenderer::begin_frame(int slot, std::span<const Relit> relit, const Wind& wind, std::span<const Moved> moved) {
    Impl& r = *p_;
    change(relit, wind, moved);
    r.sun = {};
    r.memory.begin(slot);
    r.now = slot;
    r.used = 0;
    r.stats = {};
    Impl::Slot& s = r.slot[static_cast<std::size_t>(slot)];
    for (gpu::Buffer*& b : s.old) r.drop(b);
    s.old.clear();
    if (s.colours != nullptr)
        for (const auto& [at, n] : s.stale)
            std::memcpy(s.colours->ptr + std::size_t{4} * at, r.colours.data() + at, std::size_t{4} * n), r.dev.wrote(s.colours, std::size_t{4} * at, std::size_t{4} * n);
    s.stale.clear();
    if (s.places != nullptr)
        for (const std::uint32_t i : s.stale_places)
            std::memcpy(s.places->ptr + sizeof(Placement) * i, &r.places[i], sizeof(Placement)), r.dev.wrote(s.places, sizeof(Placement) * i, sizeof(Placement));
    s.stale_places.clear();
}

void WorldRenderer::set_light(const SunLight& sun, gpu::ShaderId lit, const gpu::Image* cascades, std::span<const PointLight> points, std::span<const Glow> glows,
                              std::span<const std::uint32_t> range_glows) {
    p_->range_glows.assign(range_glows.begin(), range_glows.end());
    p_->glows.assign(glows.begin(), glows.end());
    p_->sun = sun, p_->lit = lit, p_->cascades = cascades;
    p_->points.clear();
    for (const PointLight& l : points)
        p_->points.push_back(l);
}

void WorldRenderer::set_cut(gpu::ShaderId cut) { p_->cut = cut; }
void WorldRenderer::set_shine(gpu::ShaderId shine) { p_->shine = shine; }
void WorldRenderer::set_still(gpu::ShaderId still) { p_->still = still; }
void WorldRenderer::set_steps(gpu::Buffer* indices, std::vector<IndexRange> ranges, bool still) {
    Impl& r = *p_;
    if (r.step_indices[still] != nullptr) r.dev.wait_idle();
    r.drop(r.step_indices[still]);
    r.step_ranges[still].clear();
    if (indices == nullptr) return;  // (no memory: each in its own shape)
    r.step_indices[still] = indices, r.step_ranges[still] = std::move(ranges);
}

namespace {
// What the GPU is told of each thing of `list`
void see(const WorldLevel& level, const std::vector<Placement>& places, const std::vector<Vec3>& middles, const Wind& wind, const View& view, const DrawList& list, Seen* out) {
    const ViewPush push = view_push(view);
    // a thing's fog is one, by the depth of its middle (a shrub's: of its place), as the original's; the terrain's is by vertex
    for (const Group& g : list.groups) {
        const WorldKind kind = level.classes[g.cls].kind;
        for (std::uint32_t i = g.first; i < g.first + g.count; ++i) {
            const Item& it = list.items[i];
            const WorldInstance& in = level.instances[it.instance];
            const Vec3& at = kind == WorldKind::Shrub ? places[it.instance].pos : middles[it.instance];
            const float z = (at.x - view.eye.x) * view.forward.x + (at.y - view.eye.y) * view.forward.y + (at.z - view.eye.z) * view.forward.z;
            const float left = fog_left(push, z);
            float sx = 0, sy = 0;
            if (const WorldClass& c = level.classes[g.cls]; c.sway != 0 && g.part != Part::Far) {
                const Vec3& p = places[it.instance].pos;
                const float x = p.x - view.eye.x, y = p.y - view.eye.y, h = p.z - view.eye.z;
                sway_of(wind, c, in.phase, x * x + y * y + h * h, sx, sy);
            }
            // The ground has no wind. Keep its fog distances here too: a NEAR draw pushes the plane and vertex base in their place.
            if (kind == WorldKind::Terrain) sx = push.fog[0], sy = push.fog[1];
            out[i] = {it.instance, in.colours, it.morph, unorm16(it.alpha) | unorm16(left) << 16, sx, sy};
        }
    }
}
}  // namespace

void WorldRenderer::prepare(const View& view, const DrawList& list, std::vector<std::uint32_t>& seen) const {
    static_assert(sizeof(Seen) == 4 * kSeenWords);
    const Impl& r = *p_;
    seen.resize(list.items.size() * kSeenWords);
    if (r.vertices != nullptr && !list.items.empty()) see(r.level, r.places, r.middles, r.wind, view, list, reinterpret_cast<Seen*>(seen.data()));
}

void WorldRenderer::near_first(const View& view, DrawList& list) const {
    struct Near {
        float z;  // its nearest point's depth
        std::uint32_t at;
        bool operator<(const Near& o) const { return z != o.z ? z < o.z : at < o.at; }
    };
    struct Step {
        int band;
        bool terrain;
        Near by;
        DrawList::Run run;
        bool operator<(const Step& o) const { return band != o.band ? band < o.band : terrain != o.terrain ? !terrain : by < o.by; }
    };
    static thread_local std::vector<Near> things;
    static thread_local std::vector<Item> items;
    static thread_local std::vector<Step> steps;
    const Impl& r = *p_;
    list.covering.clear(), list.covering_chunks.clear();
    steps.clear();
    if (r.vertices == nullptr) return;
    const auto band = [](float z) {  // (up to 8, 16, 32 .. 256, and past it)
        int b = 0;
        for (float to = 8; b < 6 && z > to; to *= 2) ++b;
        return b;
    };
    for (std::uint32_t n = 0; n < list.groups.size(); ++n) {
        const Group& g = list.groups[n];
        if (g.faded) continue;  // (drawn with what mixes)
        const WorldClass& c = r.level.classes[g.cls];
        things.clear();
        for (std::uint32_t i = g.first; i < g.first + g.count; ++i) {
            const std::uint32_t k = list.items[i].instance;
            const Vec3& m = r.middles[k];
            const float z = (m.x - view.eye.x) * view.forward.x + (m.y - view.eye.y) * view.forward.y + (m.z - view.eye.z) * view.forward.z - r.level.instances[k].bounds.radius;
            things.push_back({z > -1e9f ? std::min(z, 1e9f) : -1e9f, i});  // (what is no number among the first)
        }
        if (c.kind == WorldKind::Terrain) {
            std::sort(things.begin(), things.end());
            int last = -1;
            for (const Near& t : things) {
                const int b = band(t.z);
                if (b != last) steps.push_back({b, true, {t.z, n}, {n, static_cast<std::uint32_t>(list.covering_chunks.size()), 0}});
                last = b;
                ++steps.back().run.count;
                list.covering_chunks.push_back(t.at);
            }
            continue;
        }
        bool covers = true;
        const Mesh::Span& m = r.meshes[c.mesh].part[static_cast<std::size_t>(g.part)];
        for (std::uint32_t k = m.first; k < m.first + m.count; ++k) covers &= r.ranges[k].surface == Surface::Opaque;
        if (covers) {
            std::sort(things.begin(), things.end());
            items.assign(list.items.begin() + g.first, list.items.begin() + g.first + g.count);
            for (std::uint32_t i = 0; i < g.count; ++i) list.items[g.first + i] = items[things[i].at - g.first];
        }
        const float z = std::min_element(things.begin(), things.end())->z;
        steps.push_back({band(z), false, {z, n}, {n, 0, 0}});
    }
    std::sort(steps.begin(), steps.end());
    for (const Step& s : steps) list.covering.push_back(s.run);
}

bool WorldRenderer::draw(const View& view, const DrawList& list, const std::function<bool()>& between, std::span<const std::uint32_t> seen) {
    Impl& r = *p_;
    if (view.cut.on && r.cut == 0) return false;
    if (r.vertices == nullptr || list.items.empty()) return !between || between();
    if (!r.room(list.items.size())) return false;
    Impl::Slot& s = r.slot[static_cast<std::size_t>(r.now)];
    const std::size_t base = r.used;
    Seen* const out = reinterpret_cast<Seen*>(s.seen->ptr) + base;
    ViewPush push = view_push(view);
    if (seen.size() == list.items.size() * kSeenWords) std::memcpy(static_cast<void*>(out), seen.data(), seen.size_bytes());
    else see(r.level, r.places, r.middles, r.wind, view, list, out);
    r.used += list.items.size();
    r.dev.wrote(s.seen, base * sizeof(Seen), list.items.size() * sizeof(Seen));

    gpu::Bindings b;
    b.buffers[1] = s.places, b.buffers[2] = s.colours, b.buffers[3] = s.seen, b.buffers[4] = r.stand_ins;
    b.push_size = sizeof push;
    const bool lit = r.sun.on && !view.plain && !view.cut.on;
    const std::uint8_t back = back_of(view);
    LightData light = light_data(r.sun, view);
    std::uint32_t glows = 0;
    if (lit) bind_points(b, light, r.memory, r.points, view), glows = bind_glows(b, r.memory, r.glows), bind_light(b, light, r.cascades);
    const auto glow_of = [&](const Texture& t, std::uint32_t range) {  // (pushed with a draw's texture)
        if (glows == 0) return;
        const float g[2] = {static_cast<float>(range < r.range_glows.size() ? r.range_glows[range] : t.first_glow), static_cast<float>(glows)};
        std::memcpy(b.push + offsetof(ViewPush, glow), g, sizeof g);
    };

    // Split only adjacent runs within a range: keep the order of the instances and of the mixed passes.
    // The target may have set a different near plane since culling. Compare in view units, whatever the depth buffer stores.
    const auto submit = [&](gpu::PipeKey k, gpu::Bindings& bindings, gpu::ShaderId near_vs, const gpu::Buffer* indices,
                            IndexRange at, std::int32_t vertex_base, std::uint32_t first, std::uint32_t count, bool terrain, bool still) {
        const gpu::ShaderId ordinary = k.vs;
        const auto crossing = [&](std::uint32_t i) { return kPullIndices && list.items[i].nearest < view.near_z; };
        for (std::uint32_t i = first; i < first + count;) {
            const bool clip = crossing(i);
            std::uint32_t end = i + 1;
            while (end < first + count && crossing(end) == clip) ++end;
            k.vs = clip ? near_vs : ordinary;
            bindings.buffers[5] = clip ? indices : nullptr;
            const auto instance = static_cast<std::uint32_t>(base) + i;
            bool drawn;
            if (clip) {
                auto* fog = bindings.push + offsetof(ViewPush, fog);
                std::memcpy(fog, &view.near_z, sizeof(float));
                std::memcpy(fog + sizeof(float), &vertex_base, sizeof(vertex_base));
                const std::uint32_t stride = terrain ? 18 : 6;  // world.vert's fan
                drawn = r.dev.draw_instanced(k, bindings, nullptr, stride * (at.first_index / 3), stride * (at.index_count / 3), 0, instance, end - i);
                std::memcpy(fog, push.fog, 2 * sizeof(float));
            } else {
                drawn = r.dev.draw_instanced(k, bindings, indices, at.first_index, at.index_count, vertex_base, instance, end - i);
            }
            if (drawn) {
                ++r.stats.draws;
                if (indices != r.shine_indices) r.stats.instances += end - i;
                r.stats.still += still ? 1 : 0;
                const std::uint64_t triangles = std::uint64_t{at.index_count} / 3 * (end - i);
                r.stats.triangles += triangles;
                r.stats.terrain_triangles += terrain ? triangles : 0;
                r.stats.still_triangles += still ? triangles : 0;
            } else ++r.stats.not_drawn;
            i = end;
        }
    };

    // (what fades covers and hides as a cutout does, as long as there is enough of it left; not a stand-in, over what it stands for)
    const auto mixes = [](const Group& g, const Range& a) { return a.surface == Surface::Blend || (g.faded && g.part == Part::Far); };
    const bool stills = !r.still_ranges.empty() && !lit && !view.cut.on;
    const auto draw = [&](const Group& g, std::uint32_t range, std::uint32_t first, std::uint32_t count, int pass) {
        const Range& a = r.ranges[range];
        const bool adds = a.surface == Surface::Add, mixed = mixes(g, a), fringe = !mixed && !adds && pass == 2;
        const bool blend = mixed || g.faded || a.surface == Surface::Cutout;
        gpu::PipeKey k;
        const bool terrain = r.level.classes[g.cls].kind == WorldKind::Terrain, whole = mixed || adds || (a.surface == Surface::Opaque && !g.faded);
        gpu::ShaderId near_vs;
        if (lit) {
            near_vs = r.lit + (terrain ? kNearLitTerrainVert : g.part == Part::Far ? kNearLitStandInVert : kNearLitWorldVert);
            k.vs = r.lit + (terrain ? kLitTerrainVert : g.part == Part::Far ? kLitStandInVert : kLitWorldVert);
            k.fs = r.lit + (whole ? kLitWorldFrag : fringe ? kLitWorldFringeFrag : kLitWorldCutoutFrag);
        } else {
            if (view.cut.on) {
                k.vs = r.cut + (terrain ? kCutTerrainVert : g.part == Part::Far ? kCutStandInVert : kCutWorldVert);
                near_vs = r.cut + (terrain ? kNearCutTerrainVert : g.part == Part::Far ? kNearCutStandInVert : kNearCutWorldVert);
            } else {
                k.vs = r.first + (terrain ? kTerrainVert : g.part == Part::Far ? kStandInVert : kWorldVert);
                near_vs = r.first + (terrain ? kNearTerrainVert : g.part == Part::Far ? kNearStandInVert : kNearWorldVert);
            }
            k.fs = r.first + (kPullIndices ? (whole ? kAffineFrag : fringe ? kAffineFringeFrag : kAffineCutoutFrag)
                                           : (whole ? kWorldFrag : fringe ? kWorldFringeFrag : kWorldCutoutFrag));
        }
        IndexRange at{a.first_index, a.index_count};
        const bool still = stills && !terrain && g.part != Part::Far && !g.morphs && r.still_ranges[range].index_count != 0;
        gpu::Buffer* from = still ? r.still_indices : r.indices;
        if (still) k.vs = r.still, at = r.still_ranges[range];
        if (const std::size_t n = std::size_t{range} * kWorldSteps + g.step - 1; g.step != 0) {
            if (n < r.step_ranges[still].size()) at = r.step_ranges[still][n], from = r.step_indices[still];  // (without its plainer shape: its own)
            if (at.index_count == 0) return;
        }
        b.buffers[0] = terrain ? r.terrain : still ? r.still_vertices : r.vertices;
        k.depth_test = depth_test_of(view);
        k.depth_write = !mixed && !fringe && !(adds && !a.hides);
        if (view.preserve_alpha) k.write_mask = 0x7;
        k.cull = a.two_sided ? 0 : back;
        if (adds) k.blend = 1, k.src = 1, k.dst = 1, k.src_a = 0, k.dst_a = 1;
        else if (blend) mix_by_alpha(k, view);
        const float much = !adds ? push.fog_colour[3] : a.adds < 0 ? -16.0f : -a.adds;  // (as world.frag reads it)
        std::memcpy(b.push + offsetof(ViewPush, fog_colour) + 3 * sizeof(float), &much, sizeof much);
        const Texture& t = r.textures[a.texture];
        b.texture = t.image;
        b.sampler = t.sampler;
        glow_of(t, range);
        submit(k, b, near_vs, from, at, still ? 0 : a.vertex_base, first, count, terrain, still);
    };
    // what mirrors, over what of it covers (the same depth: only what is seen)
    const auto shine = [&] {
        if (r.shine == 0 || r.shines.empty() || view.cut.on || view.plain) return;
        gpu::Bindings s_b;
        s_b.buffers[0] = r.shine_vertices, s_b.buffers[1] = s.places, s_b.buffers[2] = s.colours, s_b.buffers[3] = s.seen;
        s_b.push_size = sizeof push;
        ViewPush p = push;
        p.bands[0] = view.eye.x, p.bands[1] = view.eye.y, p.bands[2] = view.eye.z;
        for (const Group& g : list.groups) {
            const WorldClass& c = r.level.classes[g.cls];
            if (c.kind == WorldKind::Terrain || g.part == Part::Far || c.mesh >= r.shines.size()) continue;
            const Mesh::Span& m = r.shines[c.mesh].part[static_cast<std::size_t>(g.part)];
            for (std::uint32_t i = m.first; i < m.first + m.count; ++i) {
                const ShineRange& a = r.shine_ranges[i];
                p.bands[3] = a.even;
                p.glow[0] = view.rows_up ? -1.0f : 1.0f, p.glow[1] = static_cast<float>(a.mirror), p.glow[2] = a.scale, p.glow[3] = a.offset;
                std::memcpy(s_b.push, &p, sizeof p);
                gpu::PipeKey k;
                k.vs = r.shine + kShineVert, k.fs = r.shine + kShineFrag;
                k.depth_test = depth_test_of(view);
                k.cull = a.two_sided ? 0 : back;
                k.blend = 1, k.src = 1, k.dst = a.replaces ? 0 : 1;
                k.src_a = 0, k.dst_a = 1;
                s_b.texture = r.textures[a.texture].image, s_b.sampler = r.textures[a.texture].sampler;
                s_b.frame = r.textures[a.picture].image, s_b.frame_sampler = r.textures[a.picture].sampler;
                submit(k, s_b, r.shine + kNearShineVert, r.shine_indices, {a.first_index, a.index_count}, 0, g.first, g.count, false, false);
            }
        }
    };
    // what covers first (the opaque ones, then the cutouts), then what adds, then what mixes (the cutouts' other pixels too)
    bool ok = true;
    constexpr int kAdds = 3;
    for (const int pass : {0, 1, kAdds, 2}) {
        if (pass == kAdds && !r.adds) continue;
        if (pass == 2) shine();
        if (pass == 2 && between) ok = between();
        // (`chunks`: the terrain's, in an order of their own)
        const auto group = [&](const Group& g, const std::uint32_t* chunks, std::uint32_t count) {
            const WorldClass& c = r.level.classes[g.cls];
            const bool terrain = c.kind == WorldKind::Terrain;
            const auto part = static_cast<std::size_t>(g.part);
            push.fog_colour[3] = c.cutout > 0 ? c.cutout : r.cutout;
            for (int d = 0; terrain && d < 2; ++d) {
                const float from = c.lod[d] * view.lod_distance, to = c.lod[d + 1] * view.lod_distance;
                push.bands[2 * d] = from;
                push.bands[2 * d + 1] = to > from ? 1.0f / (to - from) : 0.0f;
            }
            if (g.part == Part::Far) push.bands[0] = view.eye.x, push.bands[1] = view.eye.y, push.bands[2] = view.eye.z;
            std::memcpy(b.push, &push, sizeof push);
            const std::uint32_t runs = terrain ? count : 1, each = terrain ? 1 : g.count;
            for (std::uint32_t i = 0; i < runs; ++i) {
                const std::uint32_t at = chunks != nullptr ? chunks[i] : g.first + i;
                const std::uint32_t mesh = c.mesh + (terrain ? list.items[at].instance - c.first_instance : 0);
                const Mesh::Span& m = r.meshes[mesh].part[part];
                for (std::uint32_t k = m.first; k < m.first + m.count; ++k) {
                    const Range& a = r.ranges[k];
                    const bool mixed = mixes(g, a), cutout = a.surface == Surface::Cutout;
                    if (a.surface == Surface::Add) {
                        if (pass == kAdds) draw(g, k, at, each, pass);
                    } else if (g.faded && !mixed) {
                        if (pass == 2) draw(g, k, at, each, 1), draw(g, k, at, each, 2);
                    } else if (mixed ? pass == 2 : cutout ? pass == 1 || pass == 2 : pass == 0) draw(g, k, at, each, pass);
                }
            }
        };
        if (pass < 2 && !list.covering.empty()) {
            for (const DrawList::Run& run : list.covering) {
                const Group& g = list.groups[run.group];
                if (r.level.classes[g.cls].kind == WorldKind::Terrain) group(g, list.covering_chunks.data() + run.first, run.count);
                else group(g, nullptr, g.count);
            }
        } else {
            for (const Group& g : list.groups) group(g, nullptr, g.count);
        }
    }
    return ok;
}

bool WorldRenderer::cast(const CastView& map, const View& view, const DrawList& list, gpu::ShaderId cast) {
    Impl& r = *p_;
    if (r.vertices == nullptr || list.items.empty()) return true;
    if (!r.room(list.items.size())) return false;
    Impl::Slot& s = r.slot[static_cast<std::size_t>(r.now)];
    const auto base = static_cast<std::uint32_t>(r.used);
    Seen* const out = reinterpret_cast<Seen*>(s.seen->ptr) + base;
    ViewPush push = cast_push(map, view);
    for (const Group& g : list.groups) {
        const WorldClass& c = r.level.classes[g.cls];
        for (std::uint32_t i = g.first; i < g.first + g.count; ++i) {
            const Item& it = list.items[i];
            float sx = 0, sy = 0;
            if (c.sway != 0) {
                const Vec3& p = r.places[it.instance].pos;
                const float x = p.x - view.eye.x, y = p.y - view.eye.y, h = p.z - view.eye.z;
                sway_of(r.wind, c, r.level.instances[it.instance].phase, x * x + y * y + h * h, sx, sy);
            }
            out[i] = {it.instance, r.level.instances[it.instance].colours, it.morph, 0xffffffffu, sx, sy};
        }
    }
    r.used += list.items.size();
    r.dev.wrote(s.seen, base * sizeof(Seen), list.items.size() * sizeof(Seen));

    gpu::Bindings b;
    b.buffers[1] = s.places, b.buffers[2] = s.colours, b.buffers[3] = s.seen;
    b.push_size = sizeof push;
    for (const bool cutouts : {false, true})
        for (const Group& g : list.groups) {
            const WorldClass& c = r.level.classes[g.cls];
            const bool terrain = c.kind == WorldKind::Terrain;
            b.buffers[0] = terrain ? r.terrain : r.vertices;
            push.fog_colour[3] = c.cutout > 0 ? c.cutout : r.cutout;
            for (int d = 0; terrain && d < 2; ++d) {
                const float from = c.lod[d] * view.lod_distance, to = c.lod[d + 1] * view.lod_distance;
                push.bands[2 * d] = from;
                push.bands[2 * d + 1] = to > from ? 1.0f / (to - from) : 0.0f;
            }
            std::memcpy(b.push, &push, sizeof push);
            const std::uint32_t runs = terrain ? g.count : 1, each = terrain ? 1 : g.count;
            for (std::uint32_t i = 0; i < runs; ++i) {
                const std::uint32_t mesh = c.mesh + (terrain ? list.items[g.first + i].instance - c.first_instance : 0);
                const Mesh::Span& m = r.meshes[mesh].part[static_cast<std::size_t>(g.part)];
                for (std::uint32_t n = m.first; n < m.first + m.count; ++n) {
                    const Range& a = r.ranges[n];
                    if (a.surface == Surface::Blend || (a.surface == Surface::Cutout) != cutouts) continue;  // (what mixes hides nothing)
                    gpu::PipeKey k;
                    k.vs = terrain ? cast + kCastTerrainVert : r.first + kWorldVert;
                    k.fs = cast + (cutouts ? kCastCutoutFrag : kCastFrag);
                    k.depth_test = 3 + 1, k.depth_write = 1;  // (VkCompareOp + 1: as near or nearer)
                    k.write_mask = 0, k.bias = 1;
                    b.texture = r.textures[a.texture].image;
                    b.sampler = r.textures[a.texture].sampler;
                    if (!r.dev.draw_instanced(k, b, r.indices, a.first_index, a.index_count, a.vertex_base, base + g.first + i, each)) {
                        ++r.stats.not_drawn;
                        continue;
                    }
                    ++r.stats.draws;
                    r.stats.instances += each;
                    r.stats.triangles += std::uint64_t{a.index_count} / 3 * each;
                }
            }
        }
    return true;
}

}  // namespace rac::scene
