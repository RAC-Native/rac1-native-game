// Walk the draw loop's skinning records, publishing each pose before the optional vertex pass.
#include <game/ovl/moby_skin.h>

#include <game/enhance/advanced.h>
#include <game/math/vecmath.h>
#include <game/ovl/moby_joints.h>
#include <game/ovl/moby_pass.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

#include <chrono>
#include <cstdlib>

namespace rac1 {

// orig: (host) the MRP scene state's observer of the poses (mrp_scene.h); null: nothing
MobyPoseObserver g_moby_pose_observer = nullptr;
// orig: (host) the MRP skip's next-record function (moby_skin.h)
MobySkipNext g_moby_skip_next = nullptr;
#if defined(__WIIU__)
MobyPosesAside g_moby_poses_aside = nullptr;
bool g_moby_poses_awaited = false;
#endif

// orig: 0x002558e0
void moby_skin_all(uint32_t rec, uint32_t work) {
    // (the routine saves the callee-saved registers at 0x19b780 and keeps a0 / a1 in f0 / f1)
    static const bool prof = std::getenv("RAC1_FRAME_PROF") != nullptr;
    const auto t0 = prof ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
#if defined(__WIIU__)
    if (g_moby_poses_awaited && g_moby_poses_aside != nullptr && g_moby_poses_aside(rec, work)) {
        if (prof) g_prof_moby_skin_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return;
    }
#endif
    if (lw(rec) != 0) {
        do {
            moby_joints_pose(rec, work);
            advanced_pose_hook(rec);  // enhancement: the strafe's lower body
            if (g_moby_pose_observer != nullptr) g_moby_pose_observer(rec, work);  // (host)
            // orig: (host) the MRP skip: the VU0 skinning 0x1ee858 only fills the moby's chain with
            // vertices (and lights them) for the VU1 programs; the MRP does both in its shader from the pose.
            // The next record comes from the draw loop's own record size (the MRP scene state); 0: unknown, skin.
            const uint32_t skip_next = g_moby_mrp_skip && (g_moby_mrp_skip_parts & 1) && g_moby_skip_next != nullptr ? g_moby_skip_next(rec) : 0;
            if (skip_next != 0 && !g_moby_mrp_skip_verify) {
                rec = skip_next;
            } else {
                const uint32_t next = moby_skin(rec, work);
                if (skip_next != 0) ++(next == skip_next ? g_moby_mrp_skip_next_ok : g_moby_mrp_skip_next_bad);
                rec = next;
            }
        } while (lw(rec) != 0);
    }
    if (prof) g_prof_moby_skin_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    // (then waits for the fromSPR channel: its transfers are done at their kick here)
}

// orig: 0x0024fd80
void moby_joints() {
    // FlushCache(0) (0x118a80): the data cache written back -- none on the host
    mem_copy128(0x70003800, OV(0x00166080), 0x800);
    moby_skin_all(lwu(OV(0x0015f5f8)), lwu(OV(0x0015f5fc)));
}

}  // namespace rac1
