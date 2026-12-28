#pragma once
#include <game/ovl/moby_fields.h>
#include <game/ovl/ovl_reloc.h>
#include <rac/moby/mobys.h>
#include <rac/moby/spawn.h>

namespace rac1 {

// Level 0 data of the grid (250b20), the group walk (2591d0 / 2592b8)
// and the two transforms (250df8 / 250f98). Each OV site caches its own
// translation until the next overlay or region change.
struct MobyLayout : moby::Rac1 {
    // The existing chain routines use host multiplication, even for
    // exponent 255. The joint position list uses the EE multiplier.
    static float chain_scale(float scale, float units) { return scale * units; }

    static constexpr uint32_t kIndices = 0x00197bc0, kClasses = 0x00197300, kUpdates = 0x00197680;  // 24e930
    static constexpr uint32_t kEnd = 0x0015ffe0, kAvailable = 0x0015ffbc, kVariablesPtr = 0x0015ffe8;  // 24e838
    static constexpr uint32_t kFirstDynamic = 0x0015ffdc, kFrame = 0x0015f5cc;  // 24eb68
    static constexpr uint32_t kLightPalette = 0x0017fec0;  // 250350, 2503c0
    static constexpr uint32_t kJointTags = 0x00196f00;  // 254108
    static constexpr uint32_t kJointMask = 0x00196e00;  // 253fa0, 253e48
    static constexpr uint32_t kCaptures = 0x0018ecc0;  // 24ebc0
    static uint32_t at(uint32_t address) {
        switch (address) {
        case kIndices: return OV(kIndices);
        case kClasses: return OV(kClasses);
        case kUpdates: return OV(kUpdates);
        case kEnd: return OV(kEnd);
        case kAvailable: return OV(kAvailable);
        case kVariablesPtr: return OV(kVariablesPtr);
        case kFirstDynamic: return OV(kFirstDynamic);
        case kFrame: return OV(kFrame);
        case kLightPalette: return OV(kLightPalette);
        case kJointTags: return OV(kJointTags);
        case kJointMask: return OV(kJointMask);
        case kCaptures: return OV(kCaptures);
        case kMobysPtr: return OV(kMobysPtr);
        case kGrid: return OV(kGrid);
        case kBlocksUsed: return OV(kBlocksUsed);
        case kGroups: return OV(kGroups);
        case kLastGroup: return OV(kLastGroup);
        case kWalk: return OV(kWalk);
        case kRootTable: return OV(kRootTable);
        default: return ovl_xlate_data(address);
        }
    }

    static moby::SpawnPool pool() {
        return {{at(kFirstDynamic), at(kFrame)}, at(kEnd), at(kAvailable), at(kVariablesPtr)};
    }
    static void set_pose_key(uint32_t m, uint32_t value) { moby_set_pose_key(m, value); }
    static uint32_t pose_count(uint32_t m) { return moby_pose_count(m); }
    static void set_pose_count(uint32_t m, uint16_t value) { moby_set_pose_count(m, value); }
};
static_assert(MobyLayout::kMoves == 0xa8 && MobyLayout::kCells == 0xa0 && MobyLayout::kId == 0xac);
using SharedMobys = moby::Mobys<MobyLayout>;

}  // namespace rac1
