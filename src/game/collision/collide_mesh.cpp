// The collision module (moved from ovl_1e_1f.cpp unchanged): the VU0 contact registers every collision routine keeps its
// nearest contact in (and the host's reset / save / restore of them), and sphere_mesh_collide 0x1f3170, a sphere against
// the hero's collision mesh.
#include <game/collision/collision_layout.h>

#include <memory>

namespace rac1 {
using namespace collide_detail;

namespace collide_detail {
VuContact g_vu;
}  // namespace collide_detail

// The VU0 contact registers above zeroed (the oracle starts each original call with clear VU
// registers).
// orig: (host) test support
void collide_vu_reset() { g_vu = VuContact{}; }
// The contact registers above (vf25..vf29: 15 floats) saved and put back whole: a host stretch that runs the game's code on a
// journal of EE memory (mrp_lod.cpp's shadow runs) leaves them as it found them, as it leaves the memory.
// orig: (host)
void collide_vu_save(float out[15]) {
    static_assert(sizeof(VuContact) == 15 * sizeof(float), "the five registers' x / y / z");
    std::memcpy(out, &g_vu, sizeof(VuContact));
}
// orig: (host)
void collide_vu_restore(const float in[15]) { std::memcpy(&g_vu, in, sizeof(VuContact)); }

namespace {
struct MeshFromScene {
    const CollMeshScene& m;
    int32_t count() const { return m.count(); }
    uint32_t centre(uint32_t i, uint32_t axis) const { return m.chunk(i).s[axis]; }
    uint32_t radius(uint32_t i) const { return m.chunk(i).s[3]; }
    uint32_t ntri(uint32_t i) const { return m.chunk(i).ntri; }
    int32_t nv(uint32_t i) const { return m.chunk(i).nv; }
    uint32_t vert(uint32_t i, uint32_t k, uint32_t a) const { return m.vertex(m.chunk(i), k)[a]; }
    uint32_t tri(uint32_t i, uint32_t t, uint32_t b) const { return m.triangle(m.chunk(i), t)[b]; }
};

}  // namespace

// orig: 0x001f3170
int32_t sphere_mesh_collide_v(float x, float y, float z, float radius) {
    const SprScope spr_scope(SprScopeId::SphereMeshCollide);
    const float pos[] = {x, y, z};
    const uint32_t list = lwu(CollisionLayout::at(CollisionLayout::kHeroMeshPtr));
    if (list == 0) return 0;
    std::shared_ptr<const CollMeshScene> m = coll_scene_mesh(list);
    if (m != nullptr && coll_scene_check() && m->hash_ee() != m->source_hash()) {
        m = coll_scene_mesh_stale(list, false);
        if (m != nullptr && m->hash_ee() != m->source_hash()) coll_scene_mesh_stale(list, true);
    }
    if (m) return Queries::sphere_mesh_from(MeshFromScene{*m}, pos, radius);
    return Queries::sphere_mesh(pos, radius);
}
// orig: 0x001f3170 (EE-address form)
int32_t sphere_mesh_collide(uint32_t pos, float radius) {
    return sphere_mesh_collide_v(lwc1(pos), lwc1(pos + 4), lwc1(pos + 8), radius);
}
}  // namespace rac1
