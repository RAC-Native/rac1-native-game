#include <game/collision/collision_layout.h>

namespace rac1 {

// orig: 0x001f19a0
int32_t capsule_collide_v(const Vec4& pos, float radius, float height, uint32_t flags, uint32_t ignore) {
    const SprScope spr_scope(SprScopeId::CapsuleCollide);
    if (__builtin_expect(coll_jointless_on(), false)) coll_jointless_scan_level();
    const float p[] = {pos.x, pos.y, pos.z};
    return Queries::capsule(p, radius, height, flags, ignore);
}
// orig: 0x001f19a0 (EE-address form)
int32_t capsule_collide(uint32_t pos, float radius, float height, uint32_t flags, uint32_t ignore) {
    return capsule_collide_v(V(pos), radius, height, flags, ignore);
}

}  // namespace rac1
