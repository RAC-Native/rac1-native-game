// Ported overlay code: the per-frame moby update pass (0x2648e0 / 0x264848) and the visible
// queue it walks (0x250768).
#include <game/ovl/shared_mobys.h>
#include <rac/moby/update.h>
#include <game/camera/cameras.h>
#include <game/ovl/frame_stages.h>
#include <game/debug_hooks.h>
#include <game/enhance/bug_fixes.h>
#include <game/net/players.h>
#include <game/ovl/ovl_reloc.h>
#include <host/mod_code.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/port_stubs.h>
#include <game/render/mrp_lod.h>

#include <cmath>
#include <cstring>

namespace rac1 {

bool (*g_debug_moby_frozen)(uint32_t moby) = nullptr;

namespace {
struct LoadPass : moby::UpdateList<MobyLayout> {
    static uint32_t next(uint32_t m) { return moby_next(m); }
    static void link(uint32_t m, uint32_t n) { moby_set_next(m, n); }
    static void animate(uint32_t m) { moby_anim_advance(m); }
    static void update(uint32_t fn, uint32_t m) { ovl_call_moby_fn(fn, m); }
    static void place(uint32_t m) { moby_update_transform(m); }
};

struct FramePass : LoadPass {
    static bool skip(uint32_t m) {
        return (g_debug_moby_frozen && g_debug_moby_frozen(m)) || m == g_moby_held;
    }
    static bool replace(uint32_t m) {
        frame_moby_update(m);
        return g_mod_code_objects && mod_code_object_update(m);
    }
};

// (host: testing, docs/multi-hero.md M2) moby `m` within its draw distance `fd` of one of the extra view centres
// (frame_stages.h); false with none, the original's test alone
bool extra_view_near(uint32_t m, float fd) {
    for (int i = 0; i < g_extra_view_centres; ++i) {
        const float dx = lwc1(m + 0x10) - g_extra_view_centre[i][0], dy = lwc1(m + 0x14) - g_extra_view_centre[i][1],
                    dz = lwc1(m + 0x18) - g_extra_view_centre[i][2];
        float acc = fd * fd;
        acc = acc - dx * dx;
        acc = acc - dy * dy;
        acc = acc - dz * dz;
        if (!std::signbit(acc)) return true;
    }
    return false;
}

struct View {
    float x = camera_view().position.x, y = camera_view().position.y, z = camera_view().position.z;
    bool far = bug_fix_on(BUG_FIX_FAR_MOBYS) && !mp::players_on();

    bool visible(uint32_t m, unsigned distance, unsigned draw) const {
        if (draw || distance == 0xff || g_mod_update_all) return true;
        const float dx = lwc1(m + 0x10) - x, dy = lwc1(m + 0x14) - y, dz = lwc1(m + 0x18) - z;
        const float d = static_cast<float>(distance);
        return !std::signbit(d * d - dx * dx - dy * dy - dz * dz) ||
               extra_view_near(m, d) || (far && mrp_lod_moby_seen(m));
    }
};
}  // namespace

// orig: 0x00264740
void moby_update_pass() {
    LoadPass calls;
    moby::moby_update_pass(lwu(OV(0x0015ffd8)), OV(0x001aba00), OV(0x0015ffe4), calls);
}

// orig: 0x00250768
uint32_t moby_visible_queue() {
    View view;
    return moby::moby_visible_queue<LoadPass>({lwu(OV(0x0015ffd8)), OV(0x001ab840), 0x70, OV(0x001aba00)}, view).first;
}

// orig: 0x00264848
void moby_update_visible() {
    FramePass calls;
    moby::moby_update_visible(OV(0x0015ffe4), moby_visible_queue(), calls);
    frame_moby_update(0);
}

// The moby updates of the frame; with L1 + L2 + R2 and R1 held (0x13cae0) the same pass is
// timed per class into VU0 memory and printed (a developer profile; the timing is the host's
// to skip).
// orig: 0x002648e0
void moby_updates() {
    const FrameStageScope stage_scope(FrameStage::Mobys);  // (host: the testing hook, frame_stages.h; nothing unless set)
    if ((ld(0x0013cae0) & 0x800000007ull) == 0x800000007ull) TODO_PORT(0x002648e0, "moby update profile (VU0 memory, RCNT0)")();
    moby_update_visible();
}

}  // namespace rac1
