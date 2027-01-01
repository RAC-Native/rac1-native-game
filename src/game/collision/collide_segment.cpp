#include <game/collision/collision_layout.h>

namespace rac1 {
// orig: 0x001efc70
int32_t segment_collide_v(const Vec4& start, const Vec4& end, uint32_t flags, uint32_t ignore, const uint32_t* rec) {
    const SprScope spr_scope(SprScopeId::SegmentCollide);
    if (__builtin_expect(coll_jointless_on(), false)) coll_jointless_scan_level();
    const float a[] = {start.x, start.y, start.z}, b[] = {end.x, end.y, end.z};
    return Queries::segment(a, b, flags, ignore, rec);
}
// orig: 0x001efc70 (EE-address form)
int32_t segment_collide(uint32_t start, uint32_t end, uint32_t flags, uint32_t ignore, uint32_t rec) {
    return segment_collide_v(V(start), V(end), flags, ignore, rec != 0 ? static_cast<const uint32_t*>(ee_ram_ptr(rec)) : nullptr);
}

}  // namespace rac1
