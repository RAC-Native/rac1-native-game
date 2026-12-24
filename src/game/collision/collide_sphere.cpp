#include <game/collision/collision_layout.h>

namespace rac1 {

// orig: 0x001f0d60
int32_t sphere_collide_v(const Vec4& pos, float radius, uint32_t flags, uint32_t ignore) {
    const SprScope spr_scope(SprScopeId::SphereCollide);
    if (__builtin_expect(coll_jointless_on(), false)) coll_jointless_scan_level();
    const float p[] = {pos.x, pos.y, pos.z};
    return Queries::sphere(p, radius, flags, ignore);
}
// orig: 0x001f0d60 (EE-address form)
int32_t sphere_collide(uint32_t pos, float radius, uint32_t flags, uint32_t ignore) { return sphere_collide_v(V(pos), radius, flags, ignore); }

}  // namespace rac1
