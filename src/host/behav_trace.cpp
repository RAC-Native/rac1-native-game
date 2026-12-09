// See behav_trace.h.
#include <game/hero/inventory.h>
#include <host/behav_trace.h>

#include <game/hero/hero.h>
#include <game/lib/snd989.h>
#include <game/ovl/globals.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <runtime/kernel/ee_memory.h>

#include <rac/verify/trace.h>

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <game/camera/cameras.h>

namespace rac1 {

namespace {

namespace verify = ::rac::verify;

std::vector<verify::TraceMoby> g_mobys;

inline int16_t clamp_i16(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return static_cast<int16_t>(v);
}

inline bool valid_ram_range(uint32_t addr, uint32_t bytes) {
    const uint32_t end = ee_game_ram_end();
    return addr >= 0x00100000u && addr < end && bytes <= end - addr;
}

}  // namespace

void behav_trace_init() {
    if (verify::trace_active()) return;
    if (!verify::trace_open()) return;  // (RAC1_BEHAV_TRACE: the file, its header and the log line are the engine's)
    g_mobys.reserve(512);
    SndTraceHooks hooks{};
    hooks.sfx = &behav_trace_audio_sfx;
    hooks.stream = &behav_trace_audio_stream;
    hooks.stop_streams = &behav_trace_audio_stop_streams;
    snd_set_trace_hooks(hooks);
}

void behav_trace_shutdown() {
    snd_set_trace_hooks(SndTraceHooks{});
    verify::trace_close();
}

bool behav_trace_active() { return verify::trace_active(); }

void behav_trace_audio_sfx(uint32_t snd_index, int32_t vol, int32_t pan, int32_t pm, int32_t pb) {
    if (!verify::trace_active() || ee_journal_active()) return;
    verify::TraceAudio ev{};
    ev.kind = 1;
    ev.flags = 0;
    ev.id = snd_index;
    ev.vol = clamp_i16(vol);
    ev.pan = clamp_i16(pan);
    ev.pm = clamp_i16(pm);
    ev.pb = clamp_i16(pb);
    verify::trace_audio(ev);
}

void behav_trace_audio_stream(uint32_t group, int32_t vol, int32_t pan, uint32_t queue, uint32_t flags) {
    if (!verify::trace_active() || ee_journal_active()) return;
    verify::TraceAudio ev{};
    ev.kind = 2;
    ev.flags = static_cast<uint16_t>(flags & 0xffffu);
    ev.id = group;
    ev.vol = clamp_i16(vol);
    ev.pan = clamp_i16(pan);
    ev.pm = queue != 0 ? 1 : 0;
    ev.pb = 0;
    verify::trace_audio(ev);
}

void behav_trace_audio_stop_streams() {
    if (!verify::trace_active() || ee_journal_active()) return;
    verify::TraceAudio ev{};
    ev.kind = 3;
    verify::trace_audio(ev);
}

void behav_trace_frame(uint64_t game_frame) {
    if (!verify::trace_active()) return;

    const int32_t level_id = lw(0x0015ed84u);
    const int32_t ovl_unit = ovl_reloc_level();
    const int32_t game_mode = lw(OV(0x0015f5c4u));

    const uint32_t reent = lwu(0x0012f76cu);
    const uint32_t rng_seed = valid_ram_range(reent, 0x60u) ? lwu(reent + 0x58u) : 0u;
    const int32_t bolts = lw(0x0015ed98u);

    const uint32_t hero_moby = hero_view().moby;
    const bool has_hero_moby = valid_ram_range(hero_moby, 0x100u);
    const int32_t hero_state = hero_view().state;
    const int32_t hero_substate = hero_view().substate;
    const int32_t hero_health = hero_view().health;
    const int32_t hero_item = hero_view().slots[0].item;
    const int32_t hero_ammo = (hero_item >= 0 && hero_item < 0x25) ? inventory_view().ammo[static_cast<uint32_t>(hero_item)] : 0;

    float hero_pos[3] = {hero_view().pos.x, hero_view().pos.y, hero_view().pos.z};
    float hero_rot[3] = {hero_view().rot.x, hero_view().rot.y, hero_view().rot.z};
    float hero_vel[3] = {hero_view().move_vel.x, hero_view().move_vel.y, hero_view().move_vel.z};
    const float hero_anim_pos = has_hero_moby ? lwc1(hero_moby + 0x54u) : 0.0f;
    const uint8_t hero_mode = hero_view().form;
    const uint8_t hero_anim_cur = has_hero_moby ? lbu(hero_moby + 0x52u) : 0u;
    const uint8_t hero_anim_next = has_hero_moby ? lbu(hero_moby + 0x53u) : 0u;
    const uint8_t hero_anim_frame = has_hero_moby ? lbu(hero_moby + 0x50u) : 0u;

    const uint32_t active_cam = camera_view().active;
    const int32_t cam_type = valid_ram_range(active_cam, 0x90u) ? static_cast<int32_t>(camera_at(active_cam).type) : -1;
    const uint32_t cam_pos_addr = OV(0x00166dc0u);
    const uint32_t cam_rot_addr = OV(0x00166dd0u);
    float cam_pos[3] = {camera_view().position.x, camera_view().position.y, camera_view().position.z};
    float cam_rot[3] = {camera_view().angles.x, camera_view().angles.y, camera_view().angles.z};
    const float cam_fov = lwc1(OV(0x0016caf0u));

    const uint32_t ms_addr = OV(0x001b9cf0u);
    const int32_t ui_menu_state = (game_mode == 3) ? lw(ms_addr) : -1;
    const int32_t ui_menu_page = (game_mode == 3) ? lw(ms_addr + 4u) : -1;

    // Collect live mobys in canonical layout-independent order.
    g_mobys.clear();
    const uint32_t moby_base = lwu(OV(0x0015ffd8u));
    const uint32_t moby_end = lwu(OV(0x0015ffe0u));
    if (valid_ram_range(moby_base, 0x100u) && moby_end >= moby_base && valid_ram_range(moby_end, 0x100u)) {
        uint32_t slot = 0;
        for (uint32_t m = moby_base; m <= moby_end && slot < 4096u; m += 0x100u, ++slot) {
            const int8_t st = static_cast<int8_t>(lbu(m + 0x20u));
            if (st == -1) break;
            if (st < 0) continue;
            verify::TraceMoby s{};
            s.class_id = lh(m + 0xa6u);
            s.uid = lh(m + 0xb2u);
            s.slot_idx = static_cast<uint16_t>(slot);
            s.mode_bits = lhu(m + 0x34u);
            s.state = st;
            s.group_id = static_cast<int8_t>(lbu(m + 0x21u));
            s.anim_cur = lbu(m + 0x52u);
            s.anim_next = lbu(m + 0x53u);
            s.anim_frame = lbu(m + 0x50u);
            s.drawn = lbu(m + 0x31u);
            s.pos[0] = lwc1(m + 0x10u);
            s.pos[1] = lwc1(m + 0x14u);
            s.pos[2] = lwc1(m + 0x18u);
            s.rot[0] = lwc1(m + 0x40u);
            s.rot[1] = lwc1(m + 0x44u);
            s.rot[2] = lwc1(m + 0x48u);
            s.scale = lwc1(m + 0x2cu);
            s.anim_pos = lwc1(m + 0x54u);
            g_mobys.push_back(s);
        }
    }

    // the frame's record (the mobys put in the file's order, the sound events since the last frame: the engine's writer)
    verify::TraceFrame f{};
    f.frame = game_frame;
    f.level_id = level_id;
    f.ovl_unit = ovl_unit;
    f.game_mode = game_mode;
    f.rng_seed = rng_seed;
    f.bolts = bolts;
    f.hero_state = hero_state;
    f.hero_substate = hero_substate;
    f.hero_health = hero_health;
    f.hero_item = hero_item;
    f.hero_ammo = hero_ammo;
    for (int k = 0; k < 3; ++k) {
        f.hero_pos[k] = hero_pos[k];
        f.hero_rot[k] = hero_rot[k];
        f.hero_vel[k] = hero_vel[k];
        f.cam_pos[k] = cam_pos[k];
        f.cam_rot[k] = cam_rot[k];
    }
    f.hero_anim_pos = hero_anim_pos;
    f.hero_mode = hero_mode;
    f.hero_anim_cur = hero_anim_cur;
    f.hero_anim_next = hero_anim_next;
    f.hero_anim_frame = hero_anim_frame;
    f.cam_type = cam_type;
    f.cam_fov = cam_fov;
    f.ui_menu_state = ui_menu_state;
    f.ui_menu_page = ui_menu_page;
    verify::trace_frame(f, g_mobys);
}

}  // namespace rac1
