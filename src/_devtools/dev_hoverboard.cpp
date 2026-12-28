// _devtools/dev_hoverboard.cpp -- the debug menu's free hoverboard (openly invented, ADR 0003; not a port).
//
// Hoverboard anywhere on the levels without the board (all but Rilgar, 5, and Kalebo III, 16, where the game's own board is
// mounted: dev_menu.cpp). What the board needs, and where it lives:
// - the riding code: the board state 0x6b (sub-state 0x16), the wipe-out 0x6d and the fall 0x6e are level-own code of 5 and 16
//   (their own hero controllers' ports read their jump tables and globals
//   at level 5's / 16's own data addresses: they cannot run on another level's memory). On every other level the hero
//   controllers send 0x6b to the same place as state 5: nothing per frame, no transitions, the set_state's common tail only.
//   So 0x6b is a state the host can own there: the game leaves the hero where he is (his animation, moby, camera, hits,
//   water and the kill height still run as for any state), and the riding below moves him between the game's frames,
//   with the game's own collision query (segment_collide 0x1efc70).
// - the hero's board animations: level data. The hero's sequences come from the level's core (its 256-entry hero sequence
//   table); Kalebo III's has the board's (82 ridden, 85 jumping, 58 falling), most levels do not (Kerwan: their class
//   slots are null). They
//   are read from Kalebo III's core on the disc, put at host_layout::DEV_BOARD_SEQS (above the game's 32 MB) with their
//   frame pointers relocated as the game's load does (checked byte for byte against Kalebo III's own copy), and hooked into
//   the hero class's null slots while riding (put back after).
// - the board's model: Kalebo III's class 439, drawn by the MRP on the hero as the frame drew him (mrp_moby_renderer.cpp,
//   append_guest: its asset and textures from assets/generated/mrp/moby/level16/). Host draw only: no moby in the game.
// - no sound.
#include <game/hero/hero.h>
#include "dev_hoverboard.h"

#include <formats/level_core.h>
#include <formats/scene_wad.h>
#include <game/collision/collision.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/variants_l14.h>
#include <game/ovl/variants_l16.h>
#include <game/ovl/variants_l2.h>
#include <game/ovl/variants_l5.h>
#include <game/ovl/variants_l6.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/vu0.h>
#include <runtime/level/host_layout.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <game/camera/cameras.h>

namespace rac1 {
// (mrp_moby_renderer.cpp: the guest class the MRP draws on the hero; declared here, not in a header: see there)
extern std::atomic<int> g_mrp_guest_class;
extern std::atomic<bool> g_mrp_guest_on;
extern std::atomic<float> g_mrp_guest_lift;
// (ovl_1e_1f.cpp: the collision's contact registers kept aside and put back, as mrp_lod.cpp's shadow runs do)
void collide_vu_save(float out[15]);
void collide_vu_restore(const float in[15]);
}  // namespace rac1

namespace rac1::devtools {

namespace {

constexpr uint32_t PAD = 0x0013c940;        // pad 1: +0x1a0 the buttons held
constexpr uint32_t LEVEL = 0x0015ed84;
constexpr OvConst<0x0015f5c4u> GAME_MODE{};  // 0 playing, 3 the pause menu, 2 / 6 a dialog, a cutscene, the level's exit
constexpr OvConst<0x0015f638u> KILL_Z{};    // the level's kill height (the input transition's fall, state 0x77)
constexpr uint32_t CROSS = 0x40;

constexpr uint32_t RIDE_STATE = 0x6b;       // the board state: nothing per frame on the levels without the board
constexpr uint32_t FALL_STATE = 0x77;       // the fall to death (below the kill height, or a level's pit)
constexpr int SOURCE_LEVEL = 16;            // Kalebo III: the board's class and the hero's board sequences
constexpr int BOARD_CLASS = 439;
// Kalebo III's own, as its race board plays them (measured there): 82 the board ridden (standing too), 85 the jump (frames
// 0..4 a crouch the race skips, 5..13 in the air, 14..22 the landing; driving off an edge starts it at 11), 58 a long fall
constexpr int SEQ_RIDE = 82, SEQ_JUMP = 85, SEQ_FALL = 58;
constexpr int SEQS[] = {SEQ_RIDE, SEQ_JUMP, SEQ_FALL};
constexpr float JUMP_TAKEOFF = 5.0f, JUMP_DROP = 11.0f, JUMP_LAND = 14.0f, JUMP_END = 22.0f;  // (85's frames)
constexpr float BOARD_LIFT = 0.215f;        // the board's origin above the hero's (Kalebo III's board, measured)

// the riding (per game frame; units the game's, metres)
constexpr uint32_t FRAME_SCALE = 0x0015ed68;  // the game's frame scale (1, or 50 / 60 on the PAL disc's 50 Hz)
constexpr float MAX_SPEED = 20.0f, ACCEL = 18.0f, BRAKE = 30.0f, DRAG = 4.0f;
constexpr float TURN_SLOW = 4.5f, TURN_FAST = 2.2f;  // rad / s at rest and at full speed
// the jump as the race board's on Kalebo III (measured: 0.93 up, 0.6 s in the air): the same impulse at every press, the
// arc integrated exactly (the height does not depend on the frame's length)
constexpr float GRAVITY = 21.0f, JUMP_SPEED = 6.25f;
constexpr float LONG_FALL = 0.75f;          // seconds in the air (falling) after which the falling animation (58) plays
constexpr float STEP_UP = 0.7f;             // a step or a ramp the board climbs in one frame
constexpr float SNAP_DOWN = 0.9f;           // the ground followed down a slope (more: a fall)
constexpr float WALL_LOW = 0.35f, WALL_HIGH = 1.1f;  // the wall checks' heights (a railing, a wall)
constexpr int COYOTE = 6;                   // frames after leaving the ground a jump still works
constexpr int LOST_FRAMES = 4 * 60;         // airborne this long: off the board, back on the last ground

float rf(uint32_t a) { return ee_read<float>(a); }
void wf(uint32_t a, float v) { ee_write<float>(a, v); }
uint32_t ru(uint32_t a) { return ee_read<uint32_t>(a); }
int32_t r32(uint32_t a) { return ee_read<int32_t>(a); }

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 rv(const Vec4& s) { return {s.x, s.y, s.z}; }  // (a host reference's first three lanes)
void wv(Vec4& d, const V3& v) {  // (the same, written)
    d.x = v.x;
    d.y = v.y;
    d.z = v.z;
}
void wv(uint32_t a, const V3& v) {
    wf(a, v.x);
    wf(a + 4, v.y);
    wf(a + 8, v.z);
}
float wrap(float a) {
    while (a > 3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}

// orig: (host) the level-own collision flags of the hero's floor queries (hero_fall_time's)
uint32_t floor_flags() { return on_aridia() ? 0x324u : (on_blarg() || on_oltanis()) ? 0xd24u : 0x24u; }

// orig: (host) the game's segment query from a to b (the hero moby ignored): the hit point and normal. Asked between the
// game's frames on a journal of EE memory, its contact registers kept: the game's memory (the scratchpad, the contact block
// 0x173e40, the moby pose ring) and the collision's state are left as the game left them
bool segment(const V3& a, const V3& b, V3& hit, V3& n) {
    Vec4 s{}, e{};
    s.x = a.x, s.y = a.y, s.z = a.z;
    e.x = b.x, e.y = b.y, e.z = b.z;
    float regs[15];
    collide_vu_save(regs);
    const CollState results = g_coll_state;  // (the game's last hit and hit list: the journal puts back only their EE words)
    ee_journal_begin();
#if defined(__WIIU__)
    // (what the query writes, told to the journal: its block, the posed mobys' ring and joints, its stamp on the mobys it looked at,
    // the scratchpad)
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
    ee_journal_note(OV(0x00173e40), 0x80);
    ee_journal_note(lwu(OV(0x00173e40) + 8), 8 * 8);
    ee_journal_note(lwu(OV(0x00173e40) + 4), 8 * 0x800);
    for (uint32_t m = lwu(OV(0x0015ffd8)); lbu(m + 0x20) != 0xff; m += 0x100) ee_journal_note(m + 0x9c, 4);
    ee_journal_note(SPR_BASE, SPR_SIZE);
#endif
#endif
    const bool got = segment_collide_v(s, e, floor_flags(), hero_view().moby.as<uint32_t>(), nullptr) != 0;
    if (got) {
        const Vec4 p = coll_hit_point();
        hit = {p.x, p.y, p.z};
        // the normal as the query leaves it is not of unit length (a triangle's edges crossed in the query's x 1024 units: a floor's
        // z in the millions; a sphere's, its hit minus its centre): the ride's tests (a floor above 0.5, a wall within 0.6) took
        // almost no face for a wall, and a ground hit that failed the floor's test let the board fall through the ground (#120)
        const Vec4 q = coll_hit_normal();
        n = {q.x, q.y, q.z};
        const float l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        if (l > 0.0f) n = {n.x / l, n.y / l, n.z / l};
    }
    ee_journal_restore();
    g_coll_state = results;
    collide_vu_restore(regs);
    return got;
}

// --- the board sequences ---
struct Seqs {
    bool tried = false;
    std::vector<std::vector<uint8_t>> bytes;  // per SEQS entry, as stored in the source level's core (empty: none)
} g_seqs;

// orig: (host) the hero's sequence `id` of a level's core, as stored (empty if none)
std::vector<uint8_t> core_hero_sequence(const DecodedLevelCoreIndex& ix, const std::vector<uint8_t>& data, int id) {
    for (const LevelCoreSubAsset& a : ix.sub_assets) {
        if (a.kind != "sequence" || a.id != id || a.size == 0 || a.offset + a.size > data.size()) continue;
        std::vector<uint8_t> out;
        if (a.packed) {
            if (!decompress_wad(std::span<const std::byte>(reinterpret_cast<const std::byte*>(data.data() + a.offset), a.size), out)) out.clear();
        } else {
            out.assign(data.begin() + a.offset, data.begin() + a.offset + a.size);
        }
        return out;
    }
    return {};
}

// orig: (host) the source level's board sequences read from the disc (once)
void seqs_read() {
    if (g_seqs.tried) return;
    g_seqs.tried = true;
    g_seqs.bytes.assign(std::size(SEQS), {});
    std::vector<std::byte> wad;
    std::vector<uint8_t> index, data;
    if (!disc_read_level_wad(SOURCE_LEVEL, wad) || !extract_core_from_level_wad(wad, index, data)) {
        std::printf("[hoverboard] level %d's core not read: no board animations\n", SOURCE_LEVEL);
        return;
    }
    try {
        const DecodedLevelCoreIndex ix = decode_level_core_index(std::as_bytes(std::span(index)), std::as_bytes(std::span(data)));
        for (size_t i = 0; i < std::size(SEQS); ++i) g_seqs.bytes[i] = core_hero_sequence(ix, data, SEQS[i]);
    } catch (const std::exception& e) {  // (a damaged core: the board without its animations, not the game stopped)
        std::printf("[hoverboard] level %d's core not decoded (%s): no board animations\n", SOURCE_LEVEL, e.what());
    }
}

// --- the ride ---
struct Ride {
    bool on = false;
    int32_t level = -1;
    V3 pos;
    float yaw = 0.0f, speed = 0.0f, vz = 0.0f;
    bool ground = true;
    int air = 0;          // frames off the ground
    int grounded = 0;     // frames on the ground in a row
    V3 safe;              // the last solid ground (a little behind)
    float safe_yaw = 0.0f;
    V3 trail[16];         // the ground positions of the last frames (safe: the oldest)
    int trail_n = 0;
    int anim = -1;
    enum class Air { None, Jump, Drop, Fall, Land } phase = Air::None;  // the animation's part (Land: 85's landing frames)
    float air_t = 0.0f;   // seconds since the take-off / leaving the ground
    bool cross_was = false;
    bool jump_asked = false;  // cross pressed (its edge, seen at any call) and not yet used by a step
    uint32_t tick = 0;    // the hero's state timer at the last step (+0x198: runs with his update; the pause stops it)
    std::vector<uint32_t> slots;  // the class slots hooked
    bool restore_pending = false;
} g_ride;

// orig: (host) the board sequences hooked into the hero class's null slots; false when the class has none of them (Clank's).
// A sequence not read (no disc) stays out: Ratchet keeps the animation he had (a ride without the board's poses)
bool seqs_hook() {
    seqs_read();
    const uint32_t hm = hero_view().moby.as<uint32_t>();
    const uint32_t cls = hm != 0 ? ru(hm + 0x24) : 0;
    if (cls == 0) return false;
    const uint32_t count = ee_read<uint8_t>(cls + 0xc);
    uint32_t at = host_layout::DEV_BOARD_SEQS;
    g_ride.slots.clear();
    for (size_t i = 0; i < std::size(SEQS); ++i) {
        const uint32_t id = static_cast<uint32_t>(SEQS[i]);
        if (id >= count) return false;
        const uint32_t slot = cls + 0x48 + 4 * id;
        if (ru(slot) != 0) continue;  // (the level has it: Veldin has every sequence)
        const std::vector<uint8_t>& b = g_seqs.bytes[i];
        if (b.size() < 0x20 || at + b.size() > host_layout::DEV_BOARD_SEQS + 0x40000) continue;
        std::memcpy(ee_ram_ptr(at), b.data(), b.size());
        // the frame table after the 0x1c-byte head (one pointer a frame, +0x10 the count; top bits: packed) and the trigger
        // block (+0x14): offsets in the sequence, made addresses as the game's load does
        const uint32_t frames = b[0x10];
        for (uint32_t k = 0; k < frames && 0x1c + 4 * k + 4 <= b.size(); ++k) ee_write<uint32_t>(at + 0x1c + 4 * k, ru(at + 0x1c + 4 * k) + at);
        if (ru(at + 0x14) != 0) ee_write<uint32_t>(at + 0x14, ru(at + 0x14) + at);
        ee_write<uint32_t>(slot, at);
        g_ride.slots.push_back(slot);
        at = (at + static_cast<uint32_t>(b.size()) + 0xf) & ~0xfu;
    }
    return true;
}

// orig: (host) the slots put back (null) once the hero plays none of the board's sequences
void seqs_unhook() {
    const uint32_t hm = hero_view().moby.as<uint32_t>();
    if (hm != 0) {
        const uint32_t a = ee_read<uint8_t>(hm + 0x53);
        for (int s : SEQS)
            if (a == static_cast<uint32_t>(s)) {
                g_ride.restore_pending = true;
                return;
            }
        const uint32_t cls = ru(hm + 0x24);
        for (uint32_t slot : g_ride.slots)
            if (cls != 0 && slot >= cls && slot < cls + 0x48 + 4 * 256) ee_write<uint32_t>(slot, 0);
    }
    g_ride.slots.clear();
    g_ride.restore_pending = false;
}

// orig: (host) the hero's animation (the game's hero_anim_set) from `frame`, when the class has it; the same one again only
// when `restart`
void anim(int seq, float blend, int frame = 0, bool restart = false) {
    if (g_ride.anim == seq && !restart) return;
    const uint32_t hm = hero_view().moby.as<uint32_t>();
    const uint32_t cls = hm != 0 ? ru(hm + 0x24) : 0;
    if (cls == 0 || ru(cls + 0x48 + 4 * static_cast<uint32_t>(seq)) == 0) return;
    g_ride.anim = seq;
    hero_anim_set(static_cast<uint32_t>(seq), static_cast<uint32_t>(frame), blend);
}

// orig: (host) the hero's animation frame `f` (its frame +0x51, the part of the next +0x54), for the jump's frames in the air:
// the game plays a sequence on at its own rate and loops it, the race's board code picks them along the arc
void anim_frame(float f) {
    const uint32_t hm = hero_view().moby.as<uint32_t>();
    if (hm == 0 || g_ride.anim < 0 || ee_read<uint8_t>(hm + 0x53) != static_cast<uint32_t>(g_ride.anim)) return;
    const float w = std::floor(f);
    ee_write<uint8_t>(hm + 0x51, static_cast<uint8_t>(w));
    wf(hm + 0x54, f - w);
}

// orig: (host) the animation of the ride's frame: the board ridden on the ground; in the air the jump's frames along the arc
// (a jump from its take-off, a drive off an edge from 11), a long fall's own; on landing the jump's landing frames played
// once, then the board ridden again
void ride_anim() {
    Ride& R = g_ride;
    const uint32_t hm = hero_view().moby.as<uint32_t>();
    using A = Ride::Air;
    const float up_t = JUMP_SPEED / GRAVITY;  // (the time to the top of a jump; as long again down to the same height)
    switch (R.phase) {
        case A::Jump: {  // (the race's: 5..6 over the first quarter of the rise, then on to 14 at the landing)
            const float p = std::min(R.air_t / (2.0f * up_t), 0.97f);
            anim_frame(p < 0.28f ? JUMP_TAKEOFF + p / 0.28f : JUMP_TAKEOFF + 1.0f + (JUMP_LAND - JUMP_TAKEOFF - 1.0f) * (p - 0.28f) / 0.72f);
            if (R.vz < 0.0f && R.air_t > 2.0f * up_t + LONG_FALL) {
                R.phase = A::Fall;
                anim(SEQ_FALL, 8.0f);
            }
            break;
        }
        case A::Drop:
            anim_frame(std::min(JUMP_DROP + R.air_t * 6.0f, JUMP_LAND - 0.2f));
            if (R.air_t > LONG_FALL) {
                R.phase = A::Fall;
                anim(SEQ_FALL, 8.0f);
            }
            break;
        case A::Land: {  // (85 on from 14 at the game's rate: back to riding at its end, or if it looped)
            const uint32_t f = hm != 0 ? ee_read<uint8_t>(hm + 0x53) == SEQ_JUMP ? ee_read<uint8_t>(hm + 0x51) : 0 : 0;
            if (f < static_cast<uint32_t>(JUMP_LAND) || f >= static_cast<uint32_t>(JUMP_END)) {
                R.phase = A::None;
                anim(SEQ_RIDE, 6.0f);
            }
            break;
        }
        case A::Fall:
        case A::None: break;
    }
}

// orig: (host) the hero where the ride puts him: position, facing, velocity (his moby follows at his next update)
void place(const V3& p, float yaw, const V3& vel) {
    wv(hero_view().pos.ref(), p);
    wv(hero_view().camera_focus.ref(), p);
    for (uint32_t i = 0; i < 32; ++i) wv(hero_view().pos_ring[i].ref(), p);
    wv(hero_view().move_vel.ref(), vel);
    wv(hero_view().vel.ref(), {vel.x, vel.y, 0.0f});
    hero_view().rot.z.set_as<float>(yaw);
    const uint32_t hm = hero_view().moby.as<uint32_t>();
    if (hm != 0) {
        wv(hm + 0x10, p);
        wf(hm + 0x48, yaw);
    }
}

// orig: (host) off the board: the hero on foot (the game's standing state) at `p`
void get_off(const V3& p, float yaw) {
    place(p, yaw, {});
    if (hero_view().state.as<int32_t>() == static_cast<int32_t>(RIDE_STATE) || hero_view().state.as<int32_t>() == static_cast<int32_t>(FALL_STATE)) hero_set_state(0, 1);
    g_ride.on = false;
    g_mrp_guest_on = false;
    seqs_unhook();
}

// orig: (host) one game frame of riding
void step() {
    Ride& R = g_ride;
    const float fs = rf(FRAME_SCALE);
    const float DT = (fs > 0.5f && fs < 1.5f ? 1.0f / fs : 1.0f) / 60.0f;  // (a 50 Hz frame is longer)
    // the stick, through the camera as the hero's own walk turns it (hero_stick_move)
    const float sx = hero_view().stick_move.x.as<float>(), sy = hero_view().stick_move.y.as<float>();
    float mag = std::sqrt(sx * sx + sy * sy);
    if (mag > 1.0f) mag = 1.0f;
    if (mag > 0.2f) {
        const float want = wrap(rf(camera_view().angles.z.ee_addr()) + std::atan2(-sx, -sy));  // (stick up: the camera's heading; right: clockwise)
        const float d = wrap(want - R.yaw);
        const float t = R.speed / MAX_SPEED;
        const float rate = (TURN_SLOW + (TURN_FAST - TURN_SLOW) * std::min(1.0f, t)) * DT;
        R.yaw = wrap(R.yaw + std::clamp(d, -rate, rate));
        const float target = std::cos(d) > 0.0f ? MAX_SPEED * mag * std::cos(d) : 0.0f;
        if (R.speed < target) R.speed = std::min(target, R.speed + ACCEL * DT);
        else R.speed = std::max(target, R.speed - (std::cos(d) < -0.3f ? BRAKE : DRAG) * DT);
    } else {
        R.speed = std::max(0.0f, R.speed - DRAG * DT);
    }
    // the jump (a press of cross, on the ground or just off it; held, it does not jump again): always the same speed up
    const bool jump = R.jump_asked && (R.ground || R.air < COYOTE) && R.phase != Ride::Air::Jump;
    R.jump_asked = false;
    if (jump) {
        R.vz = JUMP_SPEED;
        R.ground = false;
        R.air = COYOTE;
        R.air_t = 0.0f;
        R.phase = Ride::Air::Jump;
        anim(SEQ_JUMP, 3.0f, static_cast<int>(JUMP_TAKEOFF), true);
    }
    // the horizontal move, the walls slid along
    const V3 fwd{std::cos(R.yaw), std::sin(R.yaw), 0.0f};
    V3 mv{fwd.x * R.speed * DT, fwd.y * R.speed * DT, 0.0f};
    for (int pass = 0; pass < 3 && (mv.x != 0.0f || mv.y != 0.0f); ++pass) {
        const float len = std::sqrt(mv.x * mv.x + mv.y * mv.y);
        V3 hit, n;
        bool wall = false;
        for (float h : {WALL_LOW, WALL_HIGH}) {
            const V3 a{R.pos.x, R.pos.y, R.pos.z + h};
            const V3 b{a.x + mv.x / len * (len + 0.45f), a.y + mv.y / len * (len + 0.45f), a.z};
            if (segment(a, b, hit, n) && std::fabs(n.z) <= 0.6f) {
                wall = true;
                break;
            }
        }
        if (!wall) break;
        const float nl = std::sqrt(n.x * n.x + n.y * n.y);
        if (nl <= 0.0f) break;
        const float nx = n.x / nl, ny = n.y / nl;
        const float into = mv.x * nx + mv.y * ny;
        if (into >= 0.0f) break;
        mv.x -= nx * into;
        mv.y -= ny * into;
        const float keep = std::sqrt(mv.x * mv.x + mv.y * mv.y) / len;  // (the speed the slide keeps)
        R.speed *= std::max(0.2f, keep);
        if (pass == 2) mv = {};  // (a corner: stopped)
    }
    V3 np{R.pos.x + mv.x, R.pos.y + mv.y, R.pos.z};
    // the ground under the new position: stepped up onto, followed down a slope, or a fall
    const float old_z = R.pos.z;
    const float down = R.ground ? SNAP_DOWN : std::max(0.05f, -R.vz * DT) + 0.05f;
    const bool rising = !R.ground && R.vz > 0.0f;
    V3 hit, n;
    bool on = false;
    if (!rising && segment({np.x, np.y, np.z + STEP_UP}, {np.x, np.y, np.z - down}, hit, n) && n.z > 0.5f) {
        np.z = hit.z;
        on = true;
    }
    if (on) {
        if (R.ground) R.vz = std::clamp((np.z - old_z) / DT, -12.0f, 12.0f);  // (the slope's: carried off a ramp's top)
        else R.vz = 0.0f;
        if (!R.ground && R.phase != Ride::Air::None && R.phase != Ride::Air::Land) {  // (landed: the jump's landing frames)
            if (R.phase == Ride::Air::Fall) anim(SEQ_JUMP, 4.0f, static_cast<int>(JUMP_LAND));
            else anim_frame(JUMP_LAND);
            R.phase = Ride::Air::Land;
        }
        R.ground = true;
        R.air = 0;
        ++R.grounded;
    } else {
        if (R.ground) R.vz = std::max(R.vz, 0.0f);
        R.ground = false;
        R.grounded = 0;
        ++R.air;
        R.air_t += DT;
        np.z += R.vz * DT - 0.5f * GRAVITY * DT * DT;  // (exact for a constant gravity: the same arc at 60 or 50 Hz)
        R.vz -= GRAVITY * DT;
        if (R.vz > 0.0f && segment({np.x, np.y, old_z + 1.2f}, {np.x, np.y, np.z + 1.5f}, hit, n) && n.z < -0.3f) {  // (a ceiling)
            R.vz = 0.0f;
            np.z = old_z;
        }
    }
    R.pos = np;
    // the last solid ground: where he was a quarter second ago on flat enough ground
    if (R.ground && n.z > 0.8f) {
        R.trail[R.trail_n % 16] = R.pos;
        ++R.trail_n;
        if (R.grounded > 16) {
            R.safe = R.trail[R.trail_n % 16];
            R.safe_yaw = R.yaw;
        }
    }
    // off the level: the void, the water, the kill height, the map's edge
    const bool water = hero_view().byte_12e4.as<uint8_t>() != 0 && R.pos.z < hero_view().water_z.as<float>() - 0.2f;
    const bool deep = R.pos.z < rf(KILL_Z) + 1.0f;
    const bool edge = R.pos.x < 3.0f || R.pos.y < 3.0f || R.pos.x > 1021.0f || R.pos.y > 1021.0f;
    if (water || deep || edge || R.air > LOST_FRAMES) {
        std::printf("[hoverboard] off the board (%s): back on foot at %.2f %.2f %.2f\n", water ? "water" : deep ? "below the level" : edge ? "the map's edge" : "a long fall",
                    R.safe.x, R.safe.y, R.safe.z);
        get_off(R.safe, R.safe_yaw);
        return;
    }
    place(R.pos, R.yaw, {});  // (no velocity: the game's own move of the hero, which runs in any state, would add it)
    // the animation
    if (!R.ground && R.air > COYOTE && (R.phase == Ride::Air::None || R.phase == Ride::Air::Land)) {  // (off an edge: the jump's falling frames)
        R.phase = Ride::Air::Drop;
        anim(SEQ_JUMP, 6.0f, static_cast<int>(JUMP_DROP), true);
    }
    ride_anim();
}

}  // namespace

// orig: (host) see dev_hoverboard.h
bool dev_free_board_on() { return g_ride.on; }

// orig: (host) see dev_hoverboard.h
bool dev_free_board_start() {
    Ride& R = g_ride;
    if (R.on) return true;
    if (R.restore_pending) seqs_unhook();
    const uint32_t hm = hero_view().moby.as<uint32_t>();
    if (hm == 0 || hero_view().respawn.as<uint8_t>() != 0 || hero_view().health.as<int32_t>() <= 0) return false;  // (no hero / lost / dying)
    if (hero_view().form.as<uint8_t>() != 0 || r32(GAME_MODE) != 0) return false;        // (another movement mode: the ship...; not playing)
    const int32_t sub = hero_view().substate.as<int32_t>();
    if (sub == 0x14) return false;
    if (!seqs_hook()) {
        seqs_unhook();
        return false;
    }
    if (hero_set_state(RIDE_STATE, 1) == 0 || hero_view().state.as<int32_t>() != static_cast<int32_t>(RIDE_STATE)) {
        seqs_unhook();
        return false;
    }
    std::vector<uint32_t> slots = std::move(R.slots);
    R = Ride{};
    R.slots = std::move(slots);
    R.on = true;
    R.level = r32(LEVEL);
    R.pos = rv(hero_view().pos.ref());
    R.yaw = hero_view().rot.z.as<float>();
    R.safe = R.pos;
    R.safe_yaw = R.yaw;
    R.ground = false;  // (the first step finds the ground)
    R.air = COYOTE;
    R.tick = hero_view().state_frames.as<uint32_t>();
    R.cross_was = (ru(PAD + 0x1a0) & CROSS) != 0;
    g_mrp_guest_class = SOURCE_LEVEL * 10000 + BOARD_CLASS;
    g_mrp_guest_lift = BOARD_LIFT;
    g_mrp_guest_on = true;
    anim(SEQ_RIDE, 6.0f);
    return true;
}

// orig: (host) see dev_hoverboard.h
void dev_free_board_stop() {
    if (!g_ride.on) return;
    get_off(g_ride.pos, g_ride.yaw);
}

// orig: (host) see dev_hoverboard.h
void dev_free_board_frame() {
    Ride& R = g_ride;
    if (!R.on) {
        if (R.restore_pending) seqs_unhook();
        return;
    }
    // the game took him off (a hit, a cutscene, the water...) or another level: the ride ends, the game's state kept
    if (r32(LEVEL) != R.level || hero_view().moby.as<uint32_t>() == 0) {
        R.on = false;
        g_mrp_guest_on = false;
        g_mrp_guest_class = -1;  // (not loaded with the next level's)
        R.slots.clear();  // (a new level: the hero's class is the new level's)
        return;
    }
    if (hero_view().state.as<int32_t>() == static_cast<int32_t>(FALL_STATE)) {  // (a level's pit: back on the last ground at once, as off the level)
        std::printf("[hoverboard] fell into the level's pit: back on foot at %.2f %.2f %.2f\n", R.safe.x, R.safe.y, R.safe.z);
        get_off(R.safe, R.safe_yaw);
        return;
    }
    if (hero_view().state.as<int32_t>() != static_cast<int32_t>(RIDE_STATE)) {
        std::printf("[hoverboard] the game took Ratchet off the board: state 0x%x (sub-state 0x%x, nanotech %d) at %.2f %.2f %.2f (kill height %.2f)\n", hero_view().state.as<int32_t>(), hero_view().substate.as<int32_t>(),
                    hero_view().health.as<int32_t>(), hero_view().pos.x.as<float>(), hero_view().pos.y.as<float>(), hero_view().pos.z.as<float>(), rf(KILL_Z));
        R.on = false;
        g_mrp_guest_on = false;
        seqs_unhook();
        return;
    }
    const int32_t mode = r32(GAME_MODE);
    g_mrp_guest_on = mode == 0 || mode == 3;  // (not in the level exit's flight)
    const bool cross = (ru(PAD + 0x1a0) & CROSS) != 0;  // (the press seen at any call: it jumps at the next step)
    if (mode == 0 && cross && !R.cross_was) R.jump_asked = true;
    R.cross_was = cross;
    const uint32_t tick = hero_view().state_frames.as<uint32_t>();
    if (tick == R.tick || mode != 0) return;  // (the hero not updated, or not playing: paused, a dialog, the level's exit)
    R.tick = tick;
    step();
}

}  // namespace rac1::devtools
