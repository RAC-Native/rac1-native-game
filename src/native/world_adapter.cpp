// orig: (host) see world_adapter.h
#include <native/world_adapter.h>

#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/render/mrp_lod.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/gs/gs_emu.h>
#include <rac/scene/world_cull.h>
#include <rac/scene/world_renderer.h>
#include <rac/vk/gpu_vk_device.h>
#include <rac/vk/vk_context.h>
#include <rac/scene/shaders.h>
#include <rac/vk/vk_backend.h>
#include <formats/host_meshes.h>
#include <bit>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <tuple>
#include <utility>

namespace rac1::native_world {

namespace {
namespace gpu = ::rac::gpu;
namespace evk = ::rac::vk;
using namespace ::rac::scene;
constexpr SceneShaders kIds = scene_shader_ids(1);
constexpr int kSlots = static_cast<int>(evk::kFramesInFlight);  // (the renderers'; the device has one more, the uploads': kUploadSlot)
constexpr int kUploadSlot = kSlots;

uint32_t g_outside = 0;  // reads past the game's memory in this capture
uint32_t ru(uint32_t a) {
    if (a >= ee_game_ram_end()) {
        ++g_outside;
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
    if constexpr (std::endian::native == std::endian::little) return memory;
    return (memory >> 24) | ((memory >> 8) & 0xff00u) | ((memory << 8) & 0xff0000u) | (memory << 24);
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
            }
    }
    void find_textures(const std::vector<mrp::Texture> (&all)[3], const mrpw::World& w) {
        for (int k = 0; k < 4; ++k) levels[k].assign(table(all, k).size(), kMips);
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
                if (fresh) arrays.push_back({t.width, t.height, {}, nullptr});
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
            const auto id = static_cast<uint32_t>(terrain.size());
            parent[r] = id;
            terrain.emplace_back();
            const TerrainVertex v = fill(r);
            terrain[id] = v;
            return id;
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
};

struct Gpu {
    bool failed = false;
    std::unique_ptr<gpu::Device> device;
    std::unique_ptr<WorldRenderer> renderer;
} g_gpu;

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
            const mrp::Texture& t = c.mesh.table(all, kind)[index];
            add_texels(t, a.w, a.h, c.mips.back(), c.mesh.levels[kind][index], out);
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
    v.depth = {false, 0.5f * scale + 0.5f, 0.5f * (m[14] - scale * m[15]) / lz};
    v.rows_up = true;
    return v;
}

// Host meshes live in the tie asset but have no EE records. Their scale is baked into the
// placement. Only detail 0 exists. Section membership and the radial limit are checked per view.
struct Host {
    uint32_t first = 0, first_class = 0, first_mesh = 0, first_tie = 0;
    uint32_t mask = 0;
    std::vector<uint8_t> sections;
    std::vector<mrpw::HostMeshInstance> dynamic;
    std::vector<Moved> moved;
};
// Reserve the slots once so an object appearing or disappearing never changes a WorldLevel span.
constexpr size_t kObjects = 256;  // mod_code.cpp MAX_OBJECTS
bool place(Capture& c, Host& host, const mrpw::World& w, const mrpw::HostMeshInstance& ci, size_t i) {
    uint32_t cls = ci.cls;
    if (i >= host.sections.size() && !w.host_class_map.empty()) {
        if (cls >= w.host_class_map.size() || w.host_class_map[cls] < 0) return false;
        cls = static_cast<uint32_t>(w.host_class_map[cls]);
    }
    if (cls < host.first_tie || cls >= w.ties.size()) return false;
    const auto& tie = w.ties[cls];
    WorldClass& k = c.classes[host.first_class + i];
    k.mesh = host.first_mesh + cls - host.first_tie;
    if (!c.mesh.meshes[k.mesh].part[0].count) return false;
    float b[4];
    std::memcpy(b, tie.header.data() + 0x30, sizeof b);
    for (int j = 0; j < 8; ++j)
        k.box.corner[j] = {b[0] + (j & 1 ? b[3] : -b[3]), b[1] + (j & 2 ? b[3] : -b[3]), b[2] + (j & 4 ? b[3] : -b[3])};
    const float sc = tie.scale * ci.scale;
    auto axis = [&](int j) { return Vec3{ci.rot[j][0] * sc, ci.rot[j][1] * sc, ci.rot[j][2] * sc}; };
    auto centre = [&](int j) { return ci.pos[j] + sc * (ci.rot[0][j] * b[0] + ci.rot[1][j] * b[1] + ci.rot[2][j] * b[2]); };
    WorldInstance& in = c.instances[host.first + i];
    in.bounds = {{centre(0), centre(1), centre(2)}, std::abs(sc) * b[3]};
    c.placements[host.first + i] = {axis(0), axis(1), axis(2), {ci.pos[0], ci.pos[1], ci.pos[2]}};
    for (size_t j = 0; j < 64; ++j) {
        const uint8_t* p = j < ci.palette.size() ? ci.palette[j].data() : ci.rgba;
        c.colours[in.colours + j] = p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
    }
    return true;
}
bool read_host(Capture& c, Host& host, const mrpw::World& w) {
    if (!mrpw::host_meshes_bound_any()) return true;
    host.first = static_cast<uint32_t>(c.instances.size());
    host.first_class = static_cast<uint32_t>(c.classes.size());
    host.first_mesh = static_cast<uint32_t>(c.mesh.meshes.size());
    host.first_tie = ru(OV(0x00160fbcu));
    for (size_t i = host.first_tie; i < w.ties.size(); ++i) c.mesh.meshes.push_back(c.mesh.tie(w.ties[i]));
    for (size_t i = 0; i < w.host_meshes.size() + kObjects; ++i) {
        WorldClass k;
        k.first_instance = static_cast<uint32_t>(c.instances.size());
        k.instance_count = i < w.host_meshes.size() ? 1 : 0;
        for (float& limit : k.lod) limit = k.max_distance;
        WorldInstance in;
        in.distance = k.max_distance;
        in.zone = 255;
        in.colours = static_cast<uint32_t>(c.colours.size());
        c.colours.resize(c.colours.size() + 64);
        c.instances.push_back(in);
        c.placements.emplace_back();
        c.classes.push_back(k);
        if (i < w.host_meshes.size()) {
            host.sections.push_back(w.host_meshes[i].section);
            if (!place(c, host, w, w.host_meshes[i], i)) return false;
        }
    }
    return true;
}
bool move_host(Capture& c, Host& host, const mrpw::World& w, std::vector<Relit>& relit) {
    const size_t first = host.sections.size();
    for (size_t j = 0; j < host.dynamic.size(); ++j) c.classes[host.first_class + first + j].instance_count = 0;
    mrpw::host_meshes_dynamic(host.dynamic);
    if (host.dynamic.size() > kObjects) {
        host.dynamic.clear();
        return false;
    }
    host.mask = mrpw::host_meshes_sections();
    host.moved.clear();
    for (size_t j = 0; j < host.dynamic.size(); ++j) {
        const size_t i = first + j;
        if (!place(c, host, w, host.dynamic[j], i)) return false;
        WorldClass& k = c.classes[host.first_class + i];
        k.instance_count = 1;
        const WorldInstance& in = c.instances[k.first_instance];
        host.moved.push_back({k.first_instance, c.placements[k.first_instance], in.bounds});
        relit.push_back({in.colours, std::span<const uint32_t>(c.colours).subspan(in.colours, 64)});
    }
    return true;
}
void select_host(Capture& c, const Host& host, Vec3 eye) {
    static const float far_cull = [] {
        const char* e = std::getenv("RAC1_HOST_MESH_FAR");
        return e ? static_cast<float>(std::atof(e)) : 1000.0f;
    }();
    for (size_t j = 0; j < host.sections.size() + host.dynamic.size(); ++j) {
        WorldInstance& in = c.instances[host.first + j];
        const Vec3 p = in.bounds.centre;
        const float x = p.x - eye.x, y = p.y - eye.y, z = p.z - eye.z;
        const bool far = far_cull > 0 && std::sqrt(x * x + y * y + z * z) - in.bounds.radius > far_cull;
        in.zone_groups = !far && (j >= host.sections.size() || ((host.mask >> (host.sections[j] & 31)) & 1)) ? 0xff : 0;
    }
}

bool start_gpu() {
    if (g_gpu.device) {
        g_gpu.renderer = std::make_unique<WorldRenderer>(*g_gpu.device, kIds.world, kSlots);
        return true;
    }
    if (g_gpu.failed) return false;
    const std::vector<gpu::ShaderBlob> blobs = scene_shaders(kIds.world);
    gpu::ShaderTable table;
    table.blobs = blobs.data();
    table.count = static_cast<uint32_t>(blobs.size());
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
    return true;
}
gpu::Image* make_array(uint32_t w, uint32_t h, uint32_t layers, uint32_t mips, const std::vector<uint32_t>& px) {
    gpu::Device& d = *g_gpu.device;
    gpu::Image* image = d.make_image(gpu::ImageKind::Texture, w, h, layers, mips);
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

std::vector<Texture> textures_of(const Capture& c) {
    std::vector<Texture> textures;
    for (const auto& [array, clamp] : c.mesh.textures)
        textures.push_back({c.mesh.arrays[static_cast<size_t>(array)].image, {1, 1, static_cast<uint8_t>(clamp & 1), static_cast<uint8_t>(clamp >> 1 & 1)}});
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
    bool good = true;
    uint64_t v = 0xcbf29ce484222325ull;
    void add(uint64_t x) {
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
uint64_t tables_sum() {
    constexpr uint32_t kMost = 1u << 16;  // (instances: far more than a level has)
    uint32_t things = 0;
    Sum s;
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
    const uint32_t chunks = ru(OV(0x00160f4cu)), n = std::min(ru(OV(0x00160f50u)), 8192u);
    s.add(static_cast<uint64_t>(n) << 32 | chunks);
    for (uint32_t at = chunks; at != chunks + 64 * n && s.good; at += 64) {  // (+0x34 .. 0x37 are the frame's: the lights near it)
        s.add(at, 0x30);
        s.add(ru(at + 0x30));
        s.add(at + 0x38, 8);
    }
    return g_outside == 0 && s.good ? s.v : 0;
}


struct Live {
    Capture cap;
    Host host;
    uint64_t sum = 0;
    bool failed = false;
    WorldLevel made;
    DrawList list;
    std::vector<uint32_t> raw;
    std::vector<Relit> relit;
} g_live;
uint64_t g_drawn = ~0ull;

// Preserve all changed colours until the renderer consumes them, including across dropped frames.
void refresh(Live& l) {
    Capture& c = l.cap;
    for (const Capture::Source& s : c.sources) {
        const uint8_t* p = bytes(s.at & ~3u, 4 * s.n);
        if (!p || std::memcmp(p, &l.raw[s.first], 4 * s.n) == 0) continue;
        std::memcpy(&l.raw[s.first], p, 4 * s.n);
        for (uint32_t q = s.first; q < s.first + s.n; ++q)
            c.colours[q] = s.solid ? (l.raw[q] & 0xffffff) | 0x80000000u : l.raw[q];
        l.relit.push_back({s.first, std::span<const uint32_t>(c.colours).subspan(s.first, s.n)});
    }
    g_gpu.renderer->change(l.relit, c.wind, l.host.moved);
}

bool load(Live& l, const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level) {
    Capture& c = l.cap;
    read_pictures(c);
    c.mesh.find_textures(textures, world);
    read_texels(c, textures);
    read_ties(c, world);
    if (g_outside == 0) read_shrubs(c, world);
    if (g_outside == 0) read_terrain(c, world);
    if (g_outside || !read_host(c, l.host, world) || c.instances.empty() || c.mesh.indices.empty()) return false;
    if (!start_gpu() || !upload(c)) return false;
    const auto images = textures_of(c);
    l.made = {c.classes, c.instances, c.placements, c.boxes, ++g_generation};
    std::string error;
    if (!g_gpu.renderer->load(l.made, {c.mesh.vertices, c.mesh.terrain, c.mesh.indices, c.mesh.ranges, c.mesh.meshes, images, c.stand_ins, c.colours}, error)) {
        std::fprintf(stderr, "[native world] level %d: %s\n", level, error.c_str());
        return false;
    }
    l.raw = c.colours;
    c.texels.clear();
    std::printf("[native world] level %d: %zu instances, %zu host meshes\n", level, c.instances.size(), l.host.sections.size());
    return true;
}
}  // namespace

void unload() {
    if (g_gpu.device && g_live.sum) {
        // A pipelined transition can still have this level in the open host command buffer.
        evk::flush_cmd();
        g_gpu.device->wait_idle();
        g_gpu.renderer.reset();
        drop_textures(g_live.cap);
    }
    g_live = Live{};
}

void shutdown() {
    unload();
    g_gpu.device.reset();
}

bool prepare(const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level) {
    static const bool enabled = [] {
        const char* e = std::getenv("RAC1_NATIVE_WORLD");
        return e && std::strcmp(e, "draw") == 0;
    }();
    if (!enabled || !evk::is_active() || evk::backend() != evk::Backend::kVulkan) return false;
    g_outside = 0;
    const uint64_t sum = tables_sum();
    if (!sum) return false;
    Live& l = g_live;
    if (sum != l.sum) {
        unload();
        l.sum = sum;
        l.failed = !load(l, world, textures, level);
    }
    if (l.failed) return false;
    read_frame(l.cap);
    l.relit.clear();
    if (mrpw::host_meshes_bound_any() && !move_host(l.cap, l.host, world, l.relit)) return false;
    refresh(l);
    return true;
}

bool draw(int x, int y, int w, int h, const float view_proj[16], uint32_t fog_colour) {
    Live& l = g_live;
    if (w <= 0 || h <= 0 || g_drawn == evk::frame_number() || !g_gpu.renderer || l.failed) return false;
    const View view = view_for(l.cap, view_proj, fog_colour);
    select_host(l.cap, l.host, view.eye);
    cull_world(l.made, view, l.list);
    if (!l.list.visible) return false;
    const int slot = static_cast<int>(evk::frame_index());
    g_drawn = evk::frame_number();
    g_gpu.renderer->begin_frame(slot, {}, l.cap.wind);
    gpu::Device& d = *g_gpu.device;
    evk::ensure_rendering();
    const evk::RenderTarget& rt = evk::current_target();
    d.begin_external(evk::cmd(), slot, true);
    bool ok = d.join_rendering(static_cast<uint32_t>(rt.color_format), static_cast<uint32_t>(rt.depth_format),
                               static_cast<uint32_t>(rt.stencil_view != VK_NULL_HANDLE ? rt.depth_format : VK_FORMAT_UNDEFINED));
    if (ok) {
        d.set_viewport(static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f);
        const int x0 = std::max(x, 0), y0 = std::max(y, 0);
        d.set_scissor({x0, y0, static_cast<uint32_t>(std::max(x + w - x0, 0)), static_cast<uint32_t>(std::max(y + h - y0, 0))});
        ok = g_gpu.renderer->draw(view, l.list);
        d.leave_rendering();
    }
    d.end_external();
    evk::end_rendering();
    const auto& s = g_gpu.renderer->stats();
    static uint64_t draws = 0;
    if (ok && ++draws % 600 == 0)
        std::printf("[native world] %llu frames, %u draws, %u instances, %llu triangles\n",
                    static_cast<unsigned long long>(draws), s.draws, s.instances, static_cast<unsigned long long>(s.triangles));
    return ok && s.draws;
}
}  // namespace rac1::native_world
