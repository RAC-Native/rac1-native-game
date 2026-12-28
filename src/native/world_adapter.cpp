// orig: (host) see world_adapter.h
#include <native/world_adapter.h>

#include <native/effect_reader.h>
#include <native/sky_reader.h>

#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/render/mrp_lod.h>
#include <game/render/mrp_shadows.h>
#include <game/render/render_toggles.h>
#include <game/render/render_view.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/gs/gs_emu.h>

#include <rac/scene/effect_renderer.h>
#include <rac/scene/surface_renderer.h>
#include <rac/scene/cast.h>
#include <rac/scene/light.h>
#include <rac/scene/object_renderer.h>
#include <rac/scene/shadow_renderer.h>
#include <rac/scene/sky_renderer.h>
#include <rac/scene/ui_renderer.h>
#include <rac/scene/world_cull.h>
#include <rac/scene/world_renderer.h>
#include <rac/scene/world_steps.h>
#include <rac/scene/world_still.h>
#include <rac/vk/gpu_vk_device.h>
#include <rac/vk/vk_context.h>
#if defined(__WIIU__)
#include <game/render/texture_mods.h>
#include <coreinit/cache.h>
#include <platform/pinned_thread.h>
#include <rac/gx2/gpu_gx2_device.h>
#include <rac/platform/platform.h>

#include <atomic>
#include <bit>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <tuple>
#include <utility>

namespace rac1::native_world {

uint64_t g_frame = 0;

namespace {
namespace gpu = ::rac::gpu;
#if defined(__WIIU__)
// (the Wii U: no Vulkan; its window's frames counted by draw_gx2, its drawing GX2's - rac/gx2/gpu_gx2_device.h -, the rest of rac::vk
// as it is, inactive)
namespace wiiu_vk {
using namespace ::rac::vk;
uint64_t frame_number();
uint32_t frame_index();
bool is_active();
}  // namespace wiiu_vk
namespace evk = wiiu_vk;
#else
namespace evk = ::rac::vk;
#endif
using namespace ::rac::scene;

#if !defined(__WIIU__)
// the engine's shaders (src/rac/scene/shaders), compiled by CMakeLists.txt
const uint32_t kSpvWorldVert[] = {
#include <native_world/world.vert.inc>
};
const uint32_t kSpvWorldFrag[] = {
#include <native_world/world.frag.inc>
};
const uint32_t kSpvCutoutFrag[] = {
#include <native_world/world_cutout.frag.inc>
};
const uint32_t kSpvFringeFrag[] = {
#include <native_world/world_fringe.frag.inc>
};
const uint32_t kSpvTerrainVert[] = {
#include <native_world/terrain.vert.inc>
};
const uint32_t kSpvStandInVert[] = {
#include <native_world/stand_in.vert.inc>
};

const uint32_t kSpvObjectVert[] = {
#include <native_world/object.vert.inc>
};
const uint32_t kSpvShadowVert[] = {
#include <native_world/shadow.vert.inc>
};
const uint32_t kSpvShadowCoverVert[] = {
#include <native_world/shadow_cover.vert.inc>
};
const uint32_t kSpvShadowFrag[] = {
#include <native_world/shadow.frag.inc>
};
const uint32_t kSpvSkyVert[] = {
#include <native_world/sky.vert.inc>
};
const uint32_t kSpvSkySpriteVert[] = {
#include <native_world/sky_sprite.vert.inc>
};
const uint32_t kSpvSkyFrag[] = {
#include <native_world/sky.frag.inc>
};
const uint32_t kSpvEffectVert[] = {
#include <native_world/effect.vert.inc>
};
const uint32_t kSpvEffectFrag[] = {
#include <native_world/effect.frag.inc>
};
const uint32_t kSpvSurfaceVert[] = {
#include <native_world/surface.vert.inc>
};
const uint32_t kSpvSurfaceFrag[] = {
#include <native_world/surface.frag.inc>
};
const uint32_t kSpvUiVert[] = {
#include <native_world/ui.vert.inc>
};
const uint32_t kSpvUiFrag[] = {
#include <native_world/ui.frag.inc>
};
const uint32_t kSpvSkySpriteFrag[] = {
#include <native_world/sky_sprite.frag.inc>
};
const uint32_t kSpvLitWorldVert[] = {
#include <native_world/lit_world.vert.inc>
};
const uint32_t kSpvLitTerrainVert[] = {
#include <native_world/lit_terrain.vert.inc>
};
const uint32_t kSpvLitStandInVert[] = {
#include <native_world/lit_stand_in.vert.inc>
};
const uint32_t kSpvLitWorldFrag[] = {
#include <native_world/lit_world.frag.inc>
};
const uint32_t kSpvLitWorldCutoutFrag[] = {
#include <native_world/lit_cutout.frag.inc>
};
const uint32_t kSpvLitWorldFringeFrag[] = {
#include <native_world/lit_fringe.frag.inc>
};
const uint32_t kSpvLitObjectVert[] = {
#include <native_world/lit_object.vert.inc>
};
const uint32_t kSpvLitObjectFrag[] = {
#include <native_world/lit_object.frag.inc>
};
const uint32_t kSpvLitObjectCutoutFrag[] = {
#include <native_world/lit_object_cutout.frag.inc>
};
const uint32_t kSpvLitObjectFringeFrag[] = {
#include <native_world/lit_object_fringe.frag.inc>
};
const uint32_t kSpvCastTerrainVert[] = {
#include <native_world/cast_terrain.vert.inc>
};
const uint32_t kSpvCastFrag[] = {
#include <native_world/cast.frag.inc>
};
const uint32_t kSpvCastCutoutFrag[] = {
#include <native_world/cast_cutout.frag.inc>
};
const uint32_t kSpvCutWorldVert[] = {
#include <native_world/cut_world.vert.inc>
};
const uint32_t kSpvCutTerrainVert[] = {
#include <native_world/cut_terrain.vert.inc>
};
const uint32_t kSpvCutStandInVert[] = {
#include <native_world/cut_stand_in.vert.inc>
};
const uint32_t kSpvCutObjectVert[] = {
#include <native_world/cut_object.vert.inc>
};
#endif
constexpr gpu::ShaderId kObjectVert = 1 + kWorldShaders;
constexpr gpu::ShaderId kShadowFirst = kObjectVert + 1;
constexpr gpu::ShaderId kSkyFirst = kShadowFirst + kShadowShaders;
constexpr gpu::ShaderId kEffectFirst = kSkyFirst + kSkyShaders;
constexpr gpu::ShaderId kSurfaceFirst = kEffectFirst + kEffectShaders;
constexpr gpu::ShaderId kUiFirst = kSurfaceFirst + kSurfaceShaders;
constexpr gpu::ShaderId kLitFirst = kUiFirst + kUiShaders;
constexpr gpu::ShaderId kCastFirst = kLitFirst + kLitShaders;
constexpr gpu::ShaderId kCutFirst = kCastFirst + kCastShaders;
#if defined(__WIIU__)
constexpr gpu::ShaderId kStillVert = kCutFirst + kCutShaders;  // (world.vert, STILL: rac/scene/world_still.h)
#endif
constexpr int kSlots = static_cast<int>(evk::kFramesInFlight);  // (the renderers'; the device has one more, the uploads': kUploadSlot)
constexpr int kUploadSlot = kSlots;

uint32_t g_outside = 0, g_outside_at = 0;  // reads past the game's memory in this capture (0 in their place), the first one's address
uint32_t ru(uint32_t a) {
    if (a >= ee_game_ram_end()) {
        if (g_outside++ == 0) g_outside_at = a;
        return 0;
    }
    const void* p = ee_ram_ptr_read(a & ~3u);
    uint32_t v = 0;
    if (p != nullptr) std::memcpy(&v, p, 4);
    return v;
}
float rf(uint32_t a) {
    const uint32_t v = ru(a);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
uint32_t rh(uint32_t a) { return ru(a) >> (8 * (a & 2)) & 0xffff; }
uint32_t rb(uint32_t a) { return ru(a) >> (8 * (a & 3)) & 0xff; }
float rs(uint32_t a) { return static_cast<float>(static_cast<int16_t>(rh(a))); }
// a palette's word as a number, 0xAABBGGRR (its bytes R, G, B, A in memory: the Wii U keeps them so - moby_mrp.cpp read_textures, the
// GS's memory -, read the other way round there)
inline uint32_t pal_word(uint32_t memory) {
#if defined(__WIIU__)
    return __builtin_bswap32(memory);
#else
    return memory;
#endif
}
// a palette's entry of an index (the GS's CSM1 order)
uint32_t csm1(uint32_t c) { return ((c & 8) != 0) != ((c & 16) != 0) ? c ^ 0x18u : c; }

constexpr float kUnit = 1.0f / 1024.0f;  // the meshes' fixed point
constexpr uint32_t kMips = 4;

// ---- the level's meshes ----
struct Tex {
    int array = -1;
    uint32_t layer = 0;
    bool opaque = true;
};
struct TexArray {
    uint32_t w = 0, h = 0;
    std::vector<std::pair<int, size_t>> textures;  // (table, index) per layer
    std::vector<Glow> glows;                       // (the mobys') per layer
    gpu::Image* image = nullptr;
};

// the levels a texture's registers let the game sample, its MXL + 1 (what the asset has past them is not the texture's)
uint32_t levels_of(const mrpw::TexturePrim& p) {
    for (int i = 0; i < p.n && i < 5; ++i)
        if ((p.ad[i][1] & 0xff) == 0x14 || (p.ad[i][1] & 0xff) == 0x15) return static_cast<uint32_t>(p.ad[i][0] >> 2 & 7) + 1;
    return kMips;
}

// (an alpha of 0x78 at full vertex opacity is over the alpha test's 0x60 whatever the sampling mixes)
bool opaque(const mrp::Texture& t) {
    return std::all_of(t.mips[0].begin(), t.mips[0].end(), [&](uint8_t c) { return pal_word(t.palette[csm1(c)]) >> 24 >= 0x78; });
}
bool whole(const mrp::Texture& t) { return t.width != 0 && t.height != 0 && !t.mips.empty() && t.mips[0].size() >= static_cast<size_t>(t.width) * t.height; }

struct Builder {
    std::vector<TexArray> arrays;
    std::vector<mrp::Texture> pictures;  // table 3: the far shrubs', from the GS's memory
    std::vector<Tex> tex[4];             // terrain, ties, shrubs, pictures
    std::vector<uint32_t> levels[4];     // how many of their mips are theirs
    std::vector<uint32_t> most[4];       // the same by the use that has most (RAC1_NATIVE_PICK's line)
    std::map<std::pair<int, int>, uint16_t> texture_of;
    std::vector<std::pair<int, int>> textures;  // (array, clamp: bit 0 u, bit 1 v)
    std::vector<Vertex> vertices;
    std::vector<TerrainVertex> terrain;
    std::vector<uint32_t> indices;
    std::vector<Range> ranges;
    std::vector<Mesh> meshes;
    std::map<std::tuple<int, int, bool>, std::vector<uint32_t>> part;  // a mesh part's triangles by array, clamp, opaque

    const std::vector<mrp::Texture>& table(const std::vector<mrp::Texture> (&all)[3], int kind) const { return kind < 3 ? all[kind] : pictures; }
    void note_levels(int kind, const std::vector<mrpw::TexturePrim>& prims) {
        for (const mrpw::TexturePrim& p : prims)
            if (p.texture >= 0 && static_cast<size_t>(p.texture) < levels[kind].size()) {
                uint32_t& l = levels[kind][static_cast<size_t>(p.texture)];
                l = std::min(l, levels_of(p));
                uint32_t& m = most[kind][static_cast<size_t>(p.texture)];
                m = std::max(m, levels_of(p));
            }
    }
    void find_textures(const std::vector<mrp::Texture> (&all)[3], const mrpw::World& w) {
        for (int k = 0; k < 4; ++k) levels[k].assign(table(all, k).size(), kMips), most[k].assign(table(all, k).size(), 0);
        for (const auto& e : w.tfrags) note_levels(0, {e.textures.begin(), e.textures.end()});
        for (const auto& c : w.ties) note_levels(1, {c.textures.begin(), c.textures.end()});
        for (const auto& c : w.shrubs)
            for (const auto& q : c.packets) note_levels(2, q.textures);
        std::map<std::pair<uint32_t, uint32_t>, int> by_size;
        for (int k = 0; k < 4; ++k) {
            const std::vector<mrp::Texture>& from = table(all, k);
            tex[k].assign(from.size(), Tex{});
            for (size_t i = 0; i < from.size(); ++i) {
                const mrp::Texture& t = from[i];
                if (!whole(t)) continue;
                const auto [it, fresh] = by_size.insert({{t.width, t.height}, static_cast<int>(arrays.size())});
                if (fresh) arrays.push_back({t.width, t.height, {}, {}, nullptr});
                TexArray& a = arrays[static_cast<size_t>(it->second)];
                tex[k][i] = {it->second, static_cast<uint32_t>(a.textures.size()), opaque(t)};
                a.textures.push_back({k, i});
            }
        }
    }
    Tex texture(int kind, int32_t index) const {
        return index >= 0 && static_cast<size_t>(index) < tex[kind].size() ? tex[kind][static_cast<size_t>(index)] : Tex{};
    }
    static int clamp_of(const mrpw::TexturePrim& p) {
        for (int i = 0; i < p.n && i < 5; ++i)
            if (const uint64_t reg = p.ad[i][1] & 0xff; reg == 8 || reg == 9) {
                const uint64_t d = p.ad[i][0];
                return ((d & 3) == 1 ? 1 : 0) | ((d >> 2 & 3) == 1 ? 2 : 0);
            }
        return 0;
    }
    void triangle(const Tex& t, int clamp, uint32_t a, uint32_t b, uint32_t c) {
        if (t.array < 0 || a == b || b == c || a == c) return;
        std::vector<uint32_t>& v = part[{t.array, clamp, t.opaque}];
        v.insert(v.end(), {a, b, c});
    }
    Mesh::Span end_part() {
        Mesh::Span s{static_cast<uint32_t>(ranges.size()), 0};
        for (const auto& [key, v] : part) {
            const auto [array, clamp, opaque] = key;
            const auto [it, fresh] = texture_of.insert({{array, clamp}, static_cast<uint16_t>(textures.size())});
            if (fresh) textures.push_back({array, clamp});
            ranges.push_back({static_cast<uint32_t>(indices.size()), static_cast<uint32_t>(v.size()), 0, it->second, opaque ? Surface::Opaque : Surface::Cutout, true});
            indices.insert(indices.end(), v.begin(), v.end());
            ++s.count;
        }
        part.clear();
        return s;
    }

    // a packet's kick program: its strips, fans and lists as triangles. vertex(i): the index of its vertex i; texture(i): the switch
    template <class V, class T, class D>
    static void walk(const std::vector<mrpw::Op>& program, V vertex, T texture, D draw) {
        uint32_t prim = 4;
        std::vector<uint32_t> h;
        for (const mrpw::Op& op : program) {
            if (op.kind == mrpw::OpKind::Tag) {
                if (op.tag[0] >> 46 & 1) prim = static_cast<uint32_t>(op.tag[0] >> 47 & 7);
                h.clear();
            } else if (op.kind == mrpw::OpKind::Texture) {
                texture(static_cast<uint32_t>(op.index));
            } else if (op.kind == mrpw::OpKind::Vertex) {
                h.push_back(vertex(static_cast<uint32_t>(op.index)));
                const size_t n = h.size();
                if (n < 3) continue;
                if (prim == 4) draw(h[n - 3], h[n - 2], h[n - 1]);
                else if (prim == 5) draw(h[0], h[n - 2], h[n - 1]);
                else if (prim == 3 && n % 3 == 0) draw(h[n - 3], h[n - 2], h[n - 1]);
            }
        }
    }

    Mesh tie(const mrpw::TieClass& c) {
        Mesh m;
        for (int lod = 0; lod < 3; ++lod) {
            for (const auto& p : c.packets) {
                if (p.lod != lod) continue;
                Tex t;
                int clamp = 0;
                // (a vertex' source: a plain record, or past them one that carries how it goes to the next detail)
                auto lane = [&](uint32_t q, int plain, int fat) { return static_cast<float>(q < p.n_dinky ? p.dinky[q][plain] : p.fat[q - p.n_dinky][fat]); };
                walk(p.ops,
                     [&](uint32_t i) {
                         const auto& k = p.verts[i];
                         Vertex v;
                         v.pos = {lane(k.pos, 0, 4) * kUnit, lane(k.pos, 1, 5) * kUnit, lane(k.pos, 2, 6) * kUnit};
                         if (k.pos >= p.n_dinky) {
                             const auto& f = p.fat[k.pos - p.n_dinky];
                             v.morph = {f[0] * kUnit, f[1] * kUnit, f[2] * kUnit};
                         }
                         float q = lane(k.uv, 6, 10);
                         if (q == 0.0f) q = 4096.0f;
                         v.u = lane(k.uv, 4, 8) / q;
                         v.v = lane(k.uv, 5, 9) / q;
                         v.colours = k.fat ? vertex_colours(k.colour, k.colour2[0], k.colour2[1]) : vertex_colours(k.colour, k.colour, k.colour);
                         v.layer = t.layer;
                         vertices.push_back(v);
                         return static_cast<uint32_t>(vertices.size() - 1);
                     },
                     [&](uint32_t i) {
                         const int32_t prim = i < p.prims.size() ? static_cast<int32_t>(p.prims[i]) : -1;
                         const bool ok = prim >= 0 && static_cast<size_t>(prim) < c.textures.size();
                         t = ok ? texture(1, c.textures[static_cast<size_t>(prim)].texture) : Tex{};
                         clamp = ok ? clamp_of(c.textures[static_cast<size_t>(prim)]) : 0;
                     },
                     [&](uint32_t a, uint32_t b, uint32_t d) { triangle(t, clamp, a, b, d); });
            }
            m.part[lod] = end_part();
        }
        return m;
    }

    // a far shrub's picture, as the game's record of it gives it (mrp_world_static.cpp variant_stream): `corner` 4 places (x away
    // from the eye, y across, z up), 4 texture coordinates; `up` what its height is moved by, in heights
    Mesh::Span picture(int index, const float (&corner)[8][4], float up) {
        const Tex t = texture(3, index);
        const uint32_t first = static_cast<uint32_t>(vertices.size());
        for (int k = 0; k < 4; ++k) {
            Vertex v;
            v.pos = {corner[k][0] * kUnit, corner[k][1] * kUnit, (corner[k][2] + up) * kUnit};
            v.u = corner[4 + k][0];
            v.v = corner[4 + k][1];
            v.layer = t.layer;
            vertices.push_back(v);
        }
        triangle(t, 3, first, first + 1, first + 2);
        triangle(t, 3, first + 1, first + 3, first + 2);
        return end_part();
    }

    Mesh shrub(const mrpw::ShrubClass& c) {
        Mesh m;
        for (const auto& p : c.packets) {
            Tex t;
            int clamp = 0;
            walk(p.ops,
                 [&](uint32_t i) {
                     const auto& k = p.verts[i];
                     const auto& at = p.pos[k.pos];
                     const auto& uv = p.uv[k.uv];
                     const float q = uv[2] == 0 ? 4096.0f : static_cast<float>(uv[2]);
                     const uint32_t colour = k.colour < 24 ? k.colour : 0;
                     Vertex v;
                     v.pos = {at[0] * kUnit, at[1] * kUnit, at[2] * kUnit};
                     v.u = static_cast<float>(uv[0]) / q;
                     v.v = static_cast<float>(uv[1]) / q;
                     v.colours = vertex_colours(colour, colour, colour);
                     v.layer = t.layer;
                     vertices.push_back(v);
                     return static_cast<uint32_t>(vertices.size() - 1);
                 },
                 [&](uint32_t i) {
                     if (i >= p.textures.size()) return;
                     t = texture(2, p.textures[i].texture);
                     clamp = clamp_of(p.textures[i]);
                 },
                 [&](uint32_t a, uint32_t b, uint32_t d) { triangle(t, clamp, a, b, d); });
        }
        m.part[0] = end_part();
        return m;
    }

    // A terrain chunk: each detail is the image its VU1 program gets (docs/world_render.md): records of positions and colours,
    // vertices (texture coordinates, record), the records that go to the middle of two others, strips
    Mesh chunk(const mrpw::TfragEntry& e) {
        Mesh m;
        for (int d = 0; d < 3; ++d) m.part[d] = chunk_detail(e, d);
        return m;
    }
    Mesh::Span chunk_detail(const mrpw::TfragEntry& e, int detail) {
        const std::vector<uint8_t>& im = e.lods[static_cast<size_t>(2 - detail)].image;
        const uint32_t qwords = static_cast<uint32_t>(im.size() / 16);
        if (qwords == 0) return end_part();
        auto word = [&](uint32_t q, uint32_t l) {
            uint32_t v = 0;
            if (q < qwords) std::memcpy(&v, &im[16 * static_cast<size_t>(q) + 4 * l], 4);
            return v;
        };
        auto half = [&](uint32_t q, uint32_t l) { return word(q, l) & 0xffff; };
        auto real = [&](uint32_t q, uint32_t l) {
            const uint32_t v = word(q, l);
            float f;
            std::memcpy(&f, &v, 4);
            return f;
        };
        auto fixed = [&](uint32_t q, uint32_t l) { return static_cast<float>(static_cast<int32_t>(word(q, l))) * kUnit; };
        const uint32_t records = half(1, 2), index = half(3, 1), strips = half(4, 2), prims = half(4, 3);
        const float uv_bias = real(prims + 1, 3);

        struct Going {
            uint32_t detail = 2, a = 0, b = 0;
        };
        std::map<uint32_t, Going> going;  // by record
        auto note = [&](uint32_t list, uint32_t parents, uint32_t n, uint32_t own) {
            for (uint32_t k = 0; k < n; ++k) {
                const uint32_t pv = word(parents + k / 4, k % 4) & 0xffff;
                going[half(list + k, 3)] = {own, half(pv, 3), half(list + k, 2)};
            }
        };
        if (detail < 2) note(half(2, 1), half(3, 2), half(0, 2), 1);
        if (detail < 1) note(half(2, 3), half(4, 0), half(1, 0), 0);

        std::map<uint32_t, uint32_t> parent;  // record -> vertex
        std::map<std::tuple<uint32_t, uint32_t, int>, uint32_t> seen;
        std::function<uint32_t(uint32_t)> parent_vertex;
        auto fill = [&](uint32_t r) {
            TerrainVertex v;
            v.pos = {fixed(r, 0), fixed(r, 1), fixed(r, 2)};
            v.colour = r >= records ? (r - records) / 2 : 0;
            if (const auto i = going.find(r); i != going.end()) {
                v.detail = i->second.detail;
                v.parents[0] = parent_vertex(i->second.a);
                v.parents[1] = parent_vertex(i->second.b);
            }
            return v;
        };
        parent_vertex = [&](uint32_t r) {
            if (const auto i = parent.find(r); i != parent.end()) return i->second;
            const TerrainVertex v = fill(r);
            terrain.push_back(v);
            return parent[r] = static_cast<uint32_t>(terrain.size() - 1);
        };
        Tex t;
        int clamp = 0;
        auto set_texture = [&](int at) {
            if (const int k = at / 5; k >= 0 && static_cast<size_t>(k) < e.textures.size()) {
                t = texture(0, e.textures[static_cast<size_t>(k)].texture);
                clamp = clamp_of(e.textures[static_cast<size_t>(k)]);
            }
        };
        auto vertex = [&](uint32_t at) {
            const auto key = std::make_tuple(at, t.layer, t.array);
            if (const auto i = seen.find(key); i != seen.end()) return i->second;
            TerrainVertex v = fill(half(at, 3));
            v.u = real(at, 0) - uv_bias;
            v.v = real(at, 1) - uv_bias;
            v.layer = t.layer;
            terrain.push_back(v);
            return seen[key] = static_cast<uint32_t>(terrain.size() - 1);
        };
        auto tag = [&](uint32_t q, uint32_t l) { return static_cast<int>(static_cast<int16_t>(half(q, l))); };
        uint32_t s = strips, ix = 0;
        int n = tag(s, 0) + 0x80;
        set_texture(tag(s, 2));
        ++s;
        for (uint32_t strip = 0; strip < 4096 && s < qwords; ++strip) {
            uint32_t h[3] = {};
            for (int k = 0; k < n; ++k, ++ix) {
                h[0] = h[1];
                h[1] = h[2];
                h[2] = vertex(word(index + ix / 4, ix % 4) & 0xffff);
                if (k >= 2) triangle(t, clamp, h[0], h[1], h[2]);
            }
            const int next = tag(s, 0);
            if (next > 0) {
                ++s;
                n = next;
                continue;
            }
            if (next == 0) break;
            const int eop = tag(s, 1), tex_at = tag(s, 2);
            ++s;
            n = next + 0x80;
            if (eop >= 0 || tex_at >= 0) set_texture(tex_at);
        }
        return end_part();
    }
};

// ---- a captured frame ----
struct Capture {
    bool ready = false;
    uint64_t frame = 0;
    int level = -1;
    Builder mesh;
    std::vector<std::vector<uint32_t>> texels;  // by array: its layers' mips, one after another
    std::vector<uint32_t> mips;                 // by array
    std::vector<WorldClass> classes;
    std::vector<WorldInstance> instances;
    std::vector<Placement> placements;
    std::vector<uint32_t> colours;
    std::vector<Box> boxes;
    std::vector<StandIn> stand_ins;  // by instance (the ties', before the shrubs: none)
    std::vector<int> picture;        // by shrub class: its far picture (Builder::pictures); -1: none
    std::vector<uint8_t> zones;
    struct Source {  // where a run of `colours` comes from
        uint32_t at, first, n;
        bool solid = false;  // (the shrubs': drawn as if their alpha were 1)
    };
    std::vector<Source> sources;
    Wind wind;
    float near_z = 0.1f;
    float fog[4] = {};  // what is left of a colour at depth z: clamp(z * [0] + [1], [3], [2]), of 255
} g_cap;

struct Gpu {
    std::unique_ptr<gpu::Device> device;
    std::unique_ptr<WorldRenderer> renderer;
    std::unique_ptr<ObjectRenderer> objects, panel_objects;  // (the world's; those in the interface's pictures)
    std::unique_ptr<ShadowRenderer> shadows;
    std::unique_ptr<SkyRenderer> sky;
    std::unique_ptr<EffectRenderer> effects;
    std::unique_ptr<SurfaceRenderer> surfaces;
    std::unique_ptr<UiRenderer> ui;
    bool failed = false;
} g_gpu;

// The enhanced lighting's sun this frame (set_sun), and its cascades' image as the engine's
struct LiveSun {
    SunLight light;
    std::vector<PointLight> points;
    std::vector<uint8_t> slots[3];  // (set_glows)
    std::vector<Glow> glows;
    void (*cast)(int cascade, bool mobys) = nullptr;
    float cut = 0;
    int res[3] = {};
    const evk::GpuImage* map = nullptr;
    VkImageView view = VK_NULL_HANDLE;  // of the image wrapped, and its size: the game makes another when its quality changes
    uint32_t size = 0;
    gpu::Image* image = nullptr;
} g_sun;
// What a renderer of the world's is given after its begin_frame
template <class R>
void give_sun(R& r, const std::vector<Glow>& glows) {
    if (!g_sun.light.on) return;
    if (g_sun.map != nullptr && (g_sun.map->view != g_sun.view || g_sun.map->width != g_sun.size)) {
        if (g_sun.image != nullptr) g_gpu.device->destroy(g_sun.image);
        const evk::GpuSharedImage shared{g_sun.map->image, g_sun.map->view, const_cast<VkImageLayout*>(&g_sun.map->layout)};
        g_sun.image = g_gpu.device->wrap_image(gpu::ImageKind::DepthLayers, g_sun.map->width, g_sun.map->height, &shared);
        g_sun.view = g_sun.map->view, g_sun.size = g_sun.map->width;
    }
    r.set_light(g_sun.light, kLitFirst, g_sun.map != nullptr ? g_sun.image : nullptr, g_sun.points, glows);
}
Glow glow_of(const Shine& s) { return {s.strength, s.from, static_cast<Material>(s.material), s.p[0], s.p[1], s.p[2]}; }
// Where each array's layers start among the glows, one a layer, an array after another
std::vector<uint32_t> first_glows(const std::vector<TexArray>& arrays) {
    std::vector<uint32_t> first;
    uint32_t n = 0;
    for (const TexArray& a : arrays) first.push_back(n), n += static_cast<uint32_t>(a.textures.size());
    return first;
}
// (none shines: an empty list)
std::vector<Glow> glows_of(const std::vector<TexArray>& arrays, bool mobys) {
    std::vector<Glow> all;
    if (!g_sun.light.on || (!mobys && g_sun.glows.empty())) return all;
    bool any = false;
    for (const TexArray& a : arrays)
        for (size_t l = 0; l < a.textures.size(); ++l) {
            const auto& [table, index] = a.textures[l];
            Glow g;
            if (mobys) g = a.glows[l];
            else if (table >= 0 && table < 3 && index < g_sun.slots[table].size()) g = g_sun.glows[g_sun.slots[table][index]];
            any |= g.strength > 0 || g.material != Material::Plain;
            all.push_back(g);
        }
    if (!any) all.clear();
    return all;
}

// A texture's mips as R G B A with 255 = 1 for its alpha, added to `out`
// (`own`: how many of the asset's levels are the texture's)
void add_texels(const mrp::Texture& t, uint32_t tw, uint32_t th, uint32_t mips, uint32_t own, std::vector<uint32_t>& out) {
    size_t above = 0;
    for (uint32_t l = 0; l < mips; ++l) {
        const uint32_t w = tw >> l, h = th >> l;
        const size_t at = out.size();
        if (l < own && l < t.mips.size() && t.mips[l].size() >= static_cast<size_t>(w) * h) {
            for (size_t q = 0; q < static_cast<size_t>(w) * h; ++q) {
                const uint32_t p = pal_word(t.palette[csm1(t.mips[l][q])]);
                out.push_back((p & 0xffffff) | std::min(255u, (p >> 24) * 2) << 24);
            }
        } else {  // (a level the asset lacks: the one above by halves)
            for (uint32_t y = 0; y < h; ++y)
                for (uint32_t x = 0; x < w; ++x) {
                    uint32_t o = 0;
                    for (uint32_t ch = 0; ch < 32; ch += 8) {
                        uint32_t sum = 2;
                        for (uint32_t q = 0; q < 4; ++q) sum += out[above + (2 * y + (q >> 1)) * (tw >> (l - 1)) + 2 * x + (q & 1)] >> ch & 255;
                        o |= sum / 4 << ch;
                    }
                    out.push_back(o);
                }
        }
        above = at;
    }
}
uint32_t mips_of(uint32_t w, uint32_t h) {
    uint32_t mips = 1;
    while (mips < kMips && (w >> mips) != 0 && (h >> mips) != 0) ++mips;
    return mips;
}
void read_texels(Capture& c, const std::vector<mrp::Texture> (&all)[3]) {
    for (const TexArray& a : c.mesh.arrays) {
        c.mips.push_back(mips_of(a.w, a.h));
        std::vector<uint32_t>& out = c.texels.emplace_back();
        for (const auto& [kind, index] : a.textures) {
            const size_t from = out.size();
            const mrp::Texture& t = c.mesh.table(all, kind)[index];
            add_texels(t, a.w, a.h, c.mips.back(), c.mesh.levels[kind][index], out);
            if (std::getenv("RAC1_NATIVE_PICK") == nullptr) continue;
            // (testing: the mean colour of each level, the asset's and the one drawn)
            std::printf("[native pick] texture %d/%zu %ux%u, its own levels %u to %u, the asset's %zu:", static_cast<int>(kind), static_cast<size_t>(index), a.w, a.h, c.mesh.levels[kind][index], c.mesh.most[kind][index], t.mips.size());
            size_t at = from;
            for (uint32_t l = 0; l < c.mips.back(); ++l) {
                const size_t n = static_cast<size_t>(a.w >> l) * (a.h >> l);
                uint64_t own[3] = {}, drawn[3] = {};
                const bool has = l < t.mips.size() && t.mips[l].size() >= n;
                for (size_t q = 0; q < n; ++q)
                    for (uint32_t ch = 0; ch < 3; ++ch) {
                        if (has) own[ch] += pal_word(t.palette[csm1(t.mips[l][q])]) >> (8 * ch) & 255;
                        drawn[ch] += out[at + q] >> (8 * ch) & 255;
                    }
                at += n;
                std::printf(" %u,%u,%u/%u,%u,%u", static_cast<uint32_t>(own[0] / n), static_cast<uint32_t>(own[1] / n), static_cast<uint32_t>(own[2] / n), static_cast<uint32_t>(drawn[0] / n), static_cast<uint32_t>(drawn[1] / n),
                            static_cast<uint32_t>(drawn[2] / n));
            }
            std::printf("\n");
        }
    }
}

// The far shrubs' pictures: their class's record (+0x1c of it) names them in the GS's memory, which has them since the level's load
// (8-bit indices, a palette of 256 in CSM1's order; mrp_world_renderer.cpp vram_texture)
void read_pictures(Capture& c) {
    const uint32_t count = std::min(ru(OV(0x0016048cu)), 4096u);
    const uint8_t* vram = gs::local_memory().vram();
    std::map<std::array<uint64_t, 2>, int> seen;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t rec = ru(ru(OV(0x001bc030u) + 4 * i) + 0x1c);
        c.picture.push_back(-1);
        if (rec == 0) continue;
        uint64_t tex1 = 0, tex0 = 0, mip1 = 0;
        for (uint32_t q = 1; q < 4; ++q) {
            const uint64_t v = ru(rec + 16 * q) | static_cast<uint64_t>(ru(rec + 16 * q + 4)) << 32;
            switch (ru(rec + 16 * q + 8) & 0xff) {
                case 0x06: case 0x07: tex0 = v; break;
                case 0x14: case 0x15: tex1 = v; break;
                case 0x34: case 0x35: mip1 = v; break;
                default: break;
            }
        }
        const auto [it, fresh] = seen.insert({{tex0, mip1}, static_cast<int>(c.mesh.pictures.size())});
        c.picture.back() = it->second;
        if (!fresh) continue;
        mrp::Texture& t = c.mesh.pictures.emplace_back();
        if ((tex0 >> 20 & 63) != 0x13 || (tex0 >> 51 & 15) != 0 || (tex0 >> 26 & 15) > 10 || (tex0 >> 30 & 15) > 10) continue;  // (left empty: not drawn)
        t.width = 1u << (tex0 >> 26 & 15);
        t.height = 1u << (tex0 >> 30 & 15);
        const uint32_t palette = static_cast<uint32_t>(tex0 >> 37 & 0x3fff);
        for (uint32_t e = 0; e < 256; ++e) std::memcpy(&t.palette[e], vram + gs::LocalMemory::addr32(palette, 1, e & 15, e >> 4), 4);
        const uint32_t levels = std::min(static_cast<uint32_t>(tex1 >> 2 & 7), 3u) + 1;
        for (uint32_t l = 0; l < levels && (t.width >> l) != 0 && (t.height >> l) != 0; ++l) {
            const uint32_t at = static_cast<uint32_t>(l == 0 ? tex0 : mip1 >> (20 * (l - 1))) & 0x3fff;
            const uint32_t width = static_cast<uint32_t>(l == 0 ? tex0 >> 14 : mip1 >> (20 * (l - 1) + 14)) & 63;
            std::vector<uint8_t>& px = t.mips.emplace_back();
            for (uint32_t y = 0; y < t.height >> l; ++y)
                for (uint32_t x = 0; x < t.width >> l; ++x) px.push_back(vram[gs::LocalMemory::addr8(at, width, x, y)]);
        }
    }
}

Placement placement(uint32_t at) {
    const float s = rf(at + 0x3c);
    auto row = [&](uint32_t r) { return Vec3{rf(at + 16 * r) * s, rf(at + 16 * r + 4) * s, rf(at + 16 * r + 8) * s}; };
    return {row(0), row(1), row(2), {rf(at + 0x30), rf(at + 0x34), rf(at + 0x38)}};
}
Sphere sphere(uint32_t at, float unit) { return {{rf(at) * unit, rf(at + 4) * unit, rf(at + 8) * unit}, rf(at + 12) * unit}; }
uint32_t add_colours(Capture& c, uint32_t at, uint32_t n) {
    const uint32_t first = static_cast<uint32_t>(c.colours.size());
    if (n != 0) c.sources.push_back({at, first, n});
    for (uint32_t i = 0; i < n; ++i) c.colours.push_back(ru(at + 4 * i));
    return first;
}

void read_ties(Capture& c, const mrpw::World& w) {
    const uint32_t count = std::min(ru(OV(0x00160fbcu)), 4096u);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t rec = ru(OV(0x001c5800u) + 4 * i);
        WorldClass k;
        k.hidden = (rh(rec + 0x24) & 9) != 0;
        k.sway = static_cast<uint8_t>(rh(rec + 0x24) >> 1 & 3);
        k.first_instance = static_cast<uint32_t>(c.instances.size());
        k.instance_count = rh(rec + 0x26);
        k.max_distance = rf(OV(0x00160fe0u));
        k.mesh = static_cast<uint32_t>(c.mesh.meshes.size());
        c.mesh.meshes.push_back(i < w.ties.size() ? c.mesh.tie(w.ties[i]) : Mesh{});
        for (uint32_t j = 0; j < 3; ++j) k.lod[j] = rf(rec + 0x10 + 4 * j);
        for (uint32_t j = 0; j < 8; ++j) k.box.corner[j] = {rf(rec + 0xa0 + 16 * j) * kUnit, rf(rec + 0xa4 + 16 * j) * kUnit, rf(rec + 0xa8 + 16 * j) * kUnit};
        uint32_t at = ru(rec + 0x28);
        for (uint32_t n = 0; n < k.instance_count; ++n, at += 32) {
            const uint32_t data = ru(at + 0x10);
            WorldInstance in;
            in.bounds = sphere(at, 1.0f);
            in.distance = rf(at + 0x14);
            in.zone = static_cast<uint8_t>(rb(at + 0x19));
            in.zone_groups = static_cast<uint8_t>(rb(at + 0x18));
            in.phase = static_cast<uint16_t>(data >> 9 & 511);  // (the original's: from the instance's address, the shrubs' too)
            in.colours = add_colours(c, data + 0x40, 64);
            c.instances.push_back(in);
            c.placements.push_back(placement(data));
        }
        c.classes.push_back(k);
    }
}

void read_shrubs(Capture& c, const mrpw::World& w) {
    const uint32_t count = std::min(ru(OV(0x0016048cu)), 4096u), data = ru(OV(0x0016049cu)), colours = ru(OV(0x001604a0u));
    float corner[8][4];
    for (uint32_t q = 0; q < 32; ++q) corner[q / 4][q % 4] = rf(OV(0x001c2cb0u) + 4 * q);
    c.stand_ins.resize(c.instances.size());
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t rec = ru(OV(0x001bc030u) + 4 * i);
        WorldClass k;
        k.kind = WorldKind::Shrub;
        k.hidden = (rh(rec + 0x14) & 1) != 0;
        k.sway = static_cast<uint8_t>(rh(rec + 0x14) >> 1 & 3);
        k.first_instance = static_cast<uint32_t>(c.instances.size());
        k.instance_count = rh(rec + 0x16);
        k.max_distance = rf(OV(0x001604a4u));
        k.has_far = ru(rec + 0x1c) != 0;
        k.mesh = static_cast<uint32_t>(c.mesh.meshes.size());
        c.mesh.meshes.push_back(i < w.shrubs.size() ? c.mesh.shrub(w.shrubs[i]) : Mesh{});
        const uint32_t far = ru(rec + 0x1c);
        const float wide = rf(far + 4), high = rf(far + 8), up = rf(far + 12);
        if (k.has_far && i < c.picture.size() && high != 0.0f)
            c.mesh.meshes.back().part[static_cast<size_t>(Part::Far)] = c.mesh.picture(c.picture[i], corner, up / high);
        uint32_t at = ru(rec + 0x18);
        for (uint32_t n = 0; n < k.instance_count; ++n, at += 32) {
            const uint32_t own = rh(at + 0x18), size = ru(data + 0x40 * own + 0x2c);
            const float scale = rf(data + 0x40 * own + 0x3c) / 4096.0f;
            c.stand_ins.push_back({wide * static_cast<float>(size & 0xffff) * scale, high * static_cast<float>(size >> 16) * scale, (ru(data + 0x40 * own + 0x1c) & 0xffffff) | 0x80000000u, 0});
            WorldInstance in;
            in.bounds = sphere(at, 1.0f);
            in.distance = rf(at + 0x10);
            in.far_switch = static_cast<float>(rb(at + 0x17));
            in.phase = static_cast<uint16_t>((data + 0x40 * own) & 511);
            in.zone = 255;  // (no zones: the byte past the game's, always seen)
            in.colours = add_colours(c, colours + 0x60 * own, 24);
            c.sources.back().solid = true;
            for (uint32_t q = in.colours; q < in.colours + 24; ++q) c.colours[q] = (c.colours[q] & 0xffffff) | 0x80000000u;
            c.instances.push_back(in);
            c.placements.push_back(placement(data + 0x40 * own));
        }
        c.classes.push_back(k);
    }
}

void read_terrain(Capture& c, const mrpw::World& w) {
    const uint32_t table = ru(OV(0x00160f4cu)), count = ru(OV(0x00160f50u));
    if (count >= 8192 || ru(OV(0x00169ff0u) + 0x10) == 0) return;
    std::vector<const mrpw::TfragEntry*> entry(count, nullptr);
    for (const mrpw::TfragEntry& e : w.tfrags)
        if (e.index < count) entry[e.index] = &e;
    WorldClass k;
    k.kind = WorldKind::Terrain;
    k.first_instance = static_cast<uint32_t>(c.instances.size());
    k.instance_count = count;
    k.max_distance = rf(OV(0x00160f80u)) * kUnit;
    k.mesh = static_cast<uint32_t>(c.mesh.meshes.size());
    for (uint32_t j = 0; j < 3; ++j) k.lod[j] = static_cast<float>(static_cast<int32_t>(ru(OV(0x00160f70u) + 4 * (2 - j)))) * kUnit;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t at = table + 64 * i, data = ru(at + 0x10);
        WorldInstance in;
        in.bounds = sphere(at, kUnit);
        in.distance = 3.0e38f;
        in.zone = static_cast<uint8_t>(rb(at + 0x3b));
        in.zone_groups = static_cast<uint8_t>(rb(at + 0x3a));
        in.far_switch = static_cast<float>(rb(at + 0x27));
        uint32_t colours = 0;
        if (entry[i] != nullptr)
            for (const auto& l : entry[i]->lods) colours = std::max(colours, static_cast<uint32_t>(l.colour_count));
        c.mesh.meshes.push_back(entry[i] != nullptr ? c.mesh.chunk(*entry[i]) : Mesh{});
        in.colours = add_colours(c, data + rh(at + 0x1e), colours);
        c.instances.push_back(in);
        c.placements.push_back({});
        Box b;
        const uint32_t corners = data + rh(at + 0x38);
        for (uint32_t j = 0; j < 8; ++j) b.corner[j] = {rs(corners + 8 * j) / 16.0f, rs(corners + 8 * j + 2) / 16.0f, rs(corners + 8 * j + 4) / 16.0f};
        c.boxes.push_back(b);
    }
    c.classes.push_back(k);
}

// The camera of a world-to-clip matrix (GL's: y up, clip w the depth, clip z from -w to w), and the depth it writes
View view_of(const float m[16]) {
    auto row = [&](int r) { return Vec3{m[r], m[4 + r], m[8 + r]}; };
    auto length = [](const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); };
    const Vec3 x = row(0), y = row(1), z = row(3);
    const float lx = length(x), ly = length(y), lz = length(z);
    View v;
    v.right = {x.x / lx, x.y / lx, x.z / lx};
    v.up = {y.x / ly, y.y / ly, y.z / ly};
    v.forward = {z.x / lz, z.y / lz, z.z / lz};
    v.tan_x = lz / lx;
    v.tan_y = lz / ly;
    const float a = -m[12] / lx, b = -m[13] / ly, c = -m[15] / lz;
    v.eye = {v.right.x * a + v.up.x * b + v.forward.x * c, v.right.y * a + v.up.y * b + v.forward.y * c, v.right.z * a + v.up.z * b + v.forward.z * c};
    const float scale = (m[2] * z.x + m[6] * z.y + m[10] * z.z) / (lz * lz);  // (clip z is linear in the depth)
#if defined(__WIIU__)
    v.depth = {false, scale, (m[14] - scale * m[15]) / lz};  // (GX2's clip space is GL's here: rac/gx2/gpu_gx2_device.h)
#else
    v.depth = {false, 0.5f * scale + 0.5f, 0.5f * (m[14] - scale * m[15]) / lz};
#endif
    v.rows_up = true;
    return v;
}

#if defined(__WIIU__)
// (the Wii U) the game's drawing the engine's draws join now (draw_gx2), its window's frames, and the lock between the head's thread
// (update, prepare_gx2) and the drawing's (draw_gx2), which the frame's order already keeps apart
const ::rac::gx2::Gx2Target* g_wiiu_target = nullptr;
void (*g_wiiu_restore)() = nullptr;
uint64_t g_wiiu_frames = 0;
std::mutex g_wiiu_lock;
void wiiu_restore_context() {
    if (g_wiiu_restore != nullptr) g_wiiu_restore();
}
namespace wiiu_vk {
uint64_t frame_number() { return g_wiiu_frames; }
uint32_t frame_index() { return static_cast<uint32_t>(g_wiiu_frames % ::rac::vk::kFramesInFlight); }
bool is_active() { return true; }
}  // namespace wiiu_vk
// (the Wii U) the GX2 device with the world's renderer alone: its shaders the .gsh files of tools/gx2/gx2_shaders.py (rac-engine),
// beside the game's (shaders/ on the card; RAC1_NATIVE_GX2_SHADERS names another folder). The rest is the game's to draw
bool start_gpu() {
    static bool still = false;  // the device has the shader of what morphs nowhere (RAC1_NATIVE_GX2_STILL=0: everything drawn from the whole vertices)
    const auto renderer = [] {
        g_gpu.renderer = std::make_unique<WorldRenderer>(*g_gpu.device, 1, kSlots);
        if (still) g_gpu.renderer->set_still(kStillVert);
    };
    if (g_gpu.renderer != nullptr) return true;
    if (g_gpu.failed) return false;
    if (g_gpu.device != nullptr) return renderer(), true;  // (another level: drop_level)
    const char* dir = std::getenv("RAC1_NATIVE_GX2_SHADERS") != nullptr ? std::getenv("RAC1_NATIVE_GX2_SHADERS") : "shaders";
    static const std::pair<gpu::ShaderId, const char*> kFiles[] = {{1 + kWorldVert, "world_vert"}, {1 + kWorldFrag, "world_frag"}, {1 + kWorldCutoutFrag, "world_cutout_frag"},
                                                                   {1 + kWorldFringeFrag, "world_fringe_frag"}, {1 + kTerrainVert, "world_terrain_vert"}, {1 + kStandInVert, "world_stand_in_vert"},
                                                                   {kStillVert, "world_still_vert"}};
    static std::vector<uint8_t> files[std::size(kFiles)];  // (the device reads them at init only)
    std::vector<gpu::ShaderBlob> blobs;
    for (size_t i = 0; i < std::size(kFiles); ++i) {
        const bool extra = kFiles[i].first == kStillVert;
        if (extra && std::getenv("RAC1_NATIVE_GX2_STILL") != nullptr && std::atoi(std::getenv("RAC1_NATIVE_GX2_STILL")) == 0) continue;
        const std::string path = std::string(dir) + "/" + kFiles[i].second + ".gsh";
        std::FILE* f = std::fopen(path.c_str(), "rb");
        if (f != nullptr) {
            uint8_t buf[4096];
            files[i].clear();
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) files[i].insert(files[i].end(), buf, buf + n);
            std::fclose(f);
        }
        if (files[i].empty()) {
            std::fprintf(stderr, "[native world] %s: not there (tools/gx2/gx2_shaders.py of rac-engine makes it): %s\n", path.c_str(),
                         extra ? "everything drawn from the whole vertices" : "the world is the game's to draw");
            if (extra) continue;
            g_gpu.failed = true;
            return false;
        }
        const bool vs = path.ends_with("_vert.gsh");
        blobs.push_back({kFiles[i].first, vs ? gpu::ShaderStage::Vertex : gpu::ShaderStage::Fragment, files[i].data(), files[i].size()});
        still = still || extra;
    }
    gpu::ShaderTable table;
    table.blobs = blobs.data();
    table.count = static_cast<uint32_t>(blobs.size());
    std::string error = "no device";
    ::rac::gx2::Gx2Host host;
    host.restore = [](void*) { wiiu_restore_context(); };
    const auto number = [](const char* name, uint32_t otherwise) {
        const char* e = std::getenv(name);
        return e != nullptr && *e != 0 ? static_cast<uint32_t>(std::max(0, std::atoi(e))) : otherwise;
    };
    ::rac::gx2::Gx2Tuning& tune = host.tuning;
    tune.early_z = number("RAC1_NATIVE_GX2_EARLYZ", 1) != 0;
    tune.vs_gprs = number("RAC1_NATIVE_GX2_VS_GPRS", tune.vs_gprs);
    tune.base_instance = number("RAC1_NATIVE_GX2_BASEINST", 1) != 0;
    tune.trilinear = number("RAC1_NATIVE_GX2_TRILINEAR", 0) != 0;  // (the nearest mip, as the port's own shaders and the PS2)
    tune.mip_perf = number("RAC1_NATIVE_GX2_MIP_PERF", 0);
    tune.max_draws = number("RAC1_NATIVE_GX2_MAX_DRAWS", 0);
    tune.flush_every = number("RAC1_NATIVE_GX2_FLUSH", 0);
    tune.pixels_off = number("RAC1_NATIVE_GX2_PIXELS_OFF", number("RAC1_WIIU_PIXELS_OFF", 0)) != 0;
    tune.cemu = number("RAC1_WIIU_CEMU", 0) != 0;  // (what Cemu reads its own way: for its pictures alone)
    g_gpu.device = ::rac::gx2::create_gpu_device(host);
    if (g_gpu.device == nullptr || !g_gpu.device->init(table, kSlots + 1, error)) {
        std::fprintf(stderr, "[native world] %s\n", error.c_str());
        g_gpu.device.reset();
        g_gpu.failed = true;
        return false;
    }
    renderer();
    std::printf("[native world] the engine draws the world on GX2 (%d slots)%s\n", kSlots, still ? "; what morphs nowhere from vertices of 16 bytes" : "");
    return true;
}
#else
bool start_gpu() {
    if (g_gpu.renderer != nullptr) return true;
    if (g_gpu.failed) return false;
    const gpu::ShaderBlob blobs[] = {
        {1 + kWorldVert, gpu::ShaderStage::Vertex, kSpvWorldVert, sizeof kSpvWorldVert},
        {1 + kWorldFrag, gpu::ShaderStage::Fragment, kSpvWorldFrag, sizeof kSpvWorldFrag},
        {1 + kWorldCutoutFrag, gpu::ShaderStage::Fragment, kSpvCutoutFrag, sizeof kSpvCutoutFrag},
        {1 + kWorldFringeFrag, gpu::ShaderStage::Fragment, kSpvFringeFrag, sizeof kSpvFringeFrag},
        {1 + kTerrainVert, gpu::ShaderStage::Vertex, kSpvTerrainVert, sizeof kSpvTerrainVert},
        {1 + kStandInVert, gpu::ShaderStage::Vertex, kSpvStandInVert, sizeof kSpvStandInVert},
        {kObjectVert, gpu::ShaderStage::Vertex, kSpvObjectVert, sizeof kSpvObjectVert},
        {kShadowFirst + kShadowVert, gpu::ShaderStage::Vertex, kSpvShadowVert, sizeof kSpvShadowVert},
        {kShadowFirst + kShadowCoverVert, gpu::ShaderStage::Vertex, kSpvShadowCoverVert, sizeof kSpvShadowCoverVert},
        {kShadowFirst + kShadowFrag, gpu::ShaderStage::Fragment, kSpvShadowFrag, sizeof kSpvShadowFrag},
        {kSkyFirst + kSkyVert, gpu::ShaderStage::Vertex, kSpvSkyVert, sizeof kSpvSkyVert},
        {kSkyFirst + kSkySpriteVert, gpu::ShaderStage::Vertex, kSpvSkySpriteVert, sizeof kSpvSkySpriteVert},
        {kSkyFirst + kSkyFrag, gpu::ShaderStage::Fragment, kSpvSkyFrag, sizeof kSpvSkyFrag},
        {kSkyFirst + kSkySpriteFrag, gpu::ShaderStage::Fragment, kSpvSkySpriteFrag, sizeof kSpvSkySpriteFrag},
        {kEffectFirst + kEffectVert, gpu::ShaderStage::Vertex, kSpvEffectVert, sizeof kSpvEffectVert},
        {kEffectFirst + kEffectFrag, gpu::ShaderStage::Fragment, kSpvEffectFrag, sizeof kSpvEffectFrag},
        {kSurfaceFirst + kSurfaceVert, gpu::ShaderStage::Vertex, kSpvSurfaceVert, sizeof kSpvSurfaceVert},
        {kSurfaceFirst + kSurfaceFrag, gpu::ShaderStage::Fragment, kSpvSurfaceFrag, sizeof kSpvSurfaceFrag},
        {kUiFirst + kUiVert, gpu::ShaderStage::Vertex, kSpvUiVert, sizeof kSpvUiVert},
        {kUiFirst + kUiFrag, gpu::ShaderStage::Fragment, kSpvUiFrag, sizeof kSpvUiFrag},
        {kLitFirst + kLitWorldVert, gpu::ShaderStage::Vertex, kSpvLitWorldVert, sizeof kSpvLitWorldVert},
        {kLitFirst + kLitTerrainVert, gpu::ShaderStage::Vertex, kSpvLitTerrainVert, sizeof kSpvLitTerrainVert},
        {kLitFirst + kLitStandInVert, gpu::ShaderStage::Vertex, kSpvLitStandInVert, sizeof kSpvLitStandInVert},
        {kLitFirst + kLitWorldFrag, gpu::ShaderStage::Fragment, kSpvLitWorldFrag, sizeof kSpvLitWorldFrag},
        {kLitFirst + kLitWorldCutoutFrag, gpu::ShaderStage::Fragment, kSpvLitWorldCutoutFrag, sizeof kSpvLitWorldCutoutFrag},
        {kLitFirst + kLitWorldFringeFrag, gpu::ShaderStage::Fragment, kSpvLitWorldFringeFrag, sizeof kSpvLitWorldFringeFrag},
        {kLitFirst + kLitObjectVert, gpu::ShaderStage::Vertex, kSpvLitObjectVert, sizeof kSpvLitObjectVert},
        {kLitFirst + kLitObjectFrag, gpu::ShaderStage::Fragment, kSpvLitObjectFrag, sizeof kSpvLitObjectFrag},
        {kLitFirst + kLitObjectCutoutFrag, gpu::ShaderStage::Fragment, kSpvLitObjectCutoutFrag, sizeof kSpvLitObjectCutoutFrag},
        {kLitFirst + kLitObjectFringeFrag, gpu::ShaderStage::Fragment, kSpvLitObjectFringeFrag, sizeof kSpvLitObjectFringeFrag},
        {kCutFirst + kCutWorldVert, gpu::ShaderStage::Vertex, kSpvCutWorldVert, sizeof kSpvCutWorldVert},
        {kCutFirst + kCutTerrainVert, gpu::ShaderStage::Vertex, kSpvCutTerrainVert, sizeof kSpvCutTerrainVert},
        {kCutFirst + kCutStandInVert, gpu::ShaderStage::Vertex, kSpvCutStandInVert, sizeof kSpvCutStandInVert},
        {kCutFirst + kCutObjectVert, gpu::ShaderStage::Vertex, kSpvCutObjectVert, sizeof kSpvCutObjectVert},
        {kCastFirst + kCastTerrainVert, gpu::ShaderStage::Vertex, kSpvCastTerrainVert, sizeof kSpvCastTerrainVert},
        {kCastFirst + kCastFrag, gpu::ShaderStage::Fragment, kSpvCastFrag, sizeof kSpvCastFrag},
        {kCastFirst + kCastCutoutFrag, gpu::ShaderStage::Fragment, kSpvCastCutoutFrag, sizeof kSpvCastCutoutFrag},
    };
    gpu::ShaderTable table;
    table.blobs = blobs;
    table.count = std::size(blobs);
    std::string error = "no device";
    static std::mutex queue;  // (the device wants one; the window's renderer submits from this same thread)
    g_gpu.device = evk::create_gpu_device(evk::gpu_context_from_rac_vk(&queue));
    if (g_gpu.device == nullptr || !g_gpu.device->init(table, kSlots + 1, error)) {
        std::fprintf(stderr, "[native world] %s\n", error.c_str());
        g_gpu.device.reset();
        g_gpu.failed = true;
        return false;
    }
    g_gpu.device->begin_slot(kUploadSlot);  // (its own images made ready here: the first to draw may be inside the game's rendering)
    g_gpu.device->submit_slot(kUploadSlot);
    g_gpu.device->wait_slot(kUploadSlot);
    g_gpu.renderer = std::make_unique<WorldRenderer>(*g_gpu.device, 1, kSlots);
    g_gpu.objects = std::make_unique<ObjectRenderer>(*g_gpu.device, 1, kObjectVert, kSlots);
    g_gpu.panel_objects = std::make_unique<ObjectRenderer>(*g_gpu.device, 1, kObjectVert, kSlots);
    g_gpu.sky = std::make_unique<SkyRenderer>(*g_gpu.device, kSkyFirst, kSlots);
    g_gpu.effects = std::make_unique<EffectRenderer>(*g_gpu.device, kEffectFirst, kSlots);
    g_gpu.surfaces = std::make_unique<SurfaceRenderer>(*g_gpu.device, kSurfaceFirst, kSlots);
    g_gpu.ui = std::make_unique<UiRenderer>(*g_gpu.device, kUiFirst, kSlots);
    g_gpu.renderer->set_cut(kCutFirst), g_gpu.objects->set_cut(kCutFirst);
    g_gpu.shadows = std::make_unique<ShadowRenderer>(*g_gpu.device, kShadowFirst, kSlots);
    return true;
}
#endif

// The sky as it is drawn: the level's, and this frame's parts and stars
struct LiveSky {
    bool on = false;  // the game's passes are noted
    uint64_t sum = 0;
    bool loaded = false, failed = false;
    std::vector<gpu::Image*> images;
    SkyFrame frame;
} g_sky;
void drop_sky() {
    for (gpu::Image* i : g_sky.images)
        if (i != nullptr) g_gpu.device->destroy(i);
    g_sky.images.clear();
    g_sky.loaded = false;
}
void update_sky() {
    static const bool off = std::getenv("RAC1_NATIVE_SKY") != nullptr && std::atoi(std::getenv("RAC1_NATIVE_SKY")) == 0;
    LiveSky& s = g_sky;
    if (off) return;
    if (!s.on) sky_install(), s.on = true;
    s.frame = g_render_sky ? sky_frame() : SkyFrame{};
    if (const uint64_t sum = sky_sum(); sum != s.sum) s.sum = sum, s.loaded = s.failed = false;  // (its images go when the next one's come)
}

// The effects as they are drawn
enum class Mode : uint8_t { Off, Draw, Check };
struct LiveEffects {
    bool on = false;  // the game's passes are noted
    uint64_t sum = 0;
    bool loaded = false, failed = false;
    std::vector<gpu::Image*> images;
    std::vector<uint32_t> px;         // (the textures kept for the check: the particles', the quads')
    std::vector<EffectTexels> texels;
    std::vector<EffectQuad> all;      // the frame's: the game's own particles and quads, then those for a wider view
    std::vector<uint8_t> strange;     // of each
    uint32_t first[2][2] = {}, count[2][2] = {};  // [widened][kind]
    uint32_t unknown[2] = {};
    uint64_t given = ~0ull;           // the window's frame the device has them of
    bool good = false;                // it took them
    uint64_t frames = 0, drawn = 0, refused = 0;
} g_effects;
bool asked_to_draw() {
    static const bool on = [] {
        const char* mode = std::getenv("RAC1_NATIVE_WORLD");
        return mode != nullptr && std::strcmp(mode, "draw") == 0;
    }();
    return on;
}
Mode effects_mode() {
    static const Mode m = [] {
        const char* e = std::getenv("RAC1_NATIVE_EFFECTS");
        if (!asked_to_draw()) return Mode::Off;  // (the world is the game's)
        return e == nullptr ? Mode::Draw : std::string(e) == "check" ? Mode::Check : std::atoi(e) != 0 ? Mode::Draw : Mode::Off;
    }();
    return m;
}
void drop_effects() {
    for (gpu::Image* i : g_effects.images) g_gpu.device->destroy(i);
    g_effects.images.clear();
    g_effects.loaded = false;
}
void update_effects() {
    LiveEffects& p = g_effects;
    if (effects_mode() == Mode::Off && !surfaces_wanted()) return;
    if (!p.on) effects_install(), p.on = true;
    if (effects_mode() == Mode::Off) return;  // (the surfaces ask for the textures between two alone)
    p.all.clear(), p.strange.clear();
    for (const int wide : {0, 1}) {
        const Effects& e = effects(wide != 0);
        p.unknown[wide] = e.unknown;
        for (const int kind : {0, 1}) {
            const std::vector<EffectQuad>& from = kind == 0 ? e.particles : e.quads;
            p.first[wide][kind] = static_cast<uint32_t>(p.all.size()), p.count[wide][kind] = static_cast<uint32_t>(from.size());
            p.all.insert(p.all.end(), from.begin(), from.end());
        }
        p.strange.resize(p.first[wide][1], 0);
        p.strange.insert(p.strange.end(), e.strange.begin(), e.strange.end());
    }
    if (const uint64_t sum = effect_textures_sum(); sum != p.sum) p.sum = sum, p.loaded = p.failed = false;
}

// The surfaces' textures, made as the game comes to them
struct LiveSurfaces {
    struct Image {
        gpu::Image* image = nullptr;
        uint64_t frame = 0;  // the window's it was last drawn in
        bool failed = false;
    };
    std::map<uint64_t, Image> images;  // by the game's number for its texels
    std::vector<EffectTexture> textures;  // the frame's
    uint64_t given = ~0ull;               // the window's frame the renderer holds
    uint64_t frames = 0, drawn = 0, made = 0;
    std::map<std::string, uint64_t> refused;
} g_surfaces;
void drop_surfaces() {
    for (auto& [key, i] : g_surfaces.images) g_gpu.device->destroy(i.image);
    g_surfaces.images.clear();
}

// The interface's
struct LiveUi {
    struct Image {
        gpu::Image* image = nullptr;
        uint64_t frame = 0;  // the window's it was last drawn in
        bool twice = false;  // its alpha is 255 = 1, as no other's: its vertices' twice as much
    };
    std::map<uint64_t, Image> images;  // by the game's number for its texels
    struct Panel {  // a picture of the game's renderer as a texture of ours
        gpu::Image* image = nullptr;
        VkImageView view = VK_NULL_HANDLE;
        std::unique_ptr<VkImageLayout> layout;  // (as it is whenever it is drawn from)
        uint64_t frame = 0;
    };
    std::map<const void*, Panel> panels;  // by VkImage
    std::vector<Panel> gone;              // until no frame still running has them
    uint64_t given = ~0ull;            // the window's frame the renderer holds
    uint64_t frames = 0, drawn = 0, made = 0;
    std::map<std::string, uint64_t> refused;  // triangles
} g_ui;
void drop_panel(LiveUi::Panel& p) {
    if (p.image != nullptr) g_gpu.device->destroy(p.image);
    if (p.view != VK_NULL_HANDLE) vkDestroyImageView(evk::device(), p.view, nullptr);
    p = {};
}
void drop_ui() {
    for (auto& [key, i] : g_ui.images)
        if (i.image != nullptr) g_gpu.device->destroy(i.image);
    g_ui.images.clear();
    for (auto& [key, p] : g_ui.panels) g_ui.gone.push_back(std::move(p));
    g_ui.panels.clear();
    for (LiveUi::Panel& p : g_ui.gone) drop_panel(p);
    g_ui.gone.clear();
}
// A picture of the game's renderer as a texture. Null: it cannot be
gpu::Image* panel_image(const void* native, uint32_t w, uint32_t h) {
    LiveUi::Panel& p = g_ui.panels[native];
    p.frame = evk::frame_number();
    if (p.image != nullptr) return p.image;
    VkImageViewCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ci.image = reinterpret_cast<VkImage>(const_cast<void*>(native));
    ci.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    ci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (p.view == VK_NULL_HANDLE && vkCreateImageView(evk::device(), &ci, nullptr, &p.view) != VK_SUCCESS) return nullptr;
    p.layout = std::make_unique<VkImageLayout>(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const evk::GpuSharedImage shared{ci.image, p.view, p.layout.get()};
    return p.image = g_gpu.device->wrap_image(gpu::ImageKind::Texture, w, h, &shared);
}

#if defined(__WIIU__)
constexpr uint64_t kUploadStep = 2ull << 20;  // (make_array's: so many bytes at a time, or one layer)
#endif
// An array's layers, each with its mips, one after another in `px`. Null: no memory
gpu::Image* make_array(uint32_t w, uint32_t h, uint32_t layers, uint32_t mips, const std::vector<uint32_t>& px) {
    gpu::Device& d = *g_gpu.device;
    gpu::Image* image = d.make_image(gpu::ImageKind::Texture, w, h, layers, mips);
#if defined(__WIIU__)
    // (a few layers at a time: their staging and the device's linear copy are each as much memory again, and there is little)
    uint64_t one = 0;
    for (uint32_t l = 0; l < mips; ++l) one += static_cast<uint64_t>(4) * (w >> l) * (h >> l);
    const auto step = static_cast<uint32_t>(std::clamp<uint64_t>(kUploadStep / std::max<uint64_t>(one, 1), 1, std::max(layers, 1u)));
    gpu::Buffer* some = d.make_buffer(gpu::BufferKind::Staging, one * step);
    if (image == nullptr || some == nullptr || px.size() * 4 < one * layers) {
        if (image != nullptr) d.destroy(image);
        if (some != nullptr) d.destroy(some);
        return nullptr;
    }
    for (uint32_t first = 0; first < layers; first += step) {
        const uint32_t n = std::min(step, layers - first);
        std::memcpy(some->ptr, px.data() + one / 4 * first, one * n);
        d.begin_slot(kUploadSlot);
        uint64_t from = 0;
        for (uint32_t layer = first; layer < first + n; ++layer)
            for (uint32_t l = 0; l < mips; ++l) {
                d.upload_image(image, layer, l, some, from);
                from += static_cast<uint64_t>(4) * (w >> l) * (h >> l);
            }
        d.sample(image);
        d.submit_slot(kUploadSlot);
        d.wait_slot(kUploadSlot);
    }
    d.destroy(some);
    return image;
#endif
    gpu::Buffer* staging = d.make_buffer(gpu::BufferKind::Staging, px.size() * 4);
    if (image == nullptr || staging == nullptr) {
        if (image != nullptr) d.destroy(image);
        if (staging != nullptr) d.destroy(staging);
        return nullptr;
    }
    std::memcpy(staging->ptr, px.data(), px.size() * 4);
    d.begin_slot(kUploadSlot);
    uint64_t at = 0;
    for (uint32_t layer = 0; layer < layers; ++layer)
        for (uint32_t l = 0; l < mips; ++l) {
            d.upload_image(image, layer, l, staging, at);
            at += static_cast<uint64_t>(4) * (w >> l) * (h >> l);
        }
    d.sample(image);
    d.submit_slot(kUploadSlot);
    d.wait_slot(kUploadSlot);
    d.destroy(staging);
    return image;
}
bool upload(Capture& c) {
    for (size_t i = 0; i < c.mesh.arrays.size(); ++i) {
        TexArray& a = c.mesh.arrays[i];
        a.image = make_array(a.w, a.h, static_cast<uint32_t>(a.textures.size()), c.mips[i], c.texels[i]);
        if (a.image == nullptr) return false;
    }
    return true;
}

void write_ppm(const std::string& path, int w, int h, const std::vector<uint8_t>& rgba) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) return;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    std::vector<uint8_t> rgb;
    rgb.reserve(rgba.size() / 4 * 3);
    for (size_t i = 0; i + 3 < rgba.size(); i += 4) rgb.insert(rgb.end(), {rgba[i], rgba[i + 1], rgba[i + 2]});
    std::fwrite(rgb.data(), 1, rgb.size(), f);
    std::fclose(f);
}

constexpr float kEmpty[4] = {1.0f, 0.0f, 1.0f, 1.0f};  // where no world is

struct Shot {
    std::vector<uint8_t> colour;  // R G B A, from the first row down
    std::vector<float> depth;     // as the depth buffer holds it
};
template <class T>
void turn_over(std::vector<T>& v, size_t row, size_t rows) {  // (the game's pictures have their first row at the bottom)
    for (size_t y = 0; y < rows / 2; ++y)
        std::swap_ranges(v.begin() + static_cast<std::ptrdiff_t>(y * row), v.begin() + static_cast<std::ptrdiff_t>((y + 1) * row),
                         v.begin() + static_cast<std::ptrdiff_t>((rows - 1 - y) * row));
}

// a picture of its own, of the formats of the game's, that `draw` draws in the game's frame
bool picture(int w, int h, const std::function<bool()>& draw, Shot& out) {
    evk::GpuImage colour{}, depth{};
    const auto& now = evk::current_target();
    const VkFormat cf = now.color_view != VK_NULL_HANDLE ? now.color_format : evk::color_format();
    const uint32_t uw = static_cast<uint32_t>(w), uh = static_cast<uint32_t>(h);
    if (cf != VK_FORMAT_R8G8B8A8_UNORM) {
        std::fprintf(stderr, "[native world] the game's picture is not RGBA8 (format %d): not compared\n", static_cast<int>(cf));
        return false;
    }
    evk::create_image(uw, uh, cf, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, colour);
    evk::create_image(uw, uh, evk::depth_stencil_format(), VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                      VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, depth);
    int vp[4];
    evk::get_viewport(vp);
    evk::end_rendering();
    evk::transition_image(evk::cmd(), colour, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    evk::transition_image(evk::cmd(), depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    evk::RenderTarget rt{};
    rt.color_view = colour.view;
    rt.color_format = cf;
    rt.depth_view = depth.view;
    rt.depth_format = depth.format;
    rt.stencil_view = depth.view;
    rt.width = uw;
    rt.height = uh;
    evk::push_target(rt, true, kEmpty, true, 1.0f, true, 0);
    evk::set_viewport(0, 0, w, h);
    const bool ok = draw();
    evk::pop_target();
    evk::set_viewport(vp[0], vp[1], vp[2], vp[3]);
    const size_t pixels = static_cast<size_t>(w) * static_cast<size_t>(h);
    out.colour.resize(4 * pixels);
    out.depth.resize(pixels);
    evk::read_image_rgba(colour, w, h, out.colour.data());
    evk::read_image_region(depth, VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, w, h, 4, out.depth.data(), 0);
    if (depth.format == VK_FORMAT_D24_UNORM_S8_UINT)
        for (float& d : out.depth) {
            uint32_t v;
            std::memcpy(&v, &d, 4);
            d = static_cast<float>(v & 0xffffff) / 16777215.0f;
        }
    evk::destroy_image(colour);
    evk::destroy_image(depth);
    turn_over(out.colour, 4 * static_cast<size_t>(w), static_cast<size_t>(h));
    turn_over(out.depth, static_cast<size_t>(w), static_cast<size_t>(h));
    return ok;
}

struct Rect4 {
    int x, y, w, h;
};
// The engine's draws in the game's rendering of now, in the viewport `at`, with the memory of `slot` (`fresh`: its first use since
// the GPU was done with it). `before` outside of the rendering
// (`nearest`: the depth of what is nearest; `cut`: of `at`, all that is drawn into)
#if defined(__WIIU__)
bool in_game(const Rect4& at, int slot, bool fresh, const std::function<bool()>& before, const std::function<bool()>& draw, float nearest = 0.0f, const Rect4* cut = nullptr) {
    gpu::Device& d = *g_gpu.device;
    if (g_wiiu_target == nullptr) return false;
    if (fresh) d.wait_slot(slot);  // (`before` writes what the GPU may still read of the frame that had it)
    if (!before()) return false;
    d.begin_external(g_wiiu_target, slot, fresh);  // (the game's buffers: its viewport's y from the bottom, as the device's)
    bool ok = d.join_rendering(0, 0, 0);
    if (ok) {
        d.set_viewport(static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.w), static_cast<float>(at.h), nearest, 1.0f);
        const Rect4& in = cut != nullptr ? *cut : at;
        const int x0 = std::max(in.x, 0), y0 = std::max(in.y, 0);
        d.set_scissor({x0, y0, static_cast<uint32_t>(std::max(in.x + in.w - x0, 0)), static_cast<uint32_t>(std::max(in.y + in.h - y0, 0))});
        ok = draw();
        d.leave_rendering();
    }
    d.end_external();
    return ok;
}
#else
bool in_game(const Rect4& at, int slot, bool fresh, const std::function<bool()>& before, const std::function<bool()>& draw, float nearest = 0.0f, const Rect4* cut = nullptr) {
    gpu::Device& d = *g_gpu.device;
    if (!before()) return false;
    evk::ensure_rendering();
    const evk::RenderTarget& rt = evk::current_target();
    d.begin_external(evk::cmd(), slot, fresh);
    bool ok = d.join_rendering(static_cast<uint32_t>(rt.color_format), static_cast<uint32_t>(rt.depth_format),
                               static_cast<uint32_t>(rt.stencil_view != VK_NULL_HANDLE ? rt.depth_format : VK_FORMAT_UNDEFINED));
    if (ok) {
        d.set_viewport(static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.w), static_cast<float>(at.h), nearest, 1.0f);
        const Rect4& in = cut != nullptr ? *cut : at;
        const int x0 = std::max(in.x, 0), y0 = std::max(in.y, 0);
        d.set_scissor({x0, y0, static_cast<uint32_t>(std::max(in.x + in.w - x0, 0)), static_cast<uint32_t>(std::max(in.y + in.h - y0, 0))});
        ok = draw();
        d.leave_rendering();
    }
    d.end_external();
    evk::end_rendering();  // (what the game's renderer knows of the command buffer's state is no longer so: it starts again)
    return ok;
}
#endif
// The box a cascade's map is of, from what its readers are given (world to texture coordinates and depth)
CastView cast_view(const float m[16]) {
    const auto row = [&](int r, Vec3& unit) {
        const double x = m[r], y = m[4 + r], z = m[8 + r], n = std::sqrt(x * x + y * y + z * z);
        unit = {static_cast<float>(x / n), static_cast<float>(y / n), static_cast<float>(z / n)};
        return n;
    };
    CastView c;
    Vec3 from;
    const double x = row(0, c.right), y = row(1, c.up), z = row(2, from);
    c.to_sun = {-from.x, -from.y, -from.z};
    c.rows_up = true;
    c.side = static_cast<float>(0.5 / x);
    c.towards = c.away = static_cast<float>(0.5 / z);
    const double a = (0.5 - m[12]) / x, b = (0.5 - m[13]) / y, d = (0.5 - m[14]) / z;
    c.at = {static_cast<float>(c.right.x * a + c.up.x * b + from.x * d), static_cast<float>(c.right.y * a + c.up.y * b + from.y * d),
            static_cast<float>(c.right.z * a + c.up.z * b + from.z * d)};
    return c;
}
// A map of the sun's of its own, `side` texels: `draw` draws into it
bool depth_picture(int side, const std::function<bool()>& draw, std::vector<float>& out) {
    evk::GpuImage map{};
    const auto n = static_cast<uint32_t>(side);
    evk::create_image(n, n, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, map);
    int vp[4];
    evk::get_viewport(vp);
    evk::end_rendering();
    evk::transition_image(evk::cmd(), map, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    evk::RenderTarget rt{};
    rt.depth_view = map.view, rt.depth_format = VK_FORMAT_D32_SFLOAT;
    rt.width = rt.height = n;
    evk::set_viewport(0, 0, side, side);
    evk::set_scissor(false);
    evk::push_target(rt, false, nullptr, true, 1.0f, false, 0);
    const bool ok = draw();
    evk::pop_target();
    evk::set_viewport(vp[0], vp[1], vp[2], vp[3]);
    out.resize(static_cast<size_t>(side) * static_cast<size_t>(side));
    evk::read_image_region(map, VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, side, side, 4, out.data(), 0);
    evk::destroy_image(map);
    return ok;
}
// RAC1_NATIVE_WORLD=check: each cascade's map drawn by the game and by the engine, texel by texel. `before`, `cast`: the engine's
// `explain`: says what is along a line towards the sun (a point on it), for a few texels where the two differ
void check_casters(const char* what, bool mobys, const std::function<bool()>& before, const std::function<bool(const CastView&)>& cast,
                   const std::function<void(const CastView&, const Vec3&)>& explain = {}) {
    if (!g_sun.light.on || g_sun.light.cascade_count == 0) return;
    if (g_sun.cast == nullptr) {
        std::printf("[native casters] frame %llu, %s: not all of the game's are made (RAC1_SHADOW_CACHE=0 makes them every frame)\n", static_cast<unsigned long long>(g_frame), what);
        return;
    }
    for (uint32_t k = 0; k < g_sun.light.cascade_count; ++k) {
        CastView c = cast_view(g_sun.light.cascades[k].to_map);
        // how far along the sun a depth of each map is; the engine's starts where the game cuts what casts
        const float middle = c.at.x * c.to_sun.x + c.at.y * c.to_sun.y + c.at.z * c.to_sun.z;
        const float game_top = middle + c.towards, game_deep = c.towards + c.away;
        c.towards = std::min(c.towards, g_sun.cut - middle);
        const float top = middle + c.towards, deep = c.towards + c.away;
        const int side = g_sun.res[k];
        std::vector<float> game, engine;
        depth_picture(side, [&] { return g_sun.cast(static_cast<int>(k), mobys), true; }, game);
        const bool ok = depth_picture(side, [&] { return in_game({0, 0, side, side}, 0, true, before, [&] { return cast(c); }); }, engine);
        uint64_t both = 0, missing = 0, extra = 0, near = 0, far = 0, nearer = 0;  // (nearer: of the far, the engine's nearer to the sun)
        std::vector<size_t> odd[3];  // (the game's alone, the engine's alone, another depth)
        double sum = 0;
        constexpr int kOut = 512;  // (the picture: grey where they agree, red the game's alone, green the engine's alone, blue another depth)
        const int step = std::max(side / kOut, 1), w = side / step;
        std::vector<uint8_t> rgba(4 * static_cast<size_t>(w) * static_cast<size_t>(w), 0);
        for (size_t i = 0; i < game.size(); ++i) {
            const bool a = game[i] < 1.0f, b = engine[i] < 1.0f;
            if (!a && !b) continue;
            const size_t at = 4 * (i / static_cast<size_t>(side) / static_cast<size_t>(step) * static_cast<size_t>(w) + i % static_cast<size_t>(side) / static_cast<size_t>(step));
            if (at + 3 >= rgba.size()) continue;
            uint8_t* p = &rgba[at];
            if (a != b) {
                odd[a ? 0 : 1].push_back(i);
                (a ? missing : extra) += 1;
                p[a ? 0 : 1] = 255;
                continue;
            }
            const float apart = (top - engine[i] * deep) - (game_top - game[i] * game_deep), d = std::fabs(apart);
            if (d > 0.5f) odd[2].push_back(i), nearer += apart > 0;
            ++both, sum += d, near += d > 0.05f, far += d > 0.5f;
            if (d > 0.05f) p[2] = 255;
            for (int j = 0; j < 3; ++j) p[j] = std::max(p[j], static_cast<uint8_t>(90));
        }
        const auto share = [&](uint64_t n) { return 100.0 * static_cast<double>(n) / static_cast<double>(game.size()); };
        std::printf("[native casters] frame %llu, %s, cascade %u, %d texels of %.3f: both %.3f %%, only the game's %.4f %%, only the engine's %.4f %%; apart on average %.4f, over 0.05 %.4f %%, "
                    "over 0.5 %.4f %% (the engine nearer to the sun in %.4f %%)%s\n", static_cast<unsigned long long>(g_frame), what, k, side, 2 * c.side / static_cast<float>(side), share(both), share(missing), share(extra),
                    both == 0 ? 0.0 : sum / static_cast<double>(both), share(near), share(far), share(nearer), ok ? "" : "; NOT DRAWN");
        write_ppm("native_cast_" + std::string(what) + std::to_string(g_frame) + "_" + std::to_string(k) + ".ppm", w, w, rgba);
        for (int kind = 0; kind < 3 && explain; ++kind)
            for (size_t n = 0; n < 4 && odd[kind].size() > static_cast<size_t>(side); ++n) {
                const size_t i = odd[kind][odd[kind].size() * (2 * n + 1) / 8];
                const float x = (2 * (static_cast<float>(i % static_cast<size_t>(side)) + 0.5f) / static_cast<float>(side) - 1) * c.side;
                const float y = (2 * (static_cast<float>(i / static_cast<size_t>(side)) + 0.5f) / static_cast<float>(side) - 1) * c.side;
                std::printf("[native casters]   cascade %u, %s: the game at %.2f, the engine at %.2f (the map from %.2f to %.2f, the cut %.2f)\n", k,
                            kind == 0 ? "only the game's" : kind == 1 ? "only the engine's" : "another depth", game_top - game[i] * game_deep, top - engine[i] * deep, middle - c.away, game_top, g_sun.cut);
                explain(c, {c.at.x + c.right.x * x + c.up.x * y, c.at.y + c.right.y * x + c.up.y * y, c.at.z + c.right.z * x + c.up.z * y});
            }
    }
}
// What of a level is along a line towards the sun: each instance's triangles there, the nearest to the sun first (none past `most`)
void along_the_sun(const Capture& c, const CastView& map, const Vec3& from, float most = INFINITY) {
    const auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    struct Hit {
        float at;
        std::string what;
    };
    std::vector<Hit> hits;
    const float fx = dot(from, map.right), fy = dot(from, map.up);
    for (size_t ci = 0; ci < c.classes.size(); ++ci) {
        const WorldClass& cls = c.classes[ci];
        for (uint32_t i = cls.first_instance; i < cls.first_instance + cls.instance_count; ++i) {
            const WorldInstance& in = c.instances[i];
            const float dx = dot(in.bounds.centre, map.right) - fx, dy = dot(in.bounds.centre, map.up) - fy;
            const bool in_sphere = dx * dx + dy * dy <= in.bounds.radius * in.bounds.radius;
            for (int part = 0; part < (cls.kind == WorldKind::Shrub ? 1 : 3); ++part) {
                const Mesh::Span& s = c.mesh.meshes[cls.mesh].part[part];
                for (uint32_t r = s.first; r < s.first + s.count; ++r) {
                    const Range& range = c.mesh.ranges[r];
                    for (uint32_t q = range.first_index; q + 2 < range.first_index + range.index_count; q += 3) {
                        float px[3], py[3], pz[3];
                        for (uint32_t v = 0; v < 3; ++v) {
                            const size_t at = static_cast<size_t>(static_cast<int64_t>(c.mesh.indices[q + v]) + range.vertex_base);
                            Vec3 p;
                            if (cls.kind == WorldKind::Terrain) p = c.mesh.terrain[at].pos;
                            else {
                                const Vec3 m = c.mesh.vertices[at].pos;
                                const Placement& w = c.placements[i];
                                p = {w.ax.x * m.x + w.ay.x * m.y + w.az.x * m.z + w.pos.x, w.ax.y * m.x + w.ay.y * m.y + w.az.y * m.z + w.pos.y, w.ax.z * m.x + w.ay.z * m.y + w.az.z * m.z + w.pos.z};
                            }
                            px[v] = dot(p, map.right) - fx, py[v] = dot(p, map.up) - fy, pz[v] = dot(p, map.to_sun);
                        }
                        const float a = px[1] * py[2] - px[2] * py[1], b = px[2] * py[0] - px[0] * py[2], d = px[0] * py[1] - px[1] * py[0], all = a + b + d;
                        if (all == 0 || !((a >= 0 && b >= 0 && d >= 0) || (a <= 0 && b <= 0 && d <= 0))) continue;
                        char line[240];
                        std::snprintf(line, sizeof line, "%s class %zu%s instance %u part %d%s, sphere %.1f %.1f %.1f radius %.1f%s%s, distance %.0f (class %.0f), switch %.1f, lod %.0f %.0f %.0f",
                                      cls.kind == WorldKind::Tie ? "tie" : cls.kind == WorldKind::Shrub ? "shrub" : "terrain", ci, cls.hidden ? " HIDDEN" : "", i - cls.first_instance, part,
                                      range.surface == Surface::Opaque ? "" : range.surface == Surface::Cutout ? " cutout" : " blend", in.bounds.centre.x, in.bounds.centre.y, in.bounds.centre.z,
                                      in.bounds.radius, in_sphere ? "" : " NOT IN IT",
                                      cls.kind != WorldKind::Shrub && in.zone < c.zones.size() && (c.zones[in.zone] & in.zone_groups) == 0 ? ", its zone not seen" : "", in.distance, cls.max_distance, in.far_switch, cls.lod[0], cls.lod[1], cls.lod[2]);
                        if (const float at = (a * pz[0] + b * pz[1] + d * pz[2]) / all; at <= most) hits.push_back({at, line});
                    }
                }
            }
        }
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.at > b.at; });
    for (size_t i = 0; i < std::min<size_t>(hits.size(), 8); ++i) std::printf("[native casters]      %.2f %s\n", hits[i].at, hits[i].what.c_str());
}
// The first of a window's frame to draw: what the device kept for the slot's last one is let go
bool first_of_frame() {
    static uint64_t begun = ~0ull;
    return std::exchange(begun, evk::frame_number()) != evk::frame_number();
}
std::string account(size_t seen, const WorldRenderer::Stats& s) {
    char line[160];
    std::snprintf(line, sizeof line, "%zu things seen, %u draws, %u instances, %llu triangles, %u not drawn", seen, s.draws, s.instances,
                  static_cast<unsigned long long>(s.triangles), s.not_drawn);
    return line;
}

std::vector<Texture> textures_of(const Capture& c) {
    std::vector<Texture> textures;
    const std::vector<uint32_t> first = first_glows(c.mesh.arrays);
    for (const auto& [array, clamp] : c.mesh.textures)
        textures.push_back({c.mesh.arrays[static_cast<size_t>(array)].image, {1, 1, static_cast<uint8_t>(clamp & 1), static_cast<uint8_t>(clamp >> 1 & 1)}, first[static_cast<size_t>(array)]});
    return textures;
}
void drop_textures(Capture& c) {
    for (TexArray& a : c.mesh.arrays) {
        if (a.image != nullptr) g_gpu.device->destroy(a.image);
        a.image = nullptr;
    }
}
uint32_t g_generation = 0;  // of the levels the renderer was given

// The frame's view of the captured level
View view_for(const Capture& c, const float view_proj[16], uint32_t fog_colour) {
    View view = view_of(view_proj);
    view.near_z = c.near_z;
    view.draw_distance = view.lod_distance = mrp_lod_scale(g_mrp_lod);
    view.zones = c.zones;
    view.fog_colour = {static_cast<float>(fog_colour & 255) / 255.0f, static_cast<float>(fog_colour >> 8 & 255) / 255.0f, static_cast<float>(fog_colour >> 16 & 255) / 255.0f};
    if (c.fog[0] < 0.0f) {
        view.fog_near = (c.fog[2] - c.fog[1]) / c.fog[0];
        view.fog_far = (c.fog[3] - c.fog[1]) / c.fog[0];
        view.fog_near_clear = c.fog[2];
        view.fog_far_clear = c.fog[3];
    }
    return view;
}
// The mobys' program takes the same line up to a colour whole (min(.., 255), micro 0x22d), where the world's stops at the level's nearest
View view_for_mobys(const Capture& c, View view) {
    if (c.fog[0] < 0.0f) {
        view.fog_near = (1.0f - c.fog[1]) / c.fog[0];
        view.fog_near_clear = 1.0f;
    }
    return view;
}

bool engine_picture(Capture& c, int w, int h, const View& view, Shot& out, std::string& note) {
    const std::vector<Texture> textures = textures_of(c);
    const WorldLevel level{c.classes, c.instances, c.placements, c.boxes, ++g_generation};
    const WorldMeshes meshes{c.mesh.vertices, c.mesh.terrain, c.mesh.indices, c.mesh.ranges, c.mesh.meshes, textures, c.stand_ins, c.colours};
    if (!g_gpu.renderer->load(level, meshes, note)) return false;
    DrawList list;
    cull_world(level, view, list);
    const bool ok = picture(w, h, [&] {
        return in_game({0, 0, w, h}, 0, true, [&] {
            g_gpu.renderer->begin_frame(0, {}, c.wind);
            give_sun(*g_gpu.renderer, glows_of(c.mesh.arrays, false));
            return true;
        }, [&] { return g_gpu.renderer->draw(view, list); });
    }, out);
    note = account(list.visible, g_gpu.renderer->stats());
    check_casters("world", false, [&] { return g_gpu.renderer->begin_frame(0, {}, c.wind), true; }, [&](const CastView& map) {
        cull_casters(level, view, map, list);
        return g_gpu.renderer->cast(map, view, list, kCastFirst);
    }, [&](const CastView& map, const Vec3& from) { along_the_sun(c, map, from); });
    return ok;
}

// how far apart the two pictures are: the pixels where only one has the world, and how the others' colours differ
std::string compare(const Shot& game, const Shot& engine, const View& view) {
    const std::vector<uint8_t>&a = game.colour, &b = engine.colour;
    uint64_t pixels = 0, missing = 0, extra = 0, both = 0, over16 = 0, over48 = 0, sum = 0, deep = 0;
    auto empty = [](const uint8_t* p) { return p[0] == 255 && p[1] == 0 && p[2] == 255; };
    for (size_t i = 0; i + 3 < a.size() && i + 3 < b.size(); i += 4, ++pixels) {
        const bool ea = empty(&a[i]), eb = empty(&b[i]);
        missing += !ea && eb;
        extra += ea && !eb;
        if (ea || eb) continue;
        ++both;
        // (how far each thinks the thing is: more than a thousandth of the way apart)
        const float za = view.depth.offset / (game.depth[i / 4] - view.depth.scale), zb = view.depth.offset / (engine.depth[i / 4] - view.depth.scale);
        deep += std::fabs(za - zb) > 0.001f * std::fabs(za);
        int most = 0;
        for (size_t c = 0; c < 3; ++c) {
            const int d = std::abs(a[i + c] - b[i + c]);
            most = std::max(most, d);
            sum += static_cast<uint64_t>(d);
        }
        over16 += most > 16;
        over48 += most > 48;
    }
    auto share = [](uint64_t n, uint64_t of) { return of == 0 ? 0.0 : 100.0 * static_cast<double>(n) / static_cast<double>(of); };
    char line[240];
    std::snprintf(line, sizeof line, "only the game's %.3f %%, only the engine's %.3f %%; where both: mean difference %.2f of 255, over 16 %.2f %%, over 48 %.2f %%, another depth %.2f %%",
                  share(missing, pixels), share(extra, pixels), both == 0 ? 0.0 : static_cast<double>(sum) / (3.0 * static_cast<double>(both)), share(over16, both),
                  share(over48, both), share(deep, both));
    return line;
}
void report(const char* what, uint64_t frame, int level, int w, int h, const std::string& note, const View& view, const Shot* game, const Shot* engine) {
    const std::string name = std::string("native_") + what + "_" + std::to_string(frame);
    if (game != nullptr) write_ppm(name + "_game.ppm", w, h, game->colour);
    if (engine != nullptr) write_ppm(name + "_engine.ppm", w, h, engine->colour);
    std::printf("[native %s] frame %llu, level %d, %dx%d: %s\n", what, static_cast<unsigned long long>(frame), level, w, h, note.c_str());
    if (game != nullptr && engine != nullptr) std::printf("[native %s] frame %llu: %s\n", what, static_cast<unsigned long long>(frame), compare(*game, *engine, view).c_str());
    std::fflush(stdout);
}

struct Last {  // the last world checked: the mobys of the same frame take its camera and fog
    uint64_t frame = ~0ull;
    int level = -1;
    View view;
} g_last;

// ---- the mobys ----
struct MobyMeshes {
    std::vector<TexArray> arrays;                // (textures: (0, index); index -1: white; + kNoAlpha: its alpha left out)
    std::map<std::tuple<int, bool, float, float, int, float, float, float>, Tex> tex;  // by level texture, with its alpha or not, its glow
    std::map<std::tuple<int, int, int, int>, uint16_t> texture_of;
    std::vector<std::tuple<int, int, int, int>> textures;  // (array, clamp u, clamp v, linear)
    std::vector<ObjectVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<Range> ranges;
    std::vector<Mesh> models;
    std::vector<uint8_t> in_order;  // by model: drawn whole, its parts as the game has them (a lamp's beam, then its glass over it)
    std::map<int, uint32_t> levels;  // by level texture: how many of its mips are its own
    uint32_t no_matrix = 0, weights = 0, functions = 0;  // what the converter could not take as it is
};
constexpr int kNoAlpha = 1 << 20;

Tex moby_texture(MobyMeshes& m, const std::vector<mrp::Texture>& all, int index, bool alpha, const Shine& s) {
    if (index >= 0 && (static_cast<size_t>(index) >= all.size() || !whole(all[static_cast<size_t>(index)]))) index = -1;
    if (index < 0) alpha = true;
    const auto [it, fresh] = m.tex.insert({{index, alpha, s.strength, s.from, s.material, s.p[0], s.p[1], s.p[2]}, Tex{}});
    if (!fresh) return it->second;
    const uint32_t w = index < 0 ? 8 : all[static_cast<size_t>(index)].width, h = index < 0 ? 8 : all[static_cast<size_t>(index)].height;
    size_t a = 0;
    while (a < m.arrays.size() && (m.arrays[a].w != w || m.arrays[a].h != h || m.arrays[a].image != nullptr)) ++a;  // (one already made takes no more layers)
    if (a == m.arrays.size()) m.arrays.push_back({w, h, {}, {}, nullptr});
    m.arrays[a].glows.push_back(glow_of(s));
    it->second = {static_cast<int>(a), static_cast<uint32_t>(m.arrays[a].textures.size()), index < 0 || !alpha || opaque(all[static_cast<size_t>(index)])};
    m.arrays[a].textures.push_back({alpha ? 0 : kNoAlpha, static_cast<size_t>(static_cast<int64_t>(index))});
    return it->second;
}

// Whether it only mixes with what is behind: its texture, where its triangles have it, is under the original's bound (0x60) everywhere
bool sheer(const MobyRun& r, const std::vector<mrp::Texture>& all, const std::vector<uint32_t>& indices, const std::vector<MobyVertex>& vertices) {
    if (r.texture < 0 || static_cast<size_t>(r.texture) >= all.size() || !r.texture_alpha) return false;
    const mrp::Texture& t = all[static_cast<size_t>(r.texture)];
    if (!whole(t)) return false;
    const auto at = [](float u, int n, bool repeat) {
        u = repeat ? u - std::floor(u) : std::clamp(u, 0.0f, 1.0f);
        return std::min(static_cast<int>(u * static_cast<float>(n)), n - 1);
    };
    bool seen = false;
    for (uint32_t i = r.first_index; i + 2 < r.first_index + r.count; i += 3)
        for (int k = 0; k < 4; ++k) {  // (its middle, and half way from there to each corner)
            float u = 0, v = 0;
            for (int c = 0; c < 3; ++c) {
                const MobyVertex& p = vertices[indices[i + static_cast<uint32_t>(c)]];
                const float w = k == 0 ? 1.0f / 3 : c == k - 1 ? 2.0f / 3 : 1.0f / 6;
                u += p.u * w, v += p.v * w;
            }
            const int x = at(u, static_cast<int>(t.width), r.repeat_u), y = at(v, static_cast<int>(t.height), r.repeat_v);
            const uint32_t a = pal_word(t.palette[csm1(t.mips[0][static_cast<size_t>(y) * t.width + static_cast<size_t>(x)])]) >> 24;
            if (a >= 0x60) return false;
            seen |= a != 0;
        }
    return seen;
}
uint32_t moby_model(MobyMeshes& m, const Mobys& in, const std::vector<MobyVertex>& vertices, const Moby& mb) {
    struct Part {
        std::vector<uint32_t> indices;
        Surface surface;
    };
    // in the game's order: something seen through before what covers
    bool in_order = false, before = false;
    for (const MobyRun& r : mb.runs) {
        const bool through = sheer(r, *in.textures, *in.indices, vertices);
        in_order |= before && !through;
        before |= through;
    }
    std::map<std::tuple<size_t, uint16_t, bool>, Part> parts;  // (the first: which in the game's order, or 0)
    std::pair<uint16_t, bool> last{};
    size_t nth = 0;
    std::map<std::tuple<uint32_t, uint32_t>, uint32_t> seen;
    for (const MobyRun& r : mb.runs) {
        const Tex t = moby_texture(m, *in.textures, r.texture, r.texture_alpha, r.shine);
        if (r.function != 0) ++m.functions;
        if (const auto [l, first] = m.levels.insert({r.texture, r.levels}); !first) l->second = std::min(l->second, r.levels);
        const std::tuple<int, int, int, int> key{t.array, r.repeat_u ? 0 : 1, r.repeat_v ? 0 : 1, r.linear ? 1 : 0};
        const auto [ti, fresh] = m.texture_of.insert({key, static_cast<uint16_t>(m.textures.size())});
        if (fresh) m.textures.push_back(key);
        if (in_order && std::exchange(last, {ti->second, t.opaque}) != std::pair{ti->second, t.opaque}) ++nth;
        Part& part = parts[{nth, ti->second, t.opaque}];
        part.surface = t.opaque ? Surface::Opaque : Surface::Cutout;
        const uint32_t layer = t.layer | (r.tinted ? kTinted : 0);
        for (uint32_t i = r.first_index; i + 2 < r.first_index + r.count; i += 3) {
            uint32_t tri[3];
            bool ok = true;
            for (uint32_t k = 0; k < 3; ++k) {
                const uint32_t at = (*in.indices)[i + k];
                const MobyVertex& v = vertices[at];
                if (v.joints == 0) {
                    ok = false;
                    ++m.no_matrix;
                    break;
                }
                const auto [vi, made] = seen.insert({{at, layer}, static_cast<uint32_t>(m.vertices.size())});
                if (made) {
                    ObjectVertex o;
                    o.pos = {v.pos[0], v.pos[1], v.pos[2]};
                    const float n = std::sqrt(v.normal[0] * v.normal[0] + v.normal[1] * v.normal[1] + v.normal[2] * v.normal[2]);
                    for (int c = 0; c < 3 && n > 0.0f; ++c) o.normal |= static_cast<uint32_t>(static_cast<uint8_t>(std::lround(v.normal[c] / n * 127.0f))) << (8 * c);
                    o.u = v.u, o.v = v.v;
                    o.colour = v.rgba;
                    o.joints = v.joint[0] | static_cast<uint32_t>(v.joint[1]) << 8 | static_cast<uint32_t>(v.joint[2]) << 16;
                    const auto w16 = [](float w) { return static_cast<uint32_t>(std::clamp(w, 0.0f, 1.0f) * 65535.0f + 0.5f); };
                    if (v.joints > 1) {
                        if (std::fabs(v.weight[0] + v.weight[1] + (v.joints > 2 ? v.weight[2] : 0.0f) - 1.0f) > 0.01f) ++m.weights;
                        o.weights = w16(v.weight[1]) | (v.joints > 2 ? w16(v.weight[2]) << 16 : 0);
                    }
                    o.layer = layer;
                    m.vertices.push_back(o);
                }
                tri[k] = vi->second;
            }
            if (ok) part.indices.insert(part.indices.end(), tri, tri + 3);
        }
    }
    Mesh mesh;
    mesh.part[0].first = static_cast<uint32_t>(m.ranges.size());
    for (const auto& [key, p] : parts) {
        if (p.indices.empty()) continue;
        m.ranges.push_back({static_cast<uint32_t>(m.indices.size()), static_cast<uint32_t>(p.indices.size()), 0, std::get<1>(key), p.surface, true});
        m.indices.insert(m.indices.end(), p.indices.begin(), p.indices.end());
        ++mesh.part[0].count;
    }
    m.models.push_back(mesh);
    m.in_order.push_back(in_order);
    return static_cast<uint32_t>(m.models.size() - 1);
}

bool same_runs(const std::vector<MobyRun>& a, const std::vector<MobyRun>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const MobyRun& x, const MobyRun& y) {
        return x.first_index == y.first_index && x.count == y.count && x.texture == y.texture && x.tinted == y.tinted && x.shine == y.shine;
    });
}

// The images of the arrays that have none yet. False: no memory
bool moby_images(MobyMeshes& m, const std::vector<mrp::Texture>& all) {
    for (TexArray& a : m.arrays) {
        if (a.image != nullptr) continue;
        const uint32_t mips = mips_of(a.w, a.h);
        std::vector<uint32_t> px;
        for (const auto& [flag, index] : a.textures) {
            const size_t at = px.size();
            if (static_cast<int64_t>(index) < 0) {
                for (uint32_t l = 0; l < mips; ++l) px.insert(px.end(), static_cast<size_t>(a.w >> l) * (a.h >> l), 0xff808080u);
            } else {
                add_texels(all[index], a.w, a.h, mips, m.levels[static_cast<int>(index)], px);
            }
            if (flag == kNoAlpha)
                for (size_t q = at; q < px.size(); ++q) px[q] |= 0xff000000u;
        }
        a.image = make_array(a.w, a.h, static_cast<uint32_t>(a.textures.size()), mips, px);
        if (a.image == nullptr) return false;
    }
    return true;
}
bool load_mobys(ObjectRenderer& r, const MobyMeshes& m, std::string& error) {
    std::vector<Texture> textures;
    const std::vector<uint32_t> first = first_glows(m.arrays);
    for (const auto& [array, cu, cv, linear] : m.textures)
        textures.push_back({m.arrays[static_cast<size_t>(array)].image, {static_cast<uint8_t>(linear), 1, static_cast<uint8_t>(cu), static_cast<uint8_t>(cv)}, first[static_cast<size_t>(array)]});
    return r.load({m.vertices, m.indices, m.ranges, m.models, textures}, error);
}
std::vector<Placement> moby_joints(const Mobys& in) {
    std::vector<Placement> joints(in.joints.size() / 16);
    for (size_t i = 0; i < joints.size(); ++i) {
        const float* r = &in.joints[16 * i];
        joints[i] = {{r[0], r[1], r[2]}, {r[4], r[5], r[6]}, {r[8], r[9], r[10]}, {r[12], r[13], r[14]}};
    }
    return joints;
}

// The skinning's colour is the low 16 bits of a float whose constant term is a power of two: in units of 1/128 of the vertex' colour
struct LightScale {
    float base, unit;
    explicit LightScale(float constant) : base(std::ldexp(1.0f, std::ilogb(constant))), unit(128.0f * std::ldexp(base, -23)) {}
};

// (`m`: whose `model` it is)
Object moby_object(const Moby& mb, const MobyMeshes& m, uint32_t model) {
    Object o;
    if (model < m.in_order.size() && m.in_order[model] != 0) o.flags |= kObjectInOrder;
    o.key = mb.moby;
    o.model = model;
    if (mb.unseen) o.views = 0;
    o.first_joint = mb.joint_first;
    o.joint_count = static_cast<uint16_t>(mb.joint_count);
    const float w = mb.world[15] != 0.0f ? mb.world[15] : 1.0f;
    const auto column = [&](int c) { return Vec3{mb.world[4 * c] / w, mb.world[4 * c + 1] / w, mb.world[4 * c + 2] / w}; };
    o.place = {column(0), column(1), column(2), column(3)};
    o.bounds = {{mb.centre[0], mb.centre[1], mb.centre[2]}, mb.radius};
    const auto unit = [](const Vec3& v) {
        const float n = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return n > 0.0f ? Vec3{v.x / n, v.y / n, v.z / n} : Vec3{};
    };
    const Vec3 ax = unit(o.place.ax), ay = unit(o.place.ay), az = unit(o.place.az);
    const LightScale sx(mb.light[7][0]), sy(mb.light[7][1]), sz(mb.light[7][2]), sw(mb.light[7][3]);
    o.ambient = {(mb.light[7][0] - sx.base) / sx.unit, (mb.light[7][1] - sy.base) / sy.unit, (mb.light[7][2] - sz.base) / sz.unit};
    o.opacity = std::min((mb.light[7][3] - sw.base) / sw.unit, 1.0f);
    for (int i = 0; i < 3; ++i) {
        const Vec3 l{mb.light[0][i], mb.light[1][i], mb.light[2][i]};  // in the posed model's space
        const float n = std::sqrt(l.x * l.x + l.y * l.y + l.z * l.z);
        o.lights[i].to_light = unit({ax.x * l.x + ay.x * l.y + az.x * l.z, ax.y * l.x + ay.y * l.y + az.y * l.z, ax.z * l.x + ay.z * l.y + az.z * l.z});
        o.lights[i].colour = {mb.light[3 + i][0] * n / sx.unit, mb.light[3 + i][1] * n / sy.unit, mb.light[3 + i][2] * n / sz.unit};
        o.lights[i].wrap = std::fabs(mb.light[6][i]);
    }
    // a pixel under the alpha test's bound leaves the depth alone: an explosion's outer shell does not hide the fire in it
    const uint32_t test = static_cast<uint32_t>(mb.test), passes = test >> 1 & 7;
    o.covers_from = (test & 1) != 0 && (passes == 5 || passes == 6) ? static_cast<float>(test >> 4 & 255) / 128.0f : 0.0f;
    if ((test & 1) != 0 && (passes == 5 || passes == 6) && (test >> 12 & 1) != 0 && o.opacity * 128.0f < static_cast<float>(test >> 4 & 255)) o.flags |= kObjectHidesNothing;
    o.tint = 0;
    for (int c = 0; c < 4; ++c) o.tint |= static_cast<uint32_t>(std::clamp(mb.sub[c], 0.0f, 255.0f)) << (8 * c);
    return o;
}
}  // namespace

// orig: (host) see world_adapter.h
bool wanted() {
    static const std::vector<uint64_t> frames = [] {
        std::vector<uint64_t> f;
        const char* mode = std::getenv("RAC1_NATIVE_WORLD");
        const char* at = std::getenv("RAC1_NATIVE_WORLD_AT");
        if (mode == nullptr || at == nullptr || std::strcmp(mode, "check") != 0) return f;
        for (char* end = nullptr; *at != 0; at = *end == ',' ? end + 1 : end) {
            const unsigned long long n = std::strtoull(at, &end, 10);
            if (end == at) break;
            f.push_back(n);
        }
        return f;
    }();
    return !frames.empty() && evk::is_active() && std::find(frames.begin(), frames.end(), g_frame) != frames.end();
}

namespace {
// What the game changes of its level from one frame to the next, but for the colours
void read_frame(Capture& c) {
    c.zones.assign(256, 0);
    for (uint32_t i = 0; i < 128; ++i) c.zones[i] = static_cast<uint8_t>(rb(OV(0x00173d00u) + i));
    c.zones[255] = 0xff;
    const uint32_t w = OV(0x001c3ff0u);  // (mrp_world_static.cpp instance_rows; its table is a sine turned over)
    c.wind = {static_cast<float>(ru(OV(0x0015f3f8u)) & 511), rf(w), rf(w + 16), rf(w + 8), rf(w + 12), -rf(w + 4), rf(w + 28), std::sqrt(std::max(0.0f, rf(w + 20)))};
    c.near_z = rf(OV(0x0016cae0u)) * kUnit;
    for (uint32_t i = 0; i < 4; ++i) c.fog[i] = rf(OV(0x0016cc60u) + 4 * i) / 255.0f;
}

// `n` bytes of the game's memory at `a`; null: not all of them in it
const uint8_t* bytes(uint32_t a, uint32_t n) {
    if (n == 0 || a >= ee_game_ram_end() || n > ee_game_ram_end() - a) return nullptr;
    const auto* p = static_cast<const uint8_t*>(ee_ram_ptr_read(a));
    return p != nullptr && static_cast<const uint8_t*>(ee_ram_ptr_read(a + n - 1)) == p + (n - 1) ? p : nullptr;
}
struct Sum {
    uint64_t v = 0xcbf29ce484222325ull;
    bool good = true;  // all of it in the game's memory
    std::vector<uint64_t>* words = nullptr;  // all it took, when asked why a level is read again
    void add(uint64_t x) {
        if (words != nullptr) words->push_back(x);
        v = (v ^ x) * 0x9e3779b97f4a7c15ull, v ^= v >> 29;
    }
    void add(uint32_t a, uint32_t n) {
        const uint8_t* p = bytes(a, n);
        add(a);
        if (p == nullptr) {
            good &= n == 0;
            return;
        }
        for (uint32_t i = 0; i + 8 <= n; i += 8) {
            uint64_t x;
            std::memcpy(&x, p + i, 8);
            add(x);
        }
    }
};
// What the captured classes, places and chunks are made from: the same sum, the same level. 0: no level in memory (what a flight's
// scene leaves in the tables may be anything: left at the first thing that cannot be a level's)
// (RAC1_NATIVE_WORLD_WHY=1: the words of the last sum and where its parts start, ties, shrubs, terrain)
struct Why {
    const bool on = std::getenv("RAC1_NATIVE_WORLD_WHY") != nullptr && std::atoi(std::getenv("RAC1_NATIVE_WORLD_WHY")) != 0;
    std::vector<uint64_t> words, before;
    size_t shrubs = 0, terrain = 0;
    void say() const {
        size_t n = 0, first = 0;
        for (size_t i = 0; i < std::min(words.size(), before.size()); ++i)
            if (words[i] != before[i] && n++ == 0) first = i;
        const bool t = first >= terrain, s = first >= shrubs;
        std::printf("[native world] frame %llu: read again for %zu words of %zu (before: %zu), the first %zu of the %s: %016llx, was %016llx\n", static_cast<unsigned long long>(g_frame), n,
                    words.size(), before.size(), first - (t ? terrain : s ? shrubs : 0), t ? "terrain" : s ? "shrubs" : "ties", n != 0 ? static_cast<unsigned long long>(words[first]) : 0,
                    n != 0 ? static_cast<unsigned long long>(before[first]) : 0);
    }
} g_why;
uint64_t tables_sum() {
    constexpr uint32_t kMost = 1u << 16;  // (instances: far more than a level has)
    uint32_t things = 0;
    Sum s;
    if (g_why.on) g_why.before.swap(g_why.words), g_why.words.clear(), s.words = &g_why.words;
    const uint32_t ties = std::min(ru(OV(0x00160fbcu)), 4096u), shrubs = std::min(ru(OV(0x0016048cu)), 4096u);
    s.add(ties | static_cast<uint64_t>(shrubs) << 32);
    for (uint32_t i = 0; i < ties; ++i) {
        const uint32_t rec = ru(OV(0x001c5800u) + 4 * i), at = ru(rec + 0x28), n = rh(rec + 0x26);
        if (g_outside != 0 || !s.good || (things += n) > kMost) return 0;
        for (const uint32_t q : {0x10u, 0x14u, 0x18u}) s.add(ru(rec + q));  // (+0x1c is the drawing's own)
        s.add(static_cast<uint64_t>(ru(rec + 0x24)) << 32 | at);
        for (uint32_t q = 0; q < n; ++q) {  // (the last bytes of each are the frame's: the lights near it, its list)
            const uint32_t in = at + 32 * q;
            s.add(in, 0x18);
            s.add(rh(in + 0x18));
            s.add(ru(in + 0x10), 0x40);
        }
    }
    const uint32_t data = ru(OV(0x0016049cu));
    g_why.shrubs = g_why.words.size();
    for (uint32_t i = 0; i < shrubs; ++i) {
        const uint32_t rec = ru(OV(0x001bc030u) + 4 * i), at = ru(rec + 0x18), n = rh(rec + 0x16);
        if (g_outside != 0 || !s.good || (things += n) > kMost) return 0;
        for (const uint32_t q : {0x14u, 0x18u, 0x1cu}) s.add(ru(rec + q));
        for (uint32_t q = 0; q < n; ++q) {  // (+0x1b and +0x1e are the frame's: the lights near it)
            const uint32_t in = at + 32 * q;
            s.add(in, 0x18);
            s.add(static_cast<uint64_t>(rh(in + 0x1c)) << 32 | rh(in + 0x18) | static_cast<uint32_t>(rb(in + 0x1a)) << 16);
            s.add(data + 0x40 * rh(in + 0x18), 0x40);
        }
    }
    g_why.terrain = g_why.words.size();
    const uint32_t chunks = ru(OV(0x00160f4cu)), n = std::min(ru(OV(0x00160f50u)), 8192u);
    s.add(static_cast<uint64_t>(n) << 32 | chunks);
    for (uint32_t at = chunks; at != chunks + 64 * n && s.good; at += 64) {  // (+0x34 .. 0x37 are the frame's: the lights near it)
        s.add(at, 0x30);
        s.add(ru(at + 0x30));
        s.add(at + 0x38, 8);
    }
    return g_outside == 0 && s.good ? s.v : 0;
}

// The level as the renderer has it, drawn every frame (RAC1_NATIVE_WORLD=draw)
struct Live {
    Capture cap;  // its arrays stay where they are while the renderer has them
    const void* world = nullptr;
    int level = -1;
    uint64_t sum = 0;
    uint64_t frame = ~0ull;       // the game frame the capture is at
    uint64_t drawn = ~0ull;       // the window's frame of the last draw
    uint64_t begun = ~0ull;       // and the last the renderer's own began at (begin_world)
    bool loaded = false, failed = false;  // given to the renderer; the renderer would not have it
    WorldLevel made;
    View view;                    // of the last draw (its zones: the capture's)
    View view_mobys;
    std::vector<uint32_t> raw;    // the colours as the game has them (Capture::colours: as they are drawn)
    std::vector<uint32_t> relit;  // in Capture::sources: changed since they were last taken (take_colours)
    std::vector<uint8_t> waits;   // by source: whether it is in relit
    bool keep = false;            // (keep_colours)
    DrawList list;
    uint64_t draws = 0, rebuilds = 0, colours = 0;
    double ms_read = 0, ms_draw = 0;  // on the host's thread, since the last line of them
} g_live;
double ms_since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }

// the colours the game changed since the last frame, for take_colours
void read_colours(Live& l) {
    Capture& c = l.cap;
    for (uint32_t i = 0; i < c.sources.size(); ++i) {
        const Capture::Source& s = c.sources[i];
        const uint8_t* p = bytes(s.at & ~3u, 4 * s.n);
        if (p == nullptr || std::memcmp(p, &l.raw[s.first], 4 * static_cast<size_t>(s.n)) == 0) continue;
        std::memcpy(&l.raw[s.first], p, 4 * static_cast<size_t>(s.n));
        if (l.waits.size() != c.sources.size()) l.waits.assign(c.sources.size(), 0);
        if (std::exchange(l.waits[i], uint8_t{1}) == 0) l.relit.push_back(i);
    }
}
// Those read and not drawn with yet, unless the game keeps its own
void take_colours(Live& l, std::vector<Relit>& relit) {
    if (l.keep) return;
    Capture& c = l.cap;
    for (const uint32_t i : l.relit) {
        const Capture::Source& s = c.sources[i];
        for (uint32_t q = s.first; q < s.first + s.n; ++q) c.colours[q] = s.solid ? (l.raw[q] & 0xffffff) | 0x80000000u : l.raw[q];
        relit.push_back({s.first, std::span<const uint32_t>(c.colours).subspan(s.first, s.n)});
        l.colours += s.n;
        l.waits[i] = 0;
    }
    l.relit.clear();
}
}  // namespace

// orig: (host) see world_adapter.h
bool drawing() {
    return asked_to_draw() && evk::is_active();
}

#if defined(__WIIU__)
#include "world_adapter_wiiu.inc"
#else
// orig: (host) see world_adapter.h
void update(const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level) {
    const auto start = std::chrono::steady_clock::now();
    Live& l = g_live;
    g_outside = 0;
    const uint64_t sum = tables_sum();
    if (l.world != &world || l.level != level || l.sum != sum) {
        if (g_why.on && l.level == level) g_why.say();
        if (l.loaded) {
            g_gpu.device->wait_idle();
            drop_textures(l.cap);
        }
        Live next;
        next.rebuilds = l.rebuilds, next.draws = l.draws, next.colours = l.colours, next.drawn = l.drawn, next.begun = l.begun, next.ms_read = l.ms_read, next.ms_draw = l.ms_draw;
        l = std::move(next);
        if (sum != 0) capture(world, textures, level);
        l.cap = std::move(g_cap);
        g_cap = Capture{};
        l.world = &world, l.level = level, l.sum = sum;
        l.raw = l.cap.colours;
        if (l.cap.ready)
            std::printf("[native world] frame %llu, level %d: read (%llu so far), %zu things, %.1f ms\n", static_cast<unsigned long long>(g_frame), level,
                        static_cast<unsigned long long>(++l.rebuilds), l.cap.instances.size(), ms_since(start));
    } else if (l.cap.ready) {
        read_frame(l.cap);
        read_colours(l);
    }
    update_sky();
    update_effects();
    l.frame = g_frame;
    l.ms_read += ms_since(start);
}
#endif

// orig: (host) see world_adapter.h
bool whole() {
    const Live& l = g_live;
    return drawing() && l.cap.ready && l.loaded && !l.failed && l.frame == g_frame && g_sky.on && g_sky.loaded && !g_sky.failed && g_sky.sum != 0 && !g_sky.frame.parts.empty();
}

// orig: (host) see world_adapter.h
void keep_colours(bool keep) { g_live.keep = keep; }

// orig: (host) see world_adapter.h
void compare_colours(const std::function<const uint32_t*(uint32_t, uint32_t)>& game) {
    const Capture& c = g_live.cap;
    size_t known = 0, apart = 0, stale = 0;
    std::vector<uint32_t> old_at;
    for (const Capture::Source& s : c.sources) {
        const uint32_t* g = game(s.at & ~3u, s.n);
        const uint8_t* now = bytes(s.at & ~3u, 4 * s.n);
        if (g == nullptr || now == nullptr) continue;
        ++known;
        bool differs = false;
        for (uint32_t i = 0; i < s.n; ++i) differs |= ((g[i] ^ c.colours[s.first + i]) & 0xffffff) != 0;
        const bool old = std::memcmp(g, now, 4 * static_cast<size_t>(s.n)) != 0;
        apart += differs, stale += old;
        if (old) old_at.push_back(s.at & ~3u);
    }
    if (!old_at.empty()) {  // (where: a clipped tie is drawn by the game with the memory's, not with the kept)
        std::printf("[native colours] kept apart from the memory, at");
        for (const uint32_t at : old_at) std::printf(" %08x", at);
        std::printf("\n");
    }
    std::printf("[native colours] frame %llu: kept %d; %zu of %zu things' colours known, %zu apart from the engine's, %zu from the memory now; %zu lights\n", static_cast<unsigned long long>(g_frame), g_live.keep, known, c.sources.size(), apart, stale, g_sun.points.size());
}

#if !defined(__WIIU__)
// orig: (host) see world_adapter.h
bool ready() {
    Live& l = g_live;
    if (!drawing() || !l.cap.ready || l.failed || l.frame != g_frame || !start_gpu()) return false;
    if (l.loaded) return true;
    Capture& c = l.cap;
    g_gpu.device->wait_idle();  // (the frames before may still use what goes)
    std::string note = "out of memory";
    std::vector<Relit> taken;  // (in the colours it is loaded with)
    take_colours(l, taken);
    l.failed = !upload(c);
    if (!l.failed) {
        const std::vector<Texture> textures = textures_of(c);
        l.made = {c.classes, c.instances, c.placements, c.boxes, ++g_generation};
        l.failed = !g_gpu.renderer->load(l.made, {c.mesh.vertices, c.mesh.terrain, c.mesh.indices, c.mesh.ranges, c.mesh.meshes, textures, c.stand_ins, c.colours}, note);
    }
    if (l.failed) {
        drop_textures(c);
        std::fprintf(stderr, "[native world] level %d is the game's to draw: %s\n", l.level, note.c_str());
        return false;
    }
    return l.loaded = true;
}
#endif

// orig: (host) see world_adapter.h
bool sky_ready() {
    LiveSky& s = g_sky;
    if (!s.on || s.failed || s.sum == 0 || s.frame.parts.empty()) return false;
    if (s.loaded) return true;
    g_gpu.device->wait_idle();  // (the frames before may still use what goes)
    drop_sky();
    SkyAsset a;
    std::string note = "its asset is not as it should be";
    bool ok = read_sky(a);
    std::vector<Texture> textures;
    for (const SkyAsset::Image& i : a.images) {
        s.images.push_back(ok ? make_array(i.w, i.h, 1, 1, i.px) : nullptr);
        if (ok && s.images.back() == nullptr) ok = false, note = "out of memory";
        textures.push_back({s.images.back(), {1, 0, 1, 1}});
    }
    if (ok) ok = g_gpu.sky->load({a.vertices, a.indices, a.ranges, a.shells, textures, true}, note);
    if (!ok) {
        drop_sky();
        s.failed = true;
        std::fprintf(stderr, "[native sky] the game's to draw: %s\n", note.c_str());
        return false;
    }
    std::printf("[native sky] frame %llu: %zu shells, %zu vertices, %zu textures, %zu stars\n", static_cast<unsigned long long>(g_frame), a.shells.size(), a.vertices.size(),
                a.images.size(), s.frame.sprites.size());
    return s.loaded = true;
}

// RAC1_NATIVE_PICK=<frame>:<x>,<y> (testing): what is under a point of the picture (0..1, from its top left), by its bounds
void pick(const Live& l, const View& v) {
    static const std::array<double, 3> at = [] {
        std::array<double, 3> a{-1, 0, 0};
        if (const char* e = std::getenv("RAC1_NATIVE_PICK")) std::sscanf(e, "%lf:%lf,%lf", &a[0], &a[1], &a[2]);
        return a;
    }();
    if (at[0] < 0 || g_frame != static_cast<uint64_t>(at[0])) return;
    const float sx = (static_cast<float>(at[1]) * 2 - 1) * v.tan_x, sy = (1 - static_cast<float>(at[2]) * 2) * v.tan_y;
    const Vec3 d{v.forward.x + v.right.x * sx + v.up.x * sy, v.forward.y + v.right.y * sx + v.up.y * sy, v.forward.z + v.right.z * sx + v.up.z * sy};
    const float n = d.x * d.x + d.y * d.y + d.z * d.z;
    {  // (the triangles there, as if the sun were at the eye: the nearest first)
        CastView line;
        const float len = std::sqrt(n);
        line.to_sun = {-d.x / len, -d.y / len, -d.z / len};
        const Vec3 s = line.to_sun;
        const float flat = std::sqrt(s.x * s.x + s.y * s.y);
        line.right = flat > 0 ? Vec3{-s.y / flat, s.x / flat, 0} : Vec3{1, 0, 0};
        line.up = {s.y * line.right.z - s.z * line.right.y, s.z * line.right.x - s.x * line.right.z, s.x * line.right.y - s.y * line.right.x};
        const float eye = v.eye.x * s.x + v.eye.y * s.y + v.eye.z * s.z;
        std::printf("[native pick] frame %llu: the eye at %.2f %.2f %.2f (%.2f), towards %.3f %.3f %.3f\n", static_cast<unsigned long long>(g_frame), v.eye.x, v.eye.y, v.eye.z, eye, -s.x, -s.y, -s.z);
        along_the_sun(l.cap, line, v.eye, eye);
        for (const PointLight& p : g_sun.points)
            std::printf("[native pick]    light at %.1f %.1f %.1f, %.1f far, %.2f %.2f %.2f, down %.2f\n", p.at.x, p.at.y, p.at.z, p.radius, p.colour.x, p.colour.y, p.colour.z, p.down);
    }
    for (const Group& g : l.list.groups)
        for (uint32_t i = g.first; i < g.first + g.count; ++i) {
            const Item& item = l.list.items[i];
            const WorldInstance& in = l.cap.instances[item.instance];
            const WorldClass& c = l.cap.classes[g.cls];
            const Vec3 to{in.bounds.centre.x - v.eye.x, in.bounds.centre.y - v.eye.y, in.bounds.centre.z - v.eye.z};
            const float along = (to.x * d.x + to.y * d.y + to.z * d.z) / n;
            const Vec3 off{to.x - d.x * along, to.y - d.y * along, to.z - d.z * along};
            const float from = std::sqrt(off.x * off.x + off.y * off.y + off.z * off.z);
            if (along < 0 || from > in.bounds.radius || c.kind == WorldKind::Terrain) continue;
            std::printf("[native pick] %s class %u instance %u, part %d, depth %.1f, %.2f from its middle of %.2f, morph %.2f alpha %.2f, far from %.1f\n", c.kind == WorldKind::Tie ? "tie" : "shrub", g.cls,
                        item.instance - c.first_instance, static_cast<int>(g.part), along, from, in.bounds.radius, item.morph, item.alpha, in.far_switch);
            for (const Capture::Source& from_at : l.cap.sources) {  // (its colours as drawn, and as the memory has them now)
                const uint8_t* now = from_at.first == in.colours ? bytes(from_at.at & ~3u, 4 * from_at.n) : nullptr;
                if (now == nullptr) continue;
                double kept[3] = {}, live[3] = {};
                for (uint32_t q = 0; q < from_at.n; ++q)
                    for (int k = 0; k < 3; ++k) kept[k] += (l.cap.colours[from_at.first + q] >> (8 * k)) & 0xff, live[k] += now[4 * q + static_cast<uint32_t>(k)];
                const double n_of = from_at.n;
                std::printf("[native pick]    its %u colours at %08x: %.1f %.1f %.1f on average, in the memory now %.1f %.1f %.1f\n", from_at.n, from_at.at, kept[0] / n_of, kept[1] / n_of, kept[2] / n_of,
                            live[0] / n_of, live[1] / n_of, live[2] / n_of);
            }
            const Mesh::Span& s = l.cap.mesh.meshes[c.mesh].part[static_cast<size_t>(g.part)];
            for (uint32_t q = s.first; q < s.first + s.count; ++q) {
                const Range& range = l.cap.mesh.ranges[q];
                const TexArray& a = l.cap.mesh.arrays[static_cast<size_t>(l.cap.mesh.textures[range.texture].first)];
                std::set<uint32_t> layers;
                for (uint32_t k = range.first_index; k < range.first_index + range.index_count; ++k) layers.insert(l.cap.mesh.vertices[l.cap.mesh.indices[k]].layer);
                for (const uint32_t layer : layers) std::printf("[native pick]    texture %d/%zu, %u corners in its range\n", static_cast<int>(a.textures[layer].first), static_cast<size_t>(a.textures[layer].second), range.index_count);
            }
        }
}

// orig: (host) see world_adapter.h
bool lights_wanted() {
    static const bool on = [] {
        const char* e = std::getenv("RAC1_NATIVE_LIGHTING");
        return e != nullptr && std::atoi(e) != 0;
    }();
    return on;
}
// orig: (host) see world_adapter.h
bool lights() { return lights_wanted() && g_sun.light.on; }
// orig: (host) see world_adapter.h
void set_glows(const std::vector<uint8_t>* slots, const Shine* shines) {
    g_sun.glows.clear();
    if (slots == nullptr) return;
    for (int t = 0; t < 3; ++t) g_sun.slots[t] = slots[t];
    for (int i = 0; i < 256; ++i) g_sun.glows.push_back(glow_of(shines[i]));
}
// orig: (host) see world_adapter.h
void set_sun(const Sun* s) {
    SunLight& l = g_sun.light = {};
    g_sun.map = nullptr;
    g_sun.cast = nullptr;
    g_sun.points.clear();
    g_sun.glows.clear();
    if (s == nullptr) return;
    l.on = true;
    l.to_sun = {s->to_sun[0], s->to_sun[1], s->to_sun[2]}, l.to_key = {s->to_key[0], s->to_key[1], s->to_key[2]};
    l.key_colour = {s->key[0], s->key[1], s->key[2]}, l.key_away = s->key[3];
    l.weight = s->weight, l.strength = s->strength;
    l.sky = {s->sky[0], s->sky[1], s->sky[2]}, l.clock = s->clock;
    l.cascade_count = static_cast<uint32_t>(s->cascade_count);
    for (size_t k = 0; k < l.cascade_count; ++k) {
        std::copy(std::begin(s->cascades[k].to_map), std::end(s->cascades[k].to_map), l.cascades[k].to_map);
        l.cascades[k].texel = s->cascades[k].texel, l.cascades[k].part = s->cascades[k].part;
    }
    g_sun.map = static_cast<const evk::GpuImage*>(s->map);
    g_sun.cast = s->cast, g_sun.cut = s->cut;
    for (size_t k = 0; k < l.cascade_count; ++k) g_sun.res[k] = s->cascades[k].res;
    for (const Sun::Point& p : std::span<const Sun::Point>(s->points, static_cast<size_t>(s->point_count)))
        g_sun.points.push_back({{p.at[0], p.at[1], p.at[2]}, p.radius, {p.colour[0], p.colour[1], p.colour[2]}, p.down, {p.aim[0], p.aim[1], p.aim[2]}, p.cone, p.on_objects});
}

namespace {
// The renderer's frame: at the first that draws with it, the sun's maps or the picture
void begin_world(Live& l, int slot) {
    if (std::exchange(l.begun, evk::frame_number()) == evk::frame_number()) return;
    std::vector<Relit> relit;
    take_colours(l, relit);
    g_gpu.renderer->begin_frame(slot, relit, l.cap.wind);
}
}  // namespace

// orig: (host) see world_adapter.h
bool draw(int x, int y, int w, int h, const float view_proj[16], uint32_t fog_colour) {
    Live& l = g_live;
    if (w <= 0 || h <= 0 || l.drawn == evk::frame_number() || !ready()) return false;  // (a second view of the window's frame: the game's)
    const auto start = std::chrono::steady_clock::now();
    const View view = view_for(l.cap, view_proj, fog_colour);
    cull_world(l.made, view, l.list);
    pick(l, view);
    l.view = view;
    l.view_mobys = view_for_mobys(l.cap, view);
    const int slot = static_cast<int>(evk::frame_index());
    l.drawn = evk::frame_number();
    const bool ok = in_game({x, y, w, h}, slot, first_of_frame(), [&] {
        begin_world(l, slot);
        give_sun(*g_gpu.renderer, glows_of(l.cap.mesh.arrays, false));
        return !g_sky.loaded || g_gpu.sky->begin_frame(slot, {g_sky.frame.parts, g_sky.frame.sprites});
    }, [&] { return g_gpu.renderer->draw(view, l.list, [&] { return !g_sky.loaded || g_gpu.sky->draw(view); }); });
    l.ms_draw += ms_since(start);
    if (++l.draws % 600 == 0) {
        std::printf("[native world] %llu frames drawn, the level read %llu times, %llu colours changed; %.3f ms a frame to read, %.3f to draw; now %s\n", static_cast<unsigned long long>(l.draws),
                    static_cast<unsigned long long>(l.rebuilds), static_cast<unsigned long long>(l.colours), l.ms_read / 600, l.ms_draw / 600,
                    account(l.list.visible, g_gpu.renderer->stats()).c_str());
        l.ms_read = l.ms_draw = 0;
    }
    return ok;
}

// orig: (host) see world_adapter.h
void capture(const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level) {
    g_cap = Capture{};
    Capture& c = g_cap;
    c.frame = g_frame;
    c.level = level;
    g_outside = 0;
    read_pictures(c);
#if defined(__WIIU__)  // (RAC1_NATIVE_GX2_FAR=0: without the far shrubs' pictures, which the port's own drawing has not)
    if (const char* e = std::getenv("RAC1_NATIVE_GX2_FAR"); e != nullptr && std::atoi(e) == 0) std::fill(c.picture.begin(), c.picture.end(), -1);
#endif
    c.mesh.find_textures(textures, world);
    read_texels(c, textures);
    read_ties(c, world);
    if (g_outside == 0) read_shrubs(c, world);
    if (g_outside == 0) read_terrain(c, world);
    if (g_outside != 0) {  // (no level in memory: the tables are what the last one left)
        static int said = -1;  // (once a level)
        if (said != level) std::printf("[native world] frame %llu, level %d: no world (the tables point outside the memory, at %08x)\n", static_cast<unsigned long long>(g_frame), level, g_outside_at);
        said = level;
        g_cap = Capture{};
        return;
    }
    read_frame(c);
    c.ready = true;
}

// orig: (host) see world_adapter.h
bool captured() { return g_cap.ready; }

// orig: (host) see world_adapter.h
void check(int w, int h, const float view_proj[16], uint32_t fog_colour, const std::function<void()>& game_draw) {
    Capture c = std::move(g_cap);
    g_cap = Capture{};
    if (w <= 0 || h <= 0 || !start_gpu()) return;
    const View view = view_for(c, view_proj, fog_colour);
    Shot game, engine;
    std::string note = "out of memory";
    const bool have_game = picture(w, h, [&] {
        game_draw();
        return true;
    }, game);
    const bool have_engine = upload(c) && engine_picture(c, w, h, view, engine, note);
    g_gpu.device->wait_idle();
    drop_textures(c);
    report("world", c.frame, c.level, w, h, note, view, have_game ? &game : nullptr, have_engine ? &engine : nullptr);
    g_last = {c.frame, c.level, view_for_mobys(c, view)};
    g_last.view.zones = {};
}

// orig: (host) see world_adapter.h
void check_mobys(const Mobys& in, int w, int h, const std::function<void()>& game_draw) {
    if (g_last.frame != g_frame || in.indices == nullptr || in.textures == nullptr || !start_gpu()) return;
    g_last.frame = ~0ull;  // (once a frame)
    MobyMeshes m;
    std::vector<Object> objects;
    std::map<std::pair<const void*, size_t>, std::vector<std::pair<const Moby*, uint32_t>>> made;  // the same runs of the same model: one
    std::vector<MobyVertex> vertices;
    in.read_vertices(vertices);
    uint32_t blends = 0, tests = 0;
    for (const Moby& mb : in.mobys) {
        auto& list = made[{mb.model, mb.runs.size()}];
        auto it = std::find_if(list.begin(), list.end(), [&](const auto& k) { return same_runs(k.first->runs, mb.runs); });
        if (it == list.end()) it = list.insert(list.end(), {&mb, moby_model(m, in, vertices, mb)});
        objects.push_back(moby_object(mb, m, it->second));
        blends += (mb.alpha & 0xff) != 0x44;          // (not the mix by alpha)
        tests += (mb.test & 0x3fff) != 0x360b;        // (not "opaque from 0x60, else the colour alone")
    }
    if (std::getenv("RAC1_NATIVE_MOBY_LOG") != nullptr)  // (testing) each one's runs: its textures' alpha
        for (const Moby& mb : in.mobys) {
            std::printf("[native mobys] moby %x class %x%s%s at %.2f %.2f %.2f radius %.2f, ALPHA %llx TEST %llx, opacity %.2f:", mb.moby, mb.o_class, mb.unseen ? " unseen" : "", mb.deferred ? " deferred" : "",
                        mb.centre[0], mb.centre[1], mb.centre[2], mb.radius, static_cast<unsigned long long>(mb.alpha), static_cast<unsigned long long>(mb.test), moby_object(mb, m, 0).opacity);
            for (const MobyRun& r : mb.runs) {
                uint32_t lo = 255, hi = 0, vlo = 255, vhi = 0;
                if (r.texture >= 0 && static_cast<size_t>(r.texture) < in.textures->size() && whole((*in.textures)[static_cast<size_t>(r.texture)]))
                    for (const uint8_t px : (*in.textures)[static_cast<size_t>(r.texture)].mips[0]) {
                        const uint32_t al = pal_word((*in.textures)[static_cast<size_t>(r.texture)].palette[csm1(px)]) >> 24;
                        lo = std::min(lo, al), hi = std::max(hi, al);
                    }
                for (uint32_t i = r.first_index; i < r.first_index + r.count; ++i) vlo = std::min(vlo, vertices[(*in.indices)[i]].rgba >> 24), vhi = std::max(vhi, vertices[(*in.indices)[i]].rgba >> 24);
                std::printf(" [%u tris tex %d a %u-%u%s vertex a %u-%u%s fn %u]", r.count / 3, r.texture, lo, hi, r.texture_alpha ? "" : " unused", vlo, vhi, sheer(r, *in.textures, *in.indices, vertices) ? " SHEER" : r.tinted ? " tinted" : "", r.function);
            }
            std::printf("\n");
        }
    const std::vector<Placement> joints = moby_joints(in);
    Shot game, engine;
    const bool have_game = picture(w, h, [&] {
        game_draw();
        return true;
    }, game);
    bool ok = moby_images(m, *in.textures);
    std::string note = "out of memory";
    if (ok) {
        ObjectList list;
        cull_objects(objects, g_last.view, list);
        ok = load_mobys(*g_gpu.objects, m, note) &&
             picture(w, h, [&] {
                 return in_game({0, 0, w, h}, 0, true, [&] { return g_gpu.objects->begin_frame(0, objects, joints) && (give_sun(*g_gpu.objects, glows_of(m.arrays, true)), true); }, [&] { return g_gpu.objects->draw(g_last.view, list); });
             }, engine);
        if (ok) {
            char line[240];
            std::snprintf(line, sizeof line, "%zu mobys, %zu models; %s; apart: %u corners without a matrix, %u weights not 1, %u runs of another texture function, %u mobys with "
                          "another blend, %u another test", objects.size(), m.models.size(), account(list.items.size(), g_gpu.objects->stats()).c_str(), m.no_matrix, m.weights,
                          m.functions, blends, tests);
            note = line;
        }
        if (ok) check_casters("mobys", true, [&] { return g_gpu.objects->begin_frame(0, objects, joints); }, [&](const CastView& map) {
            cull_casters(objects, g_last.view, map, list);
            return g_gpu.objects->cast(map, g_last.view, list, kCastFirst);
        });
    }
    g_gpu.device->wait_idle();
    for (TexArray& a : m.arrays)
        if (a.image != nullptr) g_gpu.device->destroy(a.image);
    report("mobys", g_frame, g_last.level, w, h, note, g_last.view, have_game ? &game : nullptr, ok ? &engine : nullptr);
}


namespace {
// The mobys' models as the renderer has them: each made once, the first time one is drawn (RAC1_NATIVE_WORLD=draw)
struct LiveMobys {
    uint64_t epoch = ~0ull;
    bool failed = false;
    MobyMeshes meshes;
    std::map<std::pair<const void*, size_t>, std::vector<std::pair<std::vector<MobyRun>, uint32_t>>> made;
    std::vector<Object> objects;  // of this frame: those before the shadows, then the others
    std::vector<Placement> joints;
    size_t first = 0;             // the others' first
    uint64_t begun = ~0ull;       // the window's frame they are of (begin_mobys)
    ObjectList list[2];
    Rect4 at{};
    int slot = 0;
    uint64_t frames = 0, loads = 0;
    double ms = 0;
} g_mobys, g_panel_mobys;
void drop_mobys(LiveMobys& l) {
    for (TexArray& a : l.meshes.arrays)
        if (a.image != nullptr) g_gpu.device->destroy(a.image);
    l.meshes = MobyMeshes{};
    l.made.clear();
}
uint32_t* model_of(LiveMobys& l, const Moby& mb) {
    for (auto& [runs, model] : l.made[{mb.model, mb.runs.size()}])
        if (same_runs(runs, mb.runs)) return &model;
    return nullptr;
}
// The models of these, made and given to the renderer when they are new (the GPU waited for). False: they cannot be
bool models_loaded(LiveMobys& l, ObjectRenderer& r, const Mobys& in, const std::vector<const Moby*>& mobys) {
    if (l.epoch != in.epoch) {
        g_gpu.device->wait_idle();
        drop_mobys(l);
        l.epoch = in.epoch;
        l.failed = false;
    }
    if (l.failed) return false;
    std::vector<MobyVertex> vertices;
    bool more = false;
    for (const Moby* mb : mobys) {
        if (model_of(l, *mb) != nullptr) continue;
        if (vertices.empty()) in.read_vertices(vertices);
        l.made[{mb->model, mb->runs.size()}].push_back({mb->runs, moby_model(l.meshes, in, vertices, *mb)});
        more = true;
    }
    if (!more) return true;
    std::string note = "out of memory";
    ++l.loads;
    if (moby_images(l.meshes, *in.textures) && load_mobys(r, l.meshes, note)) return true;
    l.failed = true;
    std::fprintf(stderr, "[native mobys] the game's to draw: %s\n", note.c_str());
    return false;
}
}  // namespace

namespace {
// The mobys of the frame given to the renderer, once: at the first that draws with them, the sun's maps or the picture
bool begin_mobys(LiveMobys& l, const Mobys& in) {
    if (l.begun == evk::frame_number()) return true;
    if (in.indices == nullptr || in.textures == nullptr) return false;
    std::vector<const Moby*> mobys;
    for (const Moby& mb : in.mobys) mobys.push_back(&mb);
    if (!models_loaded(l, *g_gpu.objects, in, mobys)) return false;
    l.objects.clear();
    for (const bool deferred : {false, true}) {
        for (const Moby& mb : in.mobys)
            if (mb.deferred == deferred) l.objects.push_back(moby_object(mb, l.meshes, *model_of(l, mb)));
        if (!deferred) l.first = l.objects.size();
    }
    l.joints = moby_joints(in);
    l.slot = static_cast<int>(evk::frame_index());
    if (!g_gpu.objects->begin_frame(l.slot, l.objects, l.joints)) return false;
    l.begun = evk::frame_number();
    return true;
}
// The frame's casting into the sun's maps (begin_casting)
struct Casting {
    uint64_t frame = ~0ull;  // the window's
    View view;
    uint64_t worlds = 0, mobys = 0, frames = 0, left = 0;  // (left: the frames the game cast after all)
} g_casting;
// `draw` into a cascade's map, the target in force: the map's own depths, though nothing past `cut` casts
bool cast_into(const Sun::Cascade& k, float cut, const int* scissor, const std::function<bool(const CastView&)>& draw) {
    CastView c = cast_view(k.to_map);
    const float deep = c.towards + c.away;
    c.towards = std::min(c.towards, cut - (c.at.x * c.to_sun.x + c.at.y * c.to_sun.y + c.at.z * c.to_sun.z));
    if (c.towards + c.away <= 0) return true;
    const Rect4 map{0, 0, k.res, k.res};
    Rect4 part = map;
    if (scissor != nullptr) part = {scissor[0], scissor[1], scissor[2] - scissor[0], scissor[3] - scissor[1]};
    return in_game(map, static_cast<int>(evk::frame_index()), first_of_frame(), [] { return true; }, [&] { return draw(c); }, 1 - (c.towards + c.away) / deep, &part);
}
}  // namespace

// orig: (host) see world_adapter.h
bool mirrors_wanted() {
    static const bool off = std::getenv("RAC1_NATIVE_MIRRORS") != nullptr && std::atoi(std::getenv("RAC1_NATIVE_MIRRORS")) == 0;
    return !off && drawing();
}
// orig: (host) see world_adapter.h
bool mirrors() { return mirrors_wanted() && g_live.drawn == evk::frame_number() && g_sky.loaded; }
// orig: (host) see world_adapter.h
bool draw_mirror(const Mirror& m) {
    if (!mirrors()) return false;
    Live& l = g_live;
    if (m.mobys != nullptr && !begin_mobys(g_mobys, *m.mobys)) return false;
    View view = view_for(l.cap, m.view_proj, 0);
    view.fog_colour = l.view.fog_colour;
    view.plain = view.covers = true;
    view.cut.on = true, view.cut.normal = {0, 0, 1}, view.cut.from = m.above;
    if (m.all_zones) view.zones = {};
    static DrawList list;
    static ObjectList objects;
    if (m.world) cull_world(l.made, view, list);
    View of_mobys = view_for_mobys(l.cap, view);
    of_mobys.zones = {};
    if (m.mobys != nullptr) cull_objects(g_mobys.objects, of_mobys, objects, MixedOrder::Given);
    const Rect4 part{m.x0, m.y0, m.x1 - m.x0, m.y1 - m.y0};
    const auto sky = [&] { return !m.sky || g_gpu.sky->draw(view); };
    const bool ok = in_game({0, 0, m.w, m.h}, static_cast<int>(evk::frame_index()), false, [] { return true; }, [&] {
        if (m.world ? !g_gpu.renderer->draw(view, list, sky) : !sky()) return false;
        return m.mobys == nullptr || g_gpu.objects->draw(of_mobys, objects);
    }, 0.0f, &part);
    static bool said = false;
    if (ok && m.world && !std::exchange(said, true))
        std::printf("[native world] the engine draws the water's mirror: %zu of %u things%s\n", list.items.size(), list.tested, m.mobys != nullptr ? ", the mobys" : "");
    return ok;
}

// orig: (host) see world_adapter.h
bool casting_wanted() {
    static const bool on = [] {
        const char *light = std::getenv("RAC1_NATIVE_LIGHTING"), *cast = std::getenv("RAC1_NATIVE_CAST");
        return light != nullptr && std::atoi(light) != 0 && cast != nullptr && std::atoi(cast) != 0;
    }();
    return on && drawing();
}
// orig: (host) see world_adapter.h
bool begin_casting(const Mobys& mobys, const float view_proj[16], uint32_t fog_colour) {
    Live& l = g_live;
    g_casting.frame = ~0ull;
    if (!casting_wanted()) return false;
    const bool ok = ready() && begin_mobys(g_mobys, mobys);
    g_casting.left += !ok;
    if (++g_casting.frames % 600 == 0)
        std::printf("[native casters] %llu frames: the engine cast the level into %llu maps and the mobys into %llu; %llu frames left to the game\n", static_cast<unsigned long long>(g_casting.frames),
                    static_cast<unsigned long long>(g_casting.worlds), static_cast<unsigned long long>(g_casting.mobys), static_cast<unsigned long long>(g_casting.left));
    if (!ok) return false;
    begin_world(l, static_cast<int>(evk::frame_index()));
    g_casting.view = view_for(l.cap, view_proj, fog_colour);
    g_casting.frame = evk::frame_number();
    return true;
}
// orig: (host) see world_adapter.h
bool cast_world(const Sun::Cascade& k, float cut) {
    if (g_casting.frame != evk::frame_number()) return false;
    return cast_into(k, cut, nullptr, [&](const CastView& map) {
        static DrawList list;
        cull_casters(g_live.made, g_casting.view, map, list);
        if (g_casting.worlds++ == 0) std::printf("[native casters] the engine casts: the level's %zu of %u things into the first map\n", list.items.size(), list.tested);
        return g_gpu.renderer->cast(map, g_casting.view, list, kCastFirst);
    });
}
// orig: (host) see world_adapter.h
bool cast_mobys(const Sun::Cascade& k, float cut, const int* scissor, const float* around, const float* within) {
    if (g_casting.frame != evk::frame_number() || g_mobys.begun != evk::frame_number()) return false;
    return cast_into(k, cut, scissor, [&](const CastView& map) {
        static ObjectList all, list;
        cull_casters(g_mobys.objects, g_casting.view, map, all);
        list.items.clear(), list.groups.clear();
        list.tested = all.tested;
        const auto reaches = [](const Sphere& s, const float* o, float r) {
            const float x = s.centre.x - o[0], y = s.centre.y - o[1], z = s.centre.z - o[2];
            return x * x + y * y + z * z <= (r + s.radius) * (r + s.radius);
        };
        for (ObjectGroup g : all.groups) {
            const uint32_t first = g.first, count = g.count;
            g.first = static_cast<uint32_t>(list.items.size()), g.count = 0;
            for (uint32_t i = first; i < first + count; ++i) {
                const Sphere& s = g_mobys.objects[all.items[i]].bounds;
                if ((around != nullptr && !reaches(s, around, around[3])) || (within != nullptr && !reaches(s, within, within[3]))) continue;
                list.items.push_back(all.items[i]), ++g.count;
            }
            if (g.count != 0) list.groups.push_back(g);
        }
        ++g_casting.mobys;
        return g_gpu.objects->cast(map, g_casting.view, list, kCastFirst);
    });
}

// orig: (host) see world_adapter.h
bool draw_mobys(const Mobys& in, int x, int y, int w, int h, bool mark) {
    LiveMobys& l = g_mobys;
    if (g_live.drawn != evk::frame_number() || in.indices == nullptr || in.textures == nullptr) return false;  // (the world is the game's)
    const auto start = std::chrono::steady_clock::now();
    if (!begin_mobys(l, in)) return false;
    const size_t first = l.first;
    const std::span<const Object> all(l.objects);
    // (testing) RAC1_NATIVE_MOBY_ORDER=0: what mixes far to near, not in the game's order
    static const MixedOrder order = std::getenv("RAC1_NATIVE_MOBY_ORDER") != nullptr && std::atoi(std::getenv("RAC1_NATIVE_MOBY_ORDER")) == 0 ? MixedOrder::FarToNear : MixedOrder::Given;
    cull_objects(all.first(first), g_live.view_mobys, l.list[0], order);
    cull_objects(all.subspan(first), g_live.view_mobys, l.list[1], order);
    static const uint64_t log_at = std::getenv("RAC1_NATIVE_MOBY_LOG") != nullptr ? std::strtoull(std::getenv("RAC1_NATIVE_MOBY_LOG"), nullptr, 10) : ~0ull;
    if (g_frame == log_at)
        for (const bool deferred : {false, true})
            for (const Moby& mb : in.mobys)
                if (const Object o = moby_object(mb, l.meshes, *model_of(l, mb)); mb.deferred == deferred && (o.opacity < 1.0f || (o.flags & kObjectInOrder) != 0 || (mb.alpha & 0xff) != 0x44))
                    std::printf("[native mobys] moby %x class %x: opacity %.3f ALPHA %llx TEST %llx%s at %.2f %.2f %.2f radius %.2f, %zu runs\n", mb.moby, mb.o_class, o.opacity,
                                static_cast<unsigned long long>(mb.alpha), static_cast<unsigned long long>(mb.test), deferred ? " deferred" : "", mb.centre[0], mb.centre[1], mb.centre[2], mb.radius, mb.runs.size());
    for (uint32_t& i : l.list[1].items) i += static_cast<uint32_t>(first);
    l.at = {x, y, w, h};
    mark = mark && evk::current_target().stencil_view != VK_NULL_HANDLE;
    const bool ok = in_game(l.at, l.slot, false, [&] { return (give_sun(*g_gpu.objects, glows_of(l.meshes.arrays, true)), true); },
                            [&] { return g_gpu.objects->draw(g_live.view_mobys, l.list[0], mark); });
    if (!ok) l.list[1] = ObjectList{};
    l.ms += ms_since(start);
    if (++l.frames % 600 == 0) {
        std::printf("[native mobys] %llu frames drawn, the models loaded %llu times; %.3f ms a frame; now %zu mobys, %zu models\n", static_cast<unsigned long long>(l.frames),
                    static_cast<unsigned long long>(l.loads), l.ms / 600, l.objects.size(), l.meshes.models.size());
        l.ms = 0;
    }
    return ok;
}

namespace {
// The view of a picture as the model itself has it (its place is where it is): what its rows make of a point, taken apart. False: they
// are not a camera's
bool panel_view(const PanelMoby& m, const PanelPlace& at, View& v) {
    const auto lane = [&](int c) { return Vec3{m.rows[c], m.rows[4 + c], m.rows[8 + c]}; };
    const auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    const auto cross = [](const Vec3& a, const Vec3& b) { return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    const auto with = [](const Vec3& a, float k, const Vec3& b, float q) { return Vec3{a.x * k + b.x * q, a.y * k + b.y * q, a.z * k + b.z * q}; };
    // (the game has both the depth and what divides by it below 0)
    const float sign = m.proj < 0 ? -1.0f : 1.0f, proj = m.proj * sign, w1 = m.rows[15] * sign;
    const Vec3 z = lane(2), w = with(lane(3), sign, {}, 0);
    // half the picture's sides from its middle, where the middle may be off the axis
    const float kx = 2 * proj / at.w, ky = 2 * proj / at.h;
    const float cx = 2 * (m.offset[0] - at.x0) / at.w - 1, cy = 2 * (m.offset[1] - at.y0) / at.h - 1;
    const Vec3 x = with(lane(0), kx, w, cx), y = with(lane(1), ky, w, cy);
    const float x1 = m.rows[12] * kx + w1 * cx, y1 = m.rows[13] * ky + w1 * cy;
    const float lx = std::sqrt(dot(x, x)), ly = std::sqrt(dot(y, y)), lw = std::sqrt(dot(w, w)), volume = dot(x, cross(y, w));
    if (!(proj > 0) || !(lx > 0) || !(ly > 0) || !(lw > 0) || !(std::fabs(volume) > 1e-4f * lx * ly * lw)) return false;
    // the z the GS gets is a line of the depth's inverse when z is one of w
    const float a = dot(z, w) / (lw * lw);
    const Vec3 rest = with(z, 1, w, -a);
    if (dot(rest, rest) > 1e-6f * dot(z, z)) return false;
    const Vec3 yw = cross(y, w), wx = cross(w, x), xy = cross(x, y);
    v.eye = with(with(yw, -x1 / volume, wx, -y1 / volume), 1, xy, -w1 / volume);
    v.right = with(x, 1 / lx, x, 0), v.up = with(y, 1 / ly, y, 0), v.forward = with(w, 1 / lw, w, 0);
    v.tan_x = lw / lx, v.tan_y = lw / ly;
    v.depth = {false, at.depth_a + at.depth_b * (a * proj + m.offset[2]), at.depth_b * (m.rows[14] - a * w1) * proj / lw};
    v.rows_up = true;  // (its first row is the highest, and y goes down in it)
    v.near_z = 0;
    const float clear = std::floor(std::clamp(std::max(m.rows[15] + m.offset[3], m.fog_min), 0.0f, 255.0f)) / 255.0f;
    v.fog_near_clear = v.fog_far_clear = clear;
    v.fog_colour = {static_cast<float>(at.fog_colour & 255) / 255.0f, static_cast<float>(at.fog_colour >> 8 & 255) / 255.0f, static_cast<float>(at.fog_colour >> 16 & 255) / 255.0f};
    return true;
}
}  // namespace

// orig: (host) see world_adapter.h
bool draw_panel_moby(uint32_t moby, const PanelPlace& at, const std::function<void(PanelMobys&)>& read) {
    static PanelMobys in;
    static uint64_t frame = ~0ull, drawn = 0;
    static bool good = false;
    LiveMobys& l = g_panel_mobys;
    if (!start_gpu()) return false;
    if (frame != evk::frame_number()) {  // (the renderer takes a frame's objects once)
        frame = evk::frame_number();
        in = PanelMobys{};
        read(in);
        std::vector<const Moby*> mobys;
        for (const PanelMoby& m : in.mobys) mobys.push_back(&m.moby);
        good = !mobys.empty() && in.all.indices != nullptr && in.all.textures != nullptr && models_loaded(l, *g_gpu.panel_objects, in.all, mobys);
        l.objects.clear();
        for (const PanelMoby& m : in.mobys) {
            if (!good) break;
            Moby own = m.moby;
            for (int i = 0; i < 16; ++i) own.world[i] = i % 5 == 0 ? 1.0f : 0.0f;
            own.centre[0] = own.centre[1] = own.centre[2] = 0, own.radius = 1e9f;  // (drawn if it is asked for)
            l.objects.push_back(moby_object(own, l.meshes, *model_of(l, m.moby)));
        }
        l.joints = moby_joints(in.all);
        l.slot = static_cast<int>(evk::frame_index());
        good = good && g_gpu.panel_objects->begin_frame(l.slot, l.objects, l.joints);
    }
    const auto no = [](const char* why) {
        ui_refused(why, 1);
        return false;
    };
    if (!good) return no("models in a panel that are not to be had");
    size_t i = 0;
    while (i < in.mobys.size() && in.mobys[i].moby.moby != moby) ++i;
    if (i == in.mobys.size()) return no("models in a panel not among the frame's");
    View v;
    if (!panel_view(in.mobys[i], at, v)) {
        const PanelMoby& m = in.mobys[i];
        char why[400];
        std::snprintf(why, sizeof why, "its view is not a camera's: %g %g %g %g, %g %g %g %g, %g %g %g %g, %g %g %g %g, proj %g, offset %g %g %g %g, %g x %g at %g %g", m.rows[0], m.rows[1], m.rows[2], m.rows[3], m.rows[4],
                      m.rows[5], m.rows[6], m.rows[7], m.rows[8], m.rows[9], m.rows[10], m.rows[11], m.rows[12], m.rows[13], m.rows[14], m.rows[15], m.proj, m.offset[0], m.offset[1], m.offset[2], m.offset[3],
                      at.w, at.h, at.x0, at.y0);
        static int said = 0;
        if (said++ < 3) std::printf("[native ui] %s\n", why);
        return no("models in a panel whose view is not a camera's");
    }
    cull_objects(std::span<const Object>(l.objects).subspan(i, 1), v, l.list[0]);
    for (uint32_t& k : l.list[0].items) k += static_cast<uint32_t>(i);
    const bool ok = in_game({0, 0, static_cast<int>(at.w) * at.scale, static_cast<int>(at.h) * at.scale}, l.slot, first_of_frame(), [] { return true; },
                            [&] { return g_gpu.panel_objects->draw(v, l.list[0]); });
    if (ok && ++drawn % 600 == 1) std::printf("[native ui] %llu models drawn into pictures\n", static_cast<unsigned long long>(drawn));
    return ok;
}

// orig: (host) see world_adapter.h
bool draw_shadows() {
    static const bool off = std::getenv("RAC1_NATIVE_SHADOWS") != nullptr && std::atoi(std::getenv("RAC1_NATIVE_SHADOWS")) == 0;
    MrpShadowFaces f;
    if (off || !mrp_shadows_faces(f)) return false;
    // (the GS's blend, (A - B) * C + D: here the darkening's, (its colour - the frame's) * FIX / 128 + the frame's)
    if ((f.alpha & 0xff) != 0x64) return false;
    const auto points = [](const std::vector<float>& v) { return std::span(reinterpret_cast<const Vec3*>(v.data()), v.size() / 3); };
    const auto channel = [&](int shift) { return static_cast<float>(f.rgba >> shift & 255) / 255.0f; };
    const Shadows s{points(*f.mark), points(*f.unmark), {channel(0), channel(8), channel(16)}, static_cast<float>(f.alpha >> 32 & 255) / 128.0f};
    const LiveMobys& l = g_mobys;
    const int x = std::max(l.at.x, 0), y = std::max(l.at.y, 0);
    const gpu::Rect area{x, y, static_cast<uint32_t>(std::max(l.at.x + l.at.w - x, 0)), static_cast<uint32_t>(std::max(l.at.y + l.at.h - y, 0))};
    const bool ok = in_game(l.at, l.slot, false, [&] { return g_gpu.shadows->begin_frame(l.slot, s); }, [&] { return g_gpu.shadows->draw(g_live.view, area); });
    static uint64_t frames = 0, refused = 0;
    if (!ok && refused++ == 0) std::fprintf(stderr, "[native shadows] the game's to draw\n");
    if (ok && ++frames % 600 == 0)
        std::printf("[native shadows] %llu frames drawn, %llu refused; now %zu faces in, %zu out\n", static_cast<unsigned long long>(frames), static_cast<unsigned long long>(refused),
                    s.front.size() / 3, s.back.size() / 3);
    return ok;
}

// orig: (host) see world_adapter.h
bool draw_deferred_mobys(bool mark) {
    LiveMobys& l = g_mobys;
    if (l.list[1].items.empty()) return false;
    mark = mark && evk::current_target().stencil_view != VK_NULL_HANDLE;
    in_game(l.at, l.slot, false, [] { return true; }, [&] { return g_gpu.objects->draw(g_live.view_mobys, l.list[1], mark); });
    l.list[1] = ObjectList{};
    return true;
}

namespace {
// The effects' textures on the device (the GPU waited for when they are others)
bool effects_loaded() {
    LiveEffects& p = g_effects;
    if (p.loaded || p.failed || p.sum == 0) return p.loaded;
    g_gpu.device->wait_idle();  // (the frames before may still use what goes)
    drop_effects();
    p.failed = true;
    uint32_t count = 0;
    if (!read_particle_textures(p.px, count) || count > static_cast<uint32_t>(kQuadTextures)) {
        std::fprintf(stderr, "[native effects] the game's to draw: their textures are not as they should be\n");
        return false;
    }
    p.texels = read_quad_textures();
    std::vector<EffectTexture> textures(static_cast<size_t>(kQuadTextures) + 8 * p.texels.size());
    const auto image = [&](uint32_t w, uint32_t h, uint32_t layers, const std::vector<uint32_t>& px) {
        gpu::Image* i = make_array(w, h, layers, 1, px);
        if (i != nullptr) p.images.push_back(i);
        else std::fprintf(stderr, "[native effects] the game's to draw: out of memory\n");
        return i;
    };
    gpu::Image* own = image(kParticleSide, kParticleSide, count, p.px);
    if (own == nullptr) return false;
    for (uint32_t i = 0; i < count; ++i) textures[i] = {{own, {1, 0, 1, 1}}, i};
    std::map<std::pair<uint32_t, uint32_t>, std::vector<uint32_t>> sizes;
    for (uint32_t i = 0; i < p.texels.size(); ++i)
        if (p.texels[i].w != 0) sizes[{p.texels[i].w, p.texels[i].h}].push_back(i);
    for (const auto& [size, which] : sizes) {
        std::vector<uint32_t> px;
        for (const uint32_t i : which) px.insert(px.end(), p.texels[i].px.begin(), p.texels[i].px.end());
        gpu::Image* im = image(size.first, size.second, static_cast<uint32_t>(which.size()), px);
        if (im == nullptr) return false;
        for (uint32_t layer = 0; layer < which.size(); ++layer)
            for (uint32_t how = 0; how < 8; ++how)
                textures[static_cast<size_t>(kQuadTextures) + 8 * which[layer] + how] = {
                    {im, {static_cast<uint8_t>((how & kTexNearest) == 0), 0, static_cast<uint8_t>((how & kTexRepeatU) == 0), static_cast<uint8_t>((how & kTexRepeatV) == 0)}}, layer};
    }
    g_gpu.effects->textures(textures);
    std::printf("[native effects] frame %llu: %u particle textures, %zu others of %zu sizes\n", static_cast<unsigned long long>(g_frame), count, p.texels.size(), sizes.size());
    p.failed = false;
    return p.loaded = true;
}
}  // namespace

// orig: (host) see world_adapter.h
void effects_frame_begin() {
    if (g_effects.on) native_world::noted_begin();
}
uint32_t effects_noted() { return g_effects.on ? native_world::noted() : 0; }

// orig: (host) see world_adapter.h
bool effects_range(bool widened, EffectKind kind, uint32_t from, uint32_t to, EffectRange& out) {
    LiveEffects& p = g_effects;
    const int w = widened ? 1 : 0, k = kind == EffectKind::Particles ? 0 : 1;
    if (effects_mode() == Mode::Off || g_live.drawn != evk::frame_number()) return false;  // (the world is the game's)
    if (k == 0) from = 0, to = p.count[w][0];
    if (from >= to || to > p.count[w][k] || (k == 0 && p.unknown[w] != 0) || !effects_loaded()) return false;
    out = {p.first[w][k] + from, to - from};
    for (uint32_t i = 0; i < out.count; ++i)
        if (const int32_t t = (p.all[out.first + i].texture - kQuadTextures) / 8;
            p.strange[out.first + i] != 0 || (p.all[out.first + i].texture >= kQuadTextures && (t >= static_cast<int32_t>(p.texels.size()) || p.texels[static_cast<size_t>(t)].w == 0))) {
            if (p.refused++ % 600 == 0) {
                const EffectQuad& q = p.all[out.first + i];
                std::printf("[native effects] frame %llu: a quad is the game's to draw (texture %d, %s, why %x; %llu so far)\n", static_cast<unsigned long long>(g_frame), q.texture, q.adds ? "adds" : "covers", p.strange[out.first + i],
                            static_cast<unsigned long long>(p.refused));
            }
            return false;
        }
    return true;
}

// orig: (host) see world_adapter.h
bool particles_certain() {
    const LiveEffects& p = g_effects;
    return effects_mode() == Mode::Draw && p.loaded && !p.failed && p.sum != 0 && p.unknown[0] == 0 && p.unknown[1] == 0;
}

// orig: (host) see world_adapter.h
bool draw_effects(const EffectRange& range, int x, int y, int w, int h) {
    LiveEffects& p = g_effects;
    const int slot = static_cast<int>(evk::frame_index());
    const bool ok = in_game({x, y, w, h}, slot, false, [&] {
        if (p.given != evk::frame_number()) p.given = evk::frame_number(), p.good = g_gpu.effects->begin_frame(slot, p.all), ++p.frames;
        return p.good;
    }, [&] { return g_gpu.effects->draw(g_live.view, range.first, range.count); });
    p.drawn += range.count;
    if (p.frames % 600 == 0 && p.given == evk::frame_number() && range.first == 0)
        std::printf("[native effects] %llu frames with some, %llu drawn; now %zu\n", static_cast<unsigned long long>(p.frames), static_cast<unsigned long long>(p.drawn), p.all.size());
    return ok;
}

// orig: (host) see world_adapter.h
bool checking_effects() { return effects_mode() == Mode::Check && g_frame % 20 == 0; }
bool effects_are_the_games() { return effects_mode() == Mode::Check; }

namespace {
void check_particles(std::span<const EffectQuad> quads, const std::vector<EffectPrim>& prims) {
    const View& v = g_live.view;
    static int said = 0;
    size_t want = 0;
    for (const EffectQuad& q : quads) want += q.shape == EffectQuad::Shape::Line ? 1 : 2;
    const auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    const auto pixel = [&](const Vec3& p, float out[2]) {  // of a picture 1440 high
        const Vec3 d{p.x - v.eye.x, p.y - v.eye.y, p.z - v.eye.z};
        const float z = std::max(dot(d, v.forward), 1.0e-3f);
        out[0] = dot(d, v.right) / (z * v.tan_y) * 720.0f, out[1] = dot(d, v.up) / (z * v.tan_y) * 720.0f;
    };
    struct {
        size_t corners = 0, off = 0, uv = 0, colour = 0, texels = 0, state = 0;
        float most = 0, most_uv = 0;
        int most_colour = 0;
    } n[4];
    size_t k = 0;
    if (want != prims.size()) {
        if (said++ < 40) std::printf("[native effects] check, frame %llu: %zu triangles and lines, the game's are %zu\n", static_cast<unsigned long long>(g_frame), want, prims.size());
        return;
    }
    for (const EffectQuad& q : quads) {
        auto& m = n[static_cast<size_t>(q.shape)];
        const Vec3 d{q.at.x - v.eye.x, q.at.y - v.eye.y, q.at.z - v.eye.z};
        const float z = dot(d, v.forward);
        const float seen = std::clamp(std::min((z - q.fade_near) / std::max(q.fade_in, 1.0e-9f), (q.fade_far - z) / std::max(q.fade_out, 1.0e-9f)), 0.0f, 1.0f);
        Vec3 at[4];
        const bool ends = q.shape == EffectQuad::Shape::Ribbon || q.shape == EffectQuad::Shape::Line;
        for (uint32_t c = 0; c < 4; ++c) {
            const Vec3& a = q.corner[ends ? c >> 1 : c];
            at[c] = {q.at.x + a.x, q.at.y + a.y, q.at.z + a.z};
            if (q.shape == EffectQuad::Shape::Facing) {
                const float e = z / (z + q.ease);
                at[c] = {q.at.x + (v.right.x * a.x + v.up.x * a.y) * e, q.at.y + (v.right.y * a.x + v.up.y * a.y) * e, q.at.z + (v.right.z * a.x + v.up.z * a.y) * e};
            } else if (q.shape == EffectQuad::Shape::Ribbon) {
                const Vec3 l{q.corner[1].x - q.corner[0].x, q.corner[1].y - q.corner[0].y, q.corner[1].z - q.corner[0].z};
                const Vec3 s{l.y * d.z - l.z * d.y, l.z * d.x - l.x * d.z, l.x * d.y - l.y * d.x};
                const float w = ((c & 1) != 0 ? -1.0f : 1.0f) * ((c >> 1) == 0 ? q.width : q.width_end) / std::max(std::sqrt(dot(s, s)), 1.0e-12f);
                at[c] = {at[c].x + s.x * w, at[c].y + s.y * w, at[c].z + s.z * w};
            }
        }
        const uint32_t parts = q.shape == EffectQuad::Shape::Line ? 1 : 2;
        for (uint32_t t = 0; t < parts; ++t, ++k) {
            const EffectPrim& p = prims[k];
            bool bad = p.corners != (parts == 1 ? 2 : 3);
            m.state += (p.alpha & 0xff) != (q.adds ? 0x48u : 0x44u) || p.writes_z;
            for (int i = 0; i < p.corners && !bad; ++i) {
                const uint32_t c = parts == 1 ? 2 * static_cast<uint32_t>(i) : t + static_cast<uint32_t>(i);
                const uint32_t rgba = q.rgba[ends ? c >> 1 : c];
                float a[2], b[2];
                pixel(at[c], a), pixel({p.at[i][0], p.at[i][1], p.at[i][2]}, b);
                const float off = std::hypot(a[0] - b[0], a[1] - b[1]);
                const float uv = parts == 1 ? 0.0f : std::max(std::fabs(p.uv[i][0] - q.uv[c][0]), std::fabs(p.uv[i][1] - q.uv[c][1]));
                int colour = 0;
                for (int l = 0; l < 4; ++l)
                    colour = std::max(colour, std::abs(static_cast<int>(p.rgba[i][l]) - static_cast<int>(static_cast<float>(rgba >> (8 * l) & 255) * (l == 3 ? seen : 1.0f))));
                ++m.corners, m.off += off > 1.0f, m.uv += uv > 0.01f, m.colour += colour > 1;
                m.most = std::max(m.most, off), m.most_uv = std::max(m.most_uv, uv), m.most_colour = std::max(m.most_colour, colour);
                if ((off > 1.0f || uv > 0.01f || colour > 1) && said++ < 24)
                    std::printf("[native effects] check, frame %llu: shape %d, triangle %u, corner %u, depth %.2f: %.1f,%.1f uv %.2f,%.2f alpha %.1f; the game's %.1f,%.1f uv %.2f,%.2f rgba %u %u %u %u\n",
                                static_cast<unsigned long long>(g_frame), static_cast<int>(q.shape), t, c, z, a[0], a[1], q.uv[c][0], q.uv[c][1], static_cast<float>(rgba >> 24) * seen, b[0],
                                b[1], p.uv[i][0], p.uv[i][1], p.rgba[i][0], p.rgba[i][1], p.rgba[i][2], p.rgba[i][3]);
            }
            if (bad && said++ < 24) std::printf("[native effects] check: a primitive of %d corners where the shape is %d\n", p.corners, static_cast<int>(q.shape));
            if (p.texels != nullptr && q.texture >= 0 && t == 0) {
                constexpr size_t kPixels = kParticleSide * kParticleSide;
                const size_t first = static_cast<size_t>(q.texture) * kPixels;
                bool same = p.texels->size() == kPixels && first + kPixels <= g_effects.px.size();
                for (size_t i = 0; same && i < kPixels; ++i) {
                    const uint32_t x = (*p.texels)[i], y = g_effects.px[first + i];
                    same = (x & 0xffffff) == (y & 0xffffff) && std::min(255u, 2 * (x >> 24)) == y >> 24;
                }
                m.texels += !same;
            }
        }
    }
    const char* const names[4] = {"flat", "facing", "line", "ribbon"};
    for (size_t s = 0; s < 4; ++s)
        if (n[s].corners != 0)
            std::printf("[native effects] check, frame %llu, %s: %zu corners, %zu over a pixel off (the most %.2f), %zu other uv (%.2f), %zu other colours (%d), %zu other textures, %zu other states\n",
                        static_cast<unsigned long long>(g_frame), names[s], n[s].corners, n[s].off, static_cast<double>(n[s].most), n[s].uv, static_cast<double>(n[s].most_uv), n[s].colour,
                        n[s].most_colour, n[s].texels, n[s].state);
}

// Quads cut at the picture's sides have corners of their own: those that are still a quad's are compared, with its texture
void check_quads(std::span<const EffectQuad> quads, const std::vector<EffectPrim>& prims) {
    static struct {
        uint64_t corners = 0, cut = 0, uv = 0, colour = 0, texels = 0, adds = 0, fog = 0, hazy = 0, calls = 0;
        double most = 0;
    } n;
    static int said = 0;
    const View& v = g_live.view;
    const auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    const auto pixel = [&](const Vec3& p, float out[2]) {
        const Vec3 d{p.x - v.eye.x, p.y - v.eye.y, p.z - v.eye.z};
        const float z = std::max(dot(d, v.forward), 1.0e-3f);
        out[0] = dot(d, v.right) / (z * v.tan_y) * 720.0f, out[1] = dot(d, v.up) / (z * v.tan_y) * 720.0f;
        return dot(d, v.forward);
    };
    for (const EffectPrim& p : prims)
        for (int i = 0; i < p.corners; ++i) {
            float b[2], best = 1.0e30f;
            pixel({p.at[i][0], p.at[i][1], p.at[i][2]}, b);
            const EffectQuad* of = nullptr;
            uint32_t corner = 0;
            int worst = 0;
            float uv = 0;
            for (const EffectQuad& q : quads)
                for (uint32_t c = 0; c < 4; ++c) {
                    const Vec3& a = q.corner[c];
                    Vec3 at{q.at.x + a.x, q.at.y + a.y, q.at.z + a.z};
                    if (q.shape == EffectQuad::Shape::Facing)
                        at = {q.at.x + v.right.x * a.x + v.up.x * a.y, q.at.y + v.right.y * a.x + v.up.y * a.y, q.at.z + v.right.z * a.x + v.up.z * a.y};
                    float s[2];
                    if (pixel(at, s) <= 0.01f) continue;
                    const float off = std::hypot(s[0] - b[0], s[1] - b[1]);
                    if (off > 3.0f) continue;
                    const float du = std::max(std::fabs(p.uv[i][0] - q.uv[c][0]), std::fabs(p.uv[i][1] - q.uv[c][1]));
                    int dc = 0;
                    for (int l = 0; l < 4; ++l) dc = std::max(dc, std::abs(static_cast<int>(p.rgba[i][l]) - static_cast<int>(q.rgba[c] >> (8 * l) & 255)));
                    const float cost = off + 100.0f * du + static_cast<float>(dc);  // (several may meet at a point)
                    if (cost < best) best = cost, of = &q, corner = c, worst = dc, uv = du, n.most = std::max(n.most, static_cast<double>(du < 0.01f && dc <= 1 ? off : 0.0f));
                }
            if (of == nullptr) {
                ++n.cut;
                continue;
            }
            ++n.corners, n.uv += uv > 0.01f, n.colour += worst > 1, n.fog += (p.prim & 0x20) != 0 && std::lround(of->clear * 255.0f) != static_cast<long>(p.fog), n.hazy += of->clear < 1.0f;
            const bool adds = (p.alpha & 0xff) == 0x48;
            n.adds += adds != of->adds;
            if ((uv > 0.01f || worst > 1 || adds != of->adds) && said++ < 24)
                std::printf("[native effects] check, frame %llu: a %s quad's corner %u: uv %.3f,%.3f rgba %08x; the game's %.3f,%.3f %u %u %u %u, ALPHA %x\n", static_cast<unsigned long long>(g_frame),
                            of->shape == EffectQuad::Shape::Facing ? "facing" : "flat", corner, of->uv[corner][0], of->uv[corner][1], of->rgba[corner], p.uv[i][0], p.uv[i][1], p.rgba[i][0],
                            p.rgba[i][1], p.rgba[i][2], p.rgba[i][3], p.alpha);
            if (i == 0 && p.texels != nullptr && of->texture >= kQuadTextures) {
                const size_t t = static_cast<size_t>(of->texture - kQuadTextures) / 8;
                bool same = t < g_effects.texels.size() && g_effects.texels[t].px.size() == p.texels->size();
                for (size_t k = 0; same && k < p.texels->size(); ++k) {
                    const uint32_t x = (*p.texels)[k], y = g_effects.texels[t].px[k];
                    same = (x & 0xffffff) == (y & 0xffffff) && std::min(255u, 2 * (x >> 24)) == y >> 24;
                }
                if (!same && n.texels++ < 8) std::printf("[native effects] check, frame %llu: texture %zu is not the game's\n", static_cast<unsigned long long>(g_frame), t);
            }
        }
    if (++n.calls % 50 == 1)
        std::printf("[native effects] check, frame %llu, quads so far: %llu corners, %.2f pixels off at most, %llu of cut ones; %llu other uv, %llu other colours, %llu other textures, %llu other blends, "
                    "%llu in fog, %llu in another\n", static_cast<unsigned long long>(g_frame), static_cast<unsigned long long>(n.corners), n.most, static_cast<unsigned long long>(n.cut),
                    static_cast<unsigned long long>(n.uv), static_cast<unsigned long long>(n.colour), static_cast<unsigned long long>(n.texels), static_cast<unsigned long long>(n.adds),
                    static_cast<unsigned long long>(n.hazy), static_cast<unsigned long long>(n.fog));
}
}  // namespace

// orig: (host) see world_adapter.h
void check_effects(EffectKind kind, const EffectRange& range, const std::vector<EffectPrim>& prims) {
    const std::span<const EffectQuad> quads = std::span<const EffectQuad>(g_effects.all).subspan(range.first, range.count);
    if (kind == EffectKind::Particles) check_particles(quads, prims);
    else check_quads(quads, prims);
    static std::map<std::array<uint32_t, 5>, int> states;
    for (const EffectPrim& p : prims)
        if (++states[{p.alpha, p.test, p.prim, p.clamp, static_cast<uint32_t>(kind)}] == 1)
            std::printf("[native effects] check, %s: ALPHA %x TEST %x PRIM %x CLAMP %x, %s Z\n", kind == EffectKind::Particles ? "particles" : "quads", p.alpha, p.test, p.prim, p.clamp,
                        p.writes_z ? "writes" : "does not write");
}

// orig: (host) see world_adapter.h
bool surfaces_wanted() {
    static const bool on = [] {
        const char* e = std::getenv("RAC1_NATIVE_SURFACES");
        return asked_to_draw() && (e == nullptr || std::atoi(e) != 0);
    }();
    return on;
}

namespace {
// A run's state as the engine's; what it lacks, or null
const char* surface_state(const SurfaceRun& r, SurfaceBatch& b) {
    const uint32_t f = r.flags, function = f >> 1 & 3, blend = f >> 24 & 3;
    const bool tested = (f >> 6 & 1) != 0;
    const uint32_t how = f >> 7 & 7, fail = f >> 22 & 3;
    const float ref = static_cast<float>(f >> 10 & 255) / 128.0f;
    if (!r.tests_depth) return "seen through everything";
    if ((f & 1) != 0 && function > 1) return "a highlight";
    using Mix = SurfaceBatch::Mix;
    b.mix = blend == 0 ? Mix::Solid : blend == 1 ? Mix::Adds : Mix::Covers;
    if (blend == 3) {  // (the constant's share of it: over, or added to, what is behind)
        const uint32_t kind = r.alpha & 0xff;
        b.opacity = static_cast<float>(r.alpha >> 32 & 255) / 128.0f;
        if (kind != 0x62 && kind != 0x64 && kind != 0x68 && !(kind == 0xa1 && b.opacity == 1.0f)) return "another blend";
        b.mix = kind == 0x68 ? Mix::Adds : kind == 0xa1 || kind == 0x62 ? Mix::Takes : Mix::Covers;
    }
    b.writes_depth = r.writes_depth;
    if (tested && how == 0) {  // (no pixel passes: nothing, the colour alone, or the depth alone)
        if (fail == 2 && r.writes_depth) return "the depth of what is not drawn";
        if (fail == 0 || fail == 2) b.cut = 1.0e30f;
        b.writes_depth = false;
    } else if (tested && how != 1) {
        if (how != 5 && how != 6) return "another alpha test";
        const float cut = how == 5 ? ref : ref + 0.5f / 128.0f;
        if (fail == 0 || (fail == 2 && !r.writes_depth)) b.cut = cut;
        else if (r.writes_depth && fail == 2) return "the depth of what is not drawn";
        else b.depth_cut = cut;  // (the colour of all of it)
    }
    b.texture_alpha = (f >> 3 & 1) != 0;
    b.fog_colour = {static_cast<float>(r.fog_colour & 255) / 255.0f, static_cast<float>(r.fog_colour >> 8 & 255) / 255.0f, static_cast<float>(r.fog_colour >> 16 & 255) / 255.0f};
    b.clear_least = r.fog_least / 255.0f, b.clear_most = r.fog_most / 255.0f;
    return nullptr;
}
gpu::Image* surface_image(const SurfaceRun& r) {
    LiveSurfaces& s = g_surfaces;
    LiveSurfaces::Image& i = s.images[r.texture];
    i.frame = evk::frame_number();
    if (i.image != nullptr) return i.image;
    if (r.texels->size() < static_cast<size_t>(r.w) * r.h) return nullptr;
    std::vector<uint32_t> px(r.texels->begin(), r.texels->begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(r.w) * r.h));
    for (uint32_t& p : px) p = (p & 0xffffff) | std::min(255u, 2 * (p >> 24)) << 24;
    ++s.made;
    return i.image = make_array(r.w, r.h, 1, 1, px);
}
// A run's texture among the frame's; false: it cannot be had
bool surface_texture(const SurfaceRun& r, const gpu::Sampler& sampler, SurfaceBatch& b) {
    LiveSurfaces& s = g_surfaces;
    b.texture = static_cast<int32_t>(s.textures.size());
    if (const TurningTexture t = r.texels->size() == static_cast<size_t>(r.w) * r.h && !s.images.contains(r.texture) ? turning_texture(*r.texels) : TurningTexture{}; t.key != 0) {
        LiveSurfaces::Image& i = s.images[t.key];
        i.frame = evk::frame_number();
        std::vector<uint32_t> px;
        if (i.image == nullptr && !i.failed) {
            if (read_turning_texture(t, *r.texels, px)) i.image = make_array(r.w, r.h, 2, 1, px), ++s.made;
            i.failed = i.image == nullptr;
            if (i.failed) std::printf("[native surfaces] frame %llu: a texture between two is not what they give\n", static_cast<unsigned long long>(g_frame));
        }
        if (i.image != nullptr) {
            s.textures.push_back({{i.image, sampler}, 0}), s.textures.push_back({{i.image, sampler}, 1});
            b.next = b.texture + 1, b.turned = t.turned;
            return true;
        }
    }
    gpu::Image* image = surface_image(r);
    s.textures.push_back({{image, sampler}, 0});
    return image != nullptr;
}
}  // namespace

// orig: (host) see world_adapter.h
bool add_surfaces(const std::vector<SurfacePoint>& points, const std::vector<SurfaceRun>& runs, EffectRange& out) {
    LiveSurfaces& s = g_surfaces;
    if (!surfaces_wanted() || runs.empty() || g_live.drawn != evk::frame_number()) return false;  // (the world is the game's)
    std::vector<SurfaceBatch> batches(runs.size());
    for (size_t i = 0; i < runs.size(); ++i)
        if (const char* lacks = surface_state(runs[i], batches[i])) {
            if (++s.refused[lacks] == 1)
                std::printf("[native surfaces] frame %llu: the game's to draw, %s (flags %08x, ALPHA %llx)\n", static_cast<unsigned long long>(g_frame), lacks, runs[i].flags,
                            static_cast<unsigned long long>(runs[i].alpha));
            return false;
        }
    const uint64_t frame = evk::frame_number();
    if (s.given != frame) {
        s.given = frame;
        s.textures.clear();
        if (s.images.size() > 256) {  // (what no frame still running has)
            for (auto it = s.images.begin(); it != s.images.end();)
                if (it->second.frame + 8 < frame) {
                    if (it->second.image != nullptr) g_gpu.device->destroy(it->second.image);
                    it = s.images.erase(it);
                } else ++it;
        }
        g_gpu.surfaces->begin_frame(static_cast<int>(evk::frame_index()));
        if (++s.frames % 600 == 0)
            std::printf("[native surfaces] frame %llu: %llu triangles so far, %zu textures, %llu made\n", static_cast<unsigned long long>(g_frame), static_cast<unsigned long long>(s.drawn), s.images.size(),
                        static_cast<unsigned long long>(s.made));
    }
    std::vector<SurfaceVertex> vertices(points.size());
    for (size_t i = 0; i < runs.size(); ++i) {
        const SurfaceRun& r = runs[i];
        SurfaceBatch& b = batches[i];
        b.first = r.first, b.count = r.count;
        const bool textured = (r.flags & 1) != 0, plain = textured && (r.flags >> 1 & 3) == 1, smooth = (r.flags >> 4 & 1) != 0, fogged = (r.flags >> 5 & 1) != 0;
        if (textured) {
            const auto clamp = [&](uint32_t bit) { return static_cast<uint8_t>((r.flags >> bit & 1) == 0); };
            if (r.texels == nullptr || !surface_texture(r, {static_cast<uint8_t>(r.flags >> 18 & 1), 0, clamp(19), clamp(20)}, b)) return false;
        }
        if (!fogged) b.clear_least = 0, b.clear_most = 1;
        for (uint32_t k = r.first; k < r.first + r.count; ++k) {
            const SurfacePoint& p = points[k];
            const uint8_t* c = points[smooth ? k : r.first + (k - r.first) / 3 * 3 + 2].rgba;  // (one colour: the last corner's)
            SurfaceVertex& v = vertices[k];
            v.at = {p.at[0], p.at[1], p.at[2]}, v.uv[0] = p.uv[0], v.uv[1] = p.uv[1];
            uint32_t rgb = static_cast<uint32_t>(c[0]) | static_cast<uint32_t>(c[1]) << 8 | static_cast<uint32_t>(c[2]) << 16, a = c[3];
            if (plain) rgb = 0x808080, a = b.texture_alpha ? 0x80 : a;
            else if (!textured) rgb = static_cast<uint32_t>((c[0] + 1) / 2) | static_cast<uint32_t>((c[1] + 1) / 2) << 8 | static_cast<uint32_t>((c[2] + 1) / 2) << 16;  // (255 = 1)
            v.rgba = rgb | a << 24;
            v.clear = fogged ? p.fog / 255.0f : 1.0f;
        }
    }
    g_gpu.surfaces->textures(s.textures);
    out.first = g_gpu.surfaces->add(vertices, batches), out.count = static_cast<uint32_t>(batches.size());
    if (out.first == ~0u) return false;
    s.drawn += points.size() / 3;
    return true;
}

// orig: (host) see world_adapter.h
bool draw_surfaces(const EffectRange& range, int x, int y, int w, int h) {
    return in_game({x, y, w, h}, static_cast<int>(evk::frame_index()), false, [] { return true; }, [&] { return g_gpu.surfaces->draw(g_live.view, range.first, range.count); });
}

// orig: (host) see world_adapter.h
bool ui_wanted() {
    static const bool on = [] {
        const char* e = std::getenv("RAC1_NATIVE_UI");  // (unset: on with the engine's drawing of the world)
        const char* w = std::getenv("RAC1_NATIVE_WORLD");
        return e != nullptr ? std::atoi(e) != 0 : w != nullptr && std::strcmp(w, "draw") == 0;
    }();
    return on && evk::is_active();
}

// orig: (host) see world_adapter.h
void ui_refused(const char* why, uint64_t triangles) {
    if ((g_ui.refused[why] += triangles) == triangles)
        std::printf("[native ui] frame %llu: the game's to draw, %s\n", static_cast<unsigned long long>(g_frame), why);
}

// orig: (host) see world_adapter.h
void ui_panels_gone() {
    for (auto& [key, p] : g_ui.panels) g_ui.gone.push_back(std::move(p));
    g_ui.panels.clear();
}

// orig: (host) see world_adapter.h
void ui_report() {
    const LiveUi& s = g_ui;
    if (!ui_wanted()) return;
    std::printf("[native ui] %llu frames with some, %llu triangles, %llu textures made; the game's:", static_cast<unsigned long long>(s.frames), static_cast<unsigned long long>(s.drawn),
                static_cast<unsigned long long>(s.made));
    for (const auto& [why, n] : s.refused) std::printf(" %llu %s;", static_cast<unsigned long long>(n), why.c_str());
    std::printf("\n");
}

// orig: (host) see world_adapter.h
bool draw_ui(const std::vector<UiPoint>& points, const std::vector<UiRun>& runs, float fb_w, float fb_h, int x, int y, int w, int h, bool panel) {
    if (runs.empty() || w <= 0 || h <= 0 || fb_w <= 0 || fb_h <= 0) return true;
    if (!start_gpu()) return false;
    LiveUi& s = g_ui;
    const uint64_t frame = evk::frame_number();
    const int slot = static_cast<int>(evk::frame_index());
    if (s.given != frame) {
        s.given = frame;
        for (auto it = s.images.begin(); it != s.images.end();)  // (what no frame still running has, and none has had for a while)
            if (it->second.frame + 600 < frame) {
                if (it->second.image != nullptr) g_gpu.device->destroy(it->second.image);
                it = s.images.erase(it);
            } else ++it;
        for (size_t i = s.gone.size(); i-- > 0;)
            if (s.gone[i].frame + 8 < frame) drop_panel(s.gone[i]), s.gone.erase(s.gone.begin() + static_cast<std::ptrdiff_t>(i));
        g_gpu.ui->begin_frame(slot);
        ++s.frames;
    }
    std::vector<UiVertex> vertices(points.size());
    for (size_t i = 0; i < points.size(); ++i) {
        const UiPoint& p = points[i];
        UiVertex& v = vertices[i];
        v.at[0] = p.at[0], v.at[1] = p.at[1], v.uv[0] = p.uv[0], v.uv[1] = p.uv[1], v.rgba = p.rgba, v.depth = p.depth, v.over = p.over;
        std::copy(std::begin(p.cell), std::end(p.cell), v.cell);
    }
    std::vector<EffectTexture> textures;
    struct Part {
        UiDrawList list;
        std::vector<UiBatch> batches;
    };
    std::vector<Part> parts;  // (by how narrow the frame is in the window: one list each)
    for (const UiRun& r : runs) {
        UiBatch b;
        b.first = r.first, b.count = r.count;
        using Mix = UiBatch::Mix;
        b.mix = !r.blends ? Mix::Solid : (r.alpha & 15) == 8 ? Mix::Adds : (r.alpha & 15) == 2 ? Mix::Takes : Mix::Covers;
        b.opacity = r.opacity, b.depth_cut = r.depth_cut;
        b.cut = r.cut, b.texture_alpha = r.texture_alpha, b.vertex_colour = !r.plain;
        b.tests_depth = r.tests_depth, b.writes_depth = r.writes_depth, b.nearer_alone = r.nearer_alone;
        if (r.panel != nullptr) {
            gpu::Image* image = panel_image(r.panel, r.w, r.h);
            if (image == nullptr) return false;
            b.texture = static_cast<int32_t>(textures.size());
            textures.push_back({{image, {static_cast<uint8_t>(r.linear), 0, static_cast<uint8_t>(!r.repeat_u), static_cast<uint8_t>(!r.repeat_v)}}, 0});
        } else if (r.texels != nullptr) {
            LiveUi::Image& i = s.images[r.texture];
            i.frame = frame;
            if (i.image == nullptr) {
                const size_t n = static_cast<size_t>(r.w) * r.h;
                if (n == 0 || r.texels->size() < n) return false;
                std::vector<uint32_t> px(r.texels->begin(), r.texels->begin() + static_cast<std::ptrdiff_t>(n));
                // (the title's has 255, twice all of it: such a one as it is, and its vertices twice as much)
                i.twice = std::any_of(px.begin(), px.end(), [](uint32_t p) { return p >> 24 > 0x80; });
                if (!i.twice)
                    for (uint32_t& p : px) p = (p & 0xffffff) | std::min(255u, 2 * (p >> 24)) << 24;
                i.image = make_array(r.w, r.h, 1, 1, px);
                if (i.image == nullptr) return false;
                ++s.made;
            }
            if (i.twice && r.texture_alpha)
                for (uint32_t v = r.first; v < r.first + r.count; ++v) vertices[v].rgba = (vertices[v].rgba & 0xffffff) | std::min(255u, 2 * (vertices[v].rgba >> 24)) << 24;
            b.texture = static_cast<int32_t>(textures.size());
            textures.push_back({{i.image, {static_cast<uint8_t>(r.linear), 0, static_cast<uint8_t>(!r.repeat_u), static_cast<uint8_t>(!r.repeat_v)}}, 0});
        }
        if (parts.empty() || parts.back().list.shape != r.narrow * static_cast<float>(w) / static_cast<float>(h)) {
            parts.emplace_back();
            parts.back().list.rows_up = !panel, parts.back().list.reversed_depth = false;
            parts.back().list.width = fb_w, parts.back().list.height = fb_h, parts.back().list.shape = r.narrow * static_cast<float>(w) / static_cast<float>(h);
        }
        const UiPlace p = ui_place(parts.back().list, UiBatch::Side::Middle, static_cast<float>(w), static_cast<float>(h));
        const float left = static_cast<float>(r.scissor[0] - x), low = static_cast<float>(r.scissor[1] - y);
        b.clip[0] = (left - p.x[1]) / p.x[0], b.clip[2] = (left + static_cast<float>(r.scissor[2]) - p.x[1]) / p.x[0];
        b.clip[3] = (low - p.y[1]) / p.y[0], b.clip[1] = (low + static_cast<float>(r.scissor[3]) - p.y[1]) / p.y[0];
        if (panel) std::swap(b.clip[1], b.clip[3]);
        parts.back().batches.push_back(b);
        s.drawn += r.count / 3;
    }
    g_gpu.ui->textures(textures);
    return in_game({x, y, w, h}, slot, first_of_frame(), [] { return true; }, [&] {
        bool ok = true;
        for (Part& p : parts) {
            const uint32_t first = p.batches.front().first, end = p.batches.back().first + p.batches.back().count;  // (each list its own vertices)
            for (UiBatch& b : p.batches) b.first -= first;
            p.list.vertices = std::span<const UiVertex>(vertices).subspan(first, end - first), p.list.batches = p.batches;
            ok &= g_gpu.ui->draw({x, y, static_cast<uint32_t>(w), static_cast<uint32_t>(h)}, p.list);
        }
        return ok;
    });
}

// orig: (host) see world_adapter.h
void shutdown() {
    if (g_gpu.device != nullptr) {
        g_gpu.device->wait_idle();
        drop_textures(g_live.cap);
        drop_mobys(g_mobys);
        drop_mobys(g_panel_mobys);
    }
    g_live = Live{};
    drop_sky();
    g_sky = LiveSky{};
    drop_effects();
    drop_surfaces();
    drop_ui();
    g_gpu.ui.reset();
    g_gpu.surfaces.reset();
    g_gpu.effects.reset();
    g_gpu.sky.reset();
    g_gpu.shadows.reset();
    g_gpu.objects.reset();
    g_gpu.panel_objects.reset();
    g_gpu.renderer.reset();
    g_gpu.device.reset();
}

}  // namespace rac1::native_world
