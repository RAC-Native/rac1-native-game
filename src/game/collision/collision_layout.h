#pragma once
#include <game/collision/collide_hit.h>
#include <game/ovl/moby_fields.h>
#include <game/ovl/hit_hook.h>
#include <game/ovl/player_parts.h>
#include <bit>
#include <span>
#include <game/bridge/guard.h>

namespace rac1 {
struct CollisionLayout : collision::Rac1 {
    static constexpr bool kPoseSavesCursor = true;  // moby_pose_matrices saves $t9 at SPR + 0x3710
    static uint32_t at(uint32_t address) {
        switch (address) {
        case kHit: return OV(kHit);
        case kGrid: return OV(kGrid);
        case kContacts: return OV(kContacts);
        case kMobyList: return OV(kMobyList);
        case kHeroMeshPtr: return OV(kHeroMeshPtr);
        case kMobysPtr: return OV(kMobysPtr);
        default: return ovl_xlate_data(address);
        }
    }

    static std::span<const uint32_t> extra_targets(collision::Query query, uint32_t flags, bool has_record) {
        if (query == collision::Query::Segment && !has_record && (flags & ~0x10u) != 0) return {};
        return {g_hit_heroes.moby, g_hit_heroes.count};
    }
    static bool consume_contact(uint32_t m, const uint32_t* rec) {
        return g_hit_hook && g_hit_hook(m, rec[5], std::bit_cast<float>(rec[7]));
    }

    static uint32_t query_stamp(uint32_t m) { return moby_query_stamp(m); }
    static void set_query_stamp(uint32_t m, uint32_t value) { moby_set_query_stamp(m, value); }
    // Asked for right before the ring of posed joints is searched: the ring is a part of the player's context.
    static uint32_t pose_key(uint32_t m) {
        player_parts_need(kPartJoints);
        return moby_pose_key(m);
    }
    static uint32_t pose(uint32_t m, int32_t count, uint32_t out, uint32_t cursor) {
        return moby_pose_matrices(m, count, static_cast<int32_t>(out), m, cursor);
    }

    static collide_detail::VuContact& contact_registers() { return collide_detail::g_vu; }
    static void list_put(uint32_t, uint32_t i, uint32_t m) { coll_state_list_put(i, m); }
    static uint32_t list_get(uint32_t, uint32_t i) { return coll_state_list_entry(i); }
    static void store_hit(uint32_t, const collision::Hit& hit, uint32_t parts) {
        // Vec4 is aligned to 16 bytes. The EE fields have no such padding.
        const auto vec = [](const float (&v)[4]) { return std::bit_cast<Vec4>(v); };
        coll_hit_mirror({hit.moby, hit.flags, vec(hit.point), vec(hit.pushed), vec(hit.normal),
                         {vec(hit.tri[0]), vec(hit.tri[1]), vec(hit.tri[2])}}, parts);
    }
    static collide_detail::CollTreeSrc tree(uint32_t address, bool used) {
        return collide_detail::CollTreeSrc(address, used);
    }
    static void on_query(collision::Query kind) {
        if (__builtin_expect(g_coll_query_hook != nullptr, false)) g_coll_query_hook(static_cast<int>(kind));
    }
    static void jointless(collision::Query kind, uint32_t m, uint32_t col, int32_t type, int32_t more, uint32_t flags) {
        constexpr const char* names[] = {"mobys_in_sphere", "sphere_collide", "capsule_collide", "segment_collide"};
        if (__builtin_expect(coll_jointless_on(), false))
            coll_jointless_read(names[static_cast<unsigned>(kind)], m, col, type, more, flags);
    }

    template <class Place, class Transform>
    static const math::vu::L3* segment_vertices(uint32_t m, uint32_t base, uint32_t bytes, const Place& pl, Transform transform);
};
static_assert(CollisionLayout::kStamp == 0x9c && CollisionLayout::kPoseKey == 0xa8);
static_assert(kHitMoby == uint32_t(collision::kHitMoby) && kHitFlags == uint32_t(collision::kHitFlags) &&
              kHitPoint == uint32_t(collision::kHitPoint) && kHitPushed == uint32_t(collision::kHitPushed) &&
              kHitNormal == uint32_t(collision::kHitNormal) && kHitTri == uint32_t(collision::kHitTri));
using Queries = collision::Collide<CollisionLayout>;
}  // namespace rac1
