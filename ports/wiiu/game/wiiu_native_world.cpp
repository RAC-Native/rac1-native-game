// see wiiu_native_world.h
#include "wiiu_native_world.h"

#include "mrp_world_gx2.h"
#include <game/render/mrp_world_renderer.h>
#include <native/world_adapter.h>

#include <gx2/clear.h>
#include <gx2/context.h>
#include <gx2/registers.h>
#include <gx2/shaders.h>
#include <gx2/surface.h>
#include <whb/gfx.h>

namespace rac1 {

namespace {
// (the call's: its context state, set again after the engine's uploads, and its colour buffer)
GX2ContextState* g_ctx = nullptr;
const GX2ColorBuffer* g_cb = nullptr;

// what the backends' draws are left with (as at the end of sky_draw_impl and mrp_world_gx2_draw: each sets the rest of its own)
void leave_states(void*) {
    constexpr auto kNone = static_cast<GX2ChannelMask>(0);
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA, kNone, kNone, kNone, kNone, kNone, kNone, kNone);
    GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
    GX2SetRasterizerClipControlEx(TRUE, TRUE, FALSE);
    if (g_cb != nullptr) {
        GX2SetViewport(0.0f, 0.0f, static_cast<float>(g_cb->surface.width), static_cast<float>(g_cb->surface.height), 0.0f, 1.0f);
        GX2SetScissor(0, 0, g_cb->surface.width, g_cb->surface.height);
    }
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);  // (each sets its own: gx2_shader_mode)
}
}  // namespace

// orig: (host) see wiiu_native_world.h
bool wiiu_native_world_draw(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp, bool tv) {
    if (cb == nullptr || db == nullptr || !native_world::drawing() || !mrp_world_active()) return false;
    g_ctx = tv ? WHBGfxGetTVContextState() : WHBGfxGetDRCContextState();
    g_cb = cb;
    native_world::GameTarget t;
    t.colour = cb;
    t.depth = db;
    t.after = leave_states;
    t.restore = [] {
        if (g_ctx != nullptr) GX2SetContextState(g_ctx);
    };
    t.sky = mrp_world_gx2_sky_flush;  // (the one mrp_world_gx2_draw_sky kept: nothing, when it drew it itself)
    t.mark = [](int part) { wiiu_gpu_submark(part == 0 ? kSmTies1 : kSmTies2); };  // (RAC1_WIIU_GPU_TIME=2: "ties/shrubs pass 1" what covers, "2" the rest)
    t.room = mrp_world_gx2_drop_level;
    if (native_world::draw_gx2(t, vp.x, vp.y, vp.w, vp.h, g_gx2_view.vp, mrp_world_native_fog())) return true;
    if (mrp_world_lean()) {  // (the game's scene of this frame is its sky alone: the next ones' whole again)
        mrp_world_lean_missed("the world");
        native_world::give_up_gx2();
    }
    return false;
}

}  // namespace rac1
