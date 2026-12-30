#include <game/collision/collision_layout.h>

namespace rac1 {
CollQueryHook g_coll_query_hook = nullptr;

// orig: 0x001f2868
int32_t mobys_in_sphere_v(const Vec4& pos, float radius, uint32_t flags, uint32_t ignore, const uint32_t* rec) {
    const SprScope spr_scope(SprScopeId::MobysInSphere);
    if (__builtin_expect(coll_jointless_on(), false)) coll_jointless_scan_level();
    const float p[] = {pos.x, pos.y, pos.z};
    return Queries::mobys_in_sphere(p, radius, flags, ignore, rec);
}
// orig: 0x001f2868 (EE-address form)
int32_t mobys_in_sphere(uint32_t pos, float radius, uint32_t flags, uint32_t ignore, uint32_t rec) {
    return mobys_in_sphere_v(V(pos), radius, flags, ignore, rec != 0 ? static_cast<const uint32_t*>(ee_ram_ptr(rec)) : nullptr);
}

}  // namespace rac1
