#ifndef RAC1_GAME_CAMERA_CAMERAS_H
#define RAC1_GAME_CAMERA_CAMERAS_H
// The cameras' state: 48 camera records (`Camera`, 0xa0 bytes each, from 0x167150), their live flags (0x169890), the
// active camera's work block (0x169110, 0x280 bytes; its layout is the active camera type's: `CameraFollowWork` for the
// follow camera, `CameraLookWork` for the look camera, `CameraScriptedWork`, `CameraOrbitWork`, `CameraRideWork`,
// `CameraRaceWork`, `CameraPathWork`, `CameraFlyWork`, `CameraFlyAlongWork`, `CameraRailWork`, `CameraFixedWork` and
// `CameraType14Work` for the other types) and the previous camera's copy of it (0x169390), and the fixed
// words (`CameraGlobals`, 0x166c80 .. 0x16714f): the view matrices, the view the rest of the game reads (the position,
// the angles, the shake), the active and previous camera's pointers and the work values after them. `camera_view()`
// reads and writes them by name.
//
// The interface names no address: a camera by its index (`camera_view().cameras[i].type`), the active one
// (`camera_view().active_camera().request`), a fixed word by its name (`camera_view().position.y`). The fields live in
// EE memory, in the level overlay's copy of these objects (their addresses move per level): a fixed field's address is
// its block's Veldin address translated as OV() translates it (once per translation), plus the field's offset; a
// record or work block reached through a pointer (the active camera's pointer, a camera handed on as `cam`, a camera's
// +0x70) is at the EE address the pointer holds. Every read and write is the original's, through the same EE accessor
// (a byte through lbu / sb, a halfword through lh / lhu / sh, a word through lw / lwu / sw, a float through lwc1 / swc1,
// a vector through V() or lq_sq, a matrix through M()).
//   camera_view().active                   the active camera's pointer word (operator T reads it now; `=` writes it)
//   camera_view().active_camera().type     a field of the camera the pointer names (the pointer read first)
//   camera_view().position.ref()           a vector's host reference (V()); a matrix's (M()): .view_matrices[k].ref()
//   camera_view().live[i]                  an element of an array, i at run time (no bounds check, as the original's)
//   .as<U>() / .set_as<U>(v)               the same bytes read / written as U (the original's other load / store)
//   .ee_addr()                             a field's or block's EE address, for a callee that takes one
//   .ee_addr(n)                            a scalar's EE address for a callee that reads or writes `n` bytes from it
//   x.copy_from(y)                         vector (block) y's bytes copied into vector (block) x (no EE address handed
//                                          out); a block's .copy_from_ee(src): the bytes at EE `src` copied in
//   .ee_key()                              a block's EE address as a key, without a lend: for a pointer word that
//                                          names the block (its readers go through the view)
//   x.set(v)                               a vector value's 16 bytes written into vector x at once
//   .ref() / .cell() / .value()            a scalar's host reference / float cell, a vector's 16 bytes as a value, for a
//                                          callee that takes those (no EE address handed out)
//   .bytes(n)                              the host bytes of `n` bytes from a scalar on, for a callee that reads or
//                                          writes a block in place (no EE address handed out)
// Storage: RAC1_CAMERAS=ee (the default) keeps every field in EE memory; native keeps the words of the blocks
// cam_detail::kStored names (the live flags; the view's position, angles and shake 0x166dc0..0x166e00 and the fixed words
// from 0x166e00 that cam_detail::stored() names; the
// per-frame copy of the active camera's record and work block) in a host object (cameras_state.h): their EE bytes are
// then an image, made current where something outside the view reads EE memory, and a field whose EE address is handed
// out is lent to EE memory until the game frame ends.
// Bridges, for what the game hands on by its EE address: camera_at(ee) (a camera record), camera_follow_work_at(ee) /
// camera_look_work_at(ee) and camera_<type>_work_at(ee) for the other types (a work block: a camera's +0x70).
// A field object is not copied: `auto x = camera_view().active` does not compile (a copy would read later); read into a
// value of the field's type instead.
//
// Names: from the comments of camera.cpp, camera_follow.cpp, camera_look.cpp and camera_mods.cpp, and for the other
// types' work blocks of camera_types.cpp, shared_race_camera.h, shared_cam19.cpp, oltanis_cameras.cpp, kerwan_camera.cpp
// and arrival_mobys.cpp (each field's comment below); a field named by its offset (`f_` a scalar, `v_` a vector) has a role nobody has described yet.
#include <game/math/vecmath.h>
#include <game/ovl/player_parts.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace rac1 {


// One camera, 0xa0 bytes (48 of them from 0x167150).
struct Camera {
    Vec4 rows[3];  // +0x0 rows +0x00/+0x10/+0x20
    Vec4 position;  // +0x30 position +0x30
    Vec4 v_40;  // +0x40
    float f_50;  // +0x50
    float f_54;  // +0x54
    float f_58;  // +0x58
    float f_5c;  // +0x5c
    float f_60;  // +0x60
    float drawn_position[3];  // +0x64 the drawn position +0x64
    uint32_t work;  // +0x70 the work block +0x70; camera_follow.cpp header
    uint32_t trigger;  // +0x74 its trigger kind +0x74
    float blend_speed;  // +0x78 the blend speed of the new camera (+0x78, default 0.018)
    uint8_t priority;  // +0x7c the switch priority +0x7c
    uint8_t switch_state;  // +0x7d the switch state +0x7d/+0x7e
    int16_t request;  // +0x7e the active camera's request +0x7e
    int16_t f_80;  // +0x80
    int16_t f_82;  // +0x82
    int16_t level_index;  // +0x84 the level camera index +0x84
    int16_t type;  // +0x86 the type id +0x86
    uint8_t f_88;  // +0x88
    uint8_t f_89;  // +0x89
    int16_t f_8a;  // +0x8a
    int16_t type_row;  // +0x8c the row of the type table +0x8c
    int16_t active;  // +0x8e the active flag +0x8e
    uint8_t pad_090[0x10];
};
static_assert(sizeof(Camera) == 0xa0);
static_assert(offsetof(Camera, rows) == 0x0);
static_assert(offsetof(Camera, position) == 0x30);
static_assert(offsetof(Camera, v_40) == 0x40);
static_assert(offsetof(Camera, f_50) == 0x50);
static_assert(offsetof(Camera, f_54) == 0x54);
static_assert(offsetof(Camera, f_58) == 0x58);
static_assert(offsetof(Camera, f_5c) == 0x5c);
static_assert(offsetof(Camera, f_60) == 0x60);
static_assert(offsetof(Camera, drawn_position) == 0x64);
static_assert(offsetof(Camera, work) == 0x70);
static_assert(offsetof(Camera, trigger) == 0x74);
static_assert(offsetof(Camera, blend_speed) == 0x78);
static_assert(offsetof(Camera, priority) == 0x7c);
static_assert(offsetof(Camera, switch_state) == 0x7d);
static_assert(offsetof(Camera, request) == 0x7e);
static_assert(offsetof(Camera, f_80) == 0x80);
static_assert(offsetof(Camera, f_82) == 0x82);
static_assert(offsetof(Camera, level_index) == 0x84);
static_assert(offsetof(Camera, type) == 0x86);
static_assert(offsetof(Camera, f_88) == 0x88);
static_assert(offsetof(Camera, f_89) == 0x89);
static_assert(offsetof(Camera, f_8a) == 0x8a);
static_assert(offsetof(Camera, type_row) == 0x8c);
static_assert(offsetof(Camera, active) == 0x8e);

// The follow camera's (type 0) work block, 0x280 bytes: the active camera's at 0x169110, the previous one's copy at 0x169390.
struct CameraFollowWork {
    Vec4 position;  // +0x0 +0x00 the position
    int16_t mode;  // +0x10 the mode flag +0x10
    int16_t f_12;  // +0x12
    int16_t f_14;  // +0x14
    int16_t f_16;  // +0x16
    uint8_t pad_018[0x8];
    int16_t blend;  // +0x20 a hand-over blend (W+0x20); header: +0x20 the timers
    int16_t f_22;  // +0x22
    float f_24;  // +0x24
    float f_28;  // +0x28
    float f_2c;  // +0x2c
    float f_30;  // +0x30
    float f_34;  // +0x34
    float f_38;  // +0x38
    uint8_t pad_03c[0x4];
    Vec4 target;  // +0x40 +0x40 the target (the hero position)
    Vec4 v_50;  // +0x50
    Vec4 v_60;  // +0x60
    Vec4 v_70;  // +0x70
    Vec4 v_80;  // +0x80
    Vec4 height_point;  // +0x90 the height point +0x90
    Vec4 v_a0;  // +0xa0
    Vec4 v_b0;  // +0xb0
    Vec4 v_c0;  // +0xc0
    Vec4 look_point;  // +0xd0 spring the look point T+0x90 (T = W+0x40)
    Vec4 v_e0;  // +0xe0
    float height;  // +0xf0 the height +0xf0
    float look_height;  // +0xf4 the look height +0xf4
    float look_height_rate;  // +0xf8 rate +0xf8
    uint32_t f_fc;  // +0xfc
    uint32_t hero_moby;  // +0x100 the hero moby +0x100
    uint8_t f_104;  // +0x104
    uint8_t f_105;  // +0x105
    int16_t f_106;  // +0x106
    float f_108;  // +0x108
    float f_10c;  // +0x10c
    float f_110;  // +0x110
    int16_t f_114;  // +0x114
    uint8_t flag_116;  // +0x116 the flag +0x116
    uint8_t f_117;  // +0x117
    int16_t f_118;  // +0x118
    int16_t f_11a;  // +0x11a
    float spring_rate;  // +0x11c the spring rates +0x11c / +0x120
    float spring_rate_2;  // +0x120 the spring rates +0x11c / +0x120
    float f_124;  // +0x124
    float f_128;  // +0x128
    uint8_t pad_12c[0x4];
    Vec4 offset;  // +0x130 +0x130 the offset from the target
    Vec4 offset_spring;  // +0x140 the offset W+0x140 springs toward W+0x130
    float f_150;  // +0x150
    float f_154;  // +0x154
    float f_158;  // +0x158
    float distance;  // +0x15c the distances (+0x15c / +0x160); cam0_ease_offset: its length is capped at +0x15c
    float distance_up;  // +0x160 +0x90 (the distance +0x160 up)
    float f_164;  // +0x164
    float f_168;  // +0x168
    int16_t f_16c;  // +0x16c
    int16_t f_16e;  // +0x16e
    float f_170;  // +0x170
    uint32_t f_174;  // +0x174
    float f_178;  // +0x178
    float f_17c;  // +0x17c
    uint32_t f_180;  // +0x180
    float f_184;  // +0x184
    float f_188;  // +0x188
    uint8_t pad_18c[0x4];
    uint32_t spring;  // +0x190 +0x190 / +0x1a8 the springs
    uint32_t f_194;  // +0x194
    float f_198;  // +0x198
    float f_19c;  // +0x19c
    float f_1a0;  // +0x1a0
    float f_1a4;  // +0x1a4
    float spring_2;  // +0x1a8 +0x190 / +0x1a8 the springs
    float f_1ac;  // +0x1ac
    float f_1b0;  // +0x1b0
    float f_1b4;  // +0x1b4
    int32_t flags;  // +0x1b8 the follow camera's flags +0x1b8 | 3
    float turn_speed;  // +0x1bc the turn speed +0x1bc
    float f_1c0;  // +0x1c0
    float scripted_yaw;  // +0x1c4 the turn rate +0x1c4; cam0_stick: the scripted +0x1c4
    float f_1c8;  // +0x1c8
    float scripted_pitch;  // +0x1cc pitch `b` (or +0x1cc)
    Vec4 collision;  // +0x1d0 +0x1d0 the collision state
    Vec4 v_1e0;  // +0x1e0
    Vec4 v_1f0;  // +0x1f0
    float pull_in;  // +0x200 the pull-in W+0x200
    int16_t f_204;  // +0x204
    int16_t f_206;  // +0x206
    int16_t wall_side;  // +0x208 the side the wall is on goes to W+0x208 (1 / -1 / 0)
    int16_t f_20a;  // +0x20a
    float f_20c;  // +0x20c
    float f_210;  // +0x210
    float f_214;  // +0x214
    uint32_t f_218;  // +0x218
    int32_t f_21c;  // +0x21c
    int32_t pitch_state;  // +0x220 +0x220 the pitch state
    int16_t f_224;  // +0x224
    int16_t flag_226;  // +0x226 the flag +0x226
    float f_228;  // +0x228
    float f_22c;  // +0x22c
    int32_t state;  // +0x230 kinds 10 / 11 set the follow camera's state +0x230
    uint8_t pad_234[0xc];
    Vec4 previous_target;  // +0x240 +0x240 the previous target
    Vec4 v_250;  // +0x250
    uint8_t pad_260[0x4];
    uint32_t f_264;  // +0x264
    int16_t f_268;  // +0x268
    uint8_t pad_26a[0x16];
};
static_assert(sizeof(CameraFollowWork) == 0x280);
static_assert(offsetof(CameraFollowWork, position) == 0x0);
static_assert(offsetof(CameraFollowWork, mode) == 0x10);
static_assert(offsetof(CameraFollowWork, f_12) == 0x12);
static_assert(offsetof(CameraFollowWork, f_14) == 0x14);
static_assert(offsetof(CameraFollowWork, f_16) == 0x16);
static_assert(offsetof(CameraFollowWork, blend) == 0x20);
static_assert(offsetof(CameraFollowWork, f_22) == 0x22);
static_assert(offsetof(CameraFollowWork, f_24) == 0x24);
static_assert(offsetof(CameraFollowWork, f_28) == 0x28);
static_assert(offsetof(CameraFollowWork, f_2c) == 0x2c);
static_assert(offsetof(CameraFollowWork, f_30) == 0x30);
static_assert(offsetof(CameraFollowWork, f_34) == 0x34);
static_assert(offsetof(CameraFollowWork, f_38) == 0x38);
static_assert(offsetof(CameraFollowWork, target) == 0x40);
static_assert(offsetof(CameraFollowWork, v_50) == 0x50);
static_assert(offsetof(CameraFollowWork, v_60) == 0x60);
static_assert(offsetof(CameraFollowWork, v_70) == 0x70);
static_assert(offsetof(CameraFollowWork, v_80) == 0x80);
static_assert(offsetof(CameraFollowWork, height_point) == 0x90);
static_assert(offsetof(CameraFollowWork, v_a0) == 0xa0);
static_assert(offsetof(CameraFollowWork, v_b0) == 0xb0);
static_assert(offsetof(CameraFollowWork, v_c0) == 0xc0);
static_assert(offsetof(CameraFollowWork, look_point) == 0xd0);
static_assert(offsetof(CameraFollowWork, v_e0) == 0xe0);
static_assert(offsetof(CameraFollowWork, height) == 0xf0);
static_assert(offsetof(CameraFollowWork, look_height) == 0xf4);
static_assert(offsetof(CameraFollowWork, look_height_rate) == 0xf8);
static_assert(offsetof(CameraFollowWork, f_fc) == 0xfc);
static_assert(offsetof(CameraFollowWork, hero_moby) == 0x100);
static_assert(offsetof(CameraFollowWork, f_104) == 0x104);
static_assert(offsetof(CameraFollowWork, f_105) == 0x105);
static_assert(offsetof(CameraFollowWork, f_106) == 0x106);
static_assert(offsetof(CameraFollowWork, f_108) == 0x108);
static_assert(offsetof(CameraFollowWork, f_10c) == 0x10c);
static_assert(offsetof(CameraFollowWork, f_110) == 0x110);
static_assert(offsetof(CameraFollowWork, f_114) == 0x114);
static_assert(offsetof(CameraFollowWork, flag_116) == 0x116);
static_assert(offsetof(CameraFollowWork, f_117) == 0x117);
static_assert(offsetof(CameraFollowWork, f_118) == 0x118);
static_assert(offsetof(CameraFollowWork, f_11a) == 0x11a);
static_assert(offsetof(CameraFollowWork, spring_rate) == 0x11c);
static_assert(offsetof(CameraFollowWork, spring_rate_2) == 0x120);
static_assert(offsetof(CameraFollowWork, f_124) == 0x124);
static_assert(offsetof(CameraFollowWork, f_128) == 0x128);
static_assert(offsetof(CameraFollowWork, offset) == 0x130);
static_assert(offsetof(CameraFollowWork, offset_spring) == 0x140);
static_assert(offsetof(CameraFollowWork, f_150) == 0x150);
static_assert(offsetof(CameraFollowWork, f_154) == 0x154);
static_assert(offsetof(CameraFollowWork, f_158) == 0x158);
static_assert(offsetof(CameraFollowWork, distance) == 0x15c);
static_assert(offsetof(CameraFollowWork, distance_up) == 0x160);
static_assert(offsetof(CameraFollowWork, f_164) == 0x164);
static_assert(offsetof(CameraFollowWork, f_168) == 0x168);
static_assert(offsetof(CameraFollowWork, f_16c) == 0x16c);
static_assert(offsetof(CameraFollowWork, f_16e) == 0x16e);
static_assert(offsetof(CameraFollowWork, f_170) == 0x170);
static_assert(offsetof(CameraFollowWork, f_174) == 0x174);
static_assert(offsetof(CameraFollowWork, f_178) == 0x178);
static_assert(offsetof(CameraFollowWork, f_17c) == 0x17c);
static_assert(offsetof(CameraFollowWork, f_180) == 0x180);
static_assert(offsetof(CameraFollowWork, f_184) == 0x184);
static_assert(offsetof(CameraFollowWork, f_188) == 0x188);
static_assert(offsetof(CameraFollowWork, spring) == 0x190);
static_assert(offsetof(CameraFollowWork, f_194) == 0x194);
static_assert(offsetof(CameraFollowWork, f_198) == 0x198);
static_assert(offsetof(CameraFollowWork, f_19c) == 0x19c);
static_assert(offsetof(CameraFollowWork, f_1a0) == 0x1a0);
static_assert(offsetof(CameraFollowWork, f_1a4) == 0x1a4);
static_assert(offsetof(CameraFollowWork, spring_2) == 0x1a8);
static_assert(offsetof(CameraFollowWork, f_1ac) == 0x1ac);
static_assert(offsetof(CameraFollowWork, f_1b0) == 0x1b0);
static_assert(offsetof(CameraFollowWork, f_1b4) == 0x1b4);
static_assert(offsetof(CameraFollowWork, flags) == 0x1b8);
static_assert(offsetof(CameraFollowWork, turn_speed) == 0x1bc);
static_assert(offsetof(CameraFollowWork, f_1c0) == 0x1c0);
static_assert(offsetof(CameraFollowWork, scripted_yaw) == 0x1c4);
static_assert(offsetof(CameraFollowWork, f_1c8) == 0x1c8);
static_assert(offsetof(CameraFollowWork, scripted_pitch) == 0x1cc);
static_assert(offsetof(CameraFollowWork, collision) == 0x1d0);
static_assert(offsetof(CameraFollowWork, v_1e0) == 0x1e0);
static_assert(offsetof(CameraFollowWork, v_1f0) == 0x1f0);
static_assert(offsetof(CameraFollowWork, pull_in) == 0x200);
static_assert(offsetof(CameraFollowWork, f_204) == 0x204);
static_assert(offsetof(CameraFollowWork, f_206) == 0x206);
static_assert(offsetof(CameraFollowWork, wall_side) == 0x208);
static_assert(offsetof(CameraFollowWork, f_20a) == 0x20a);
static_assert(offsetof(CameraFollowWork, f_20c) == 0x20c);
static_assert(offsetof(CameraFollowWork, f_210) == 0x210);
static_assert(offsetof(CameraFollowWork, f_214) == 0x214);
static_assert(offsetof(CameraFollowWork, f_218) == 0x218);
static_assert(offsetof(CameraFollowWork, f_21c) == 0x21c);
static_assert(offsetof(CameraFollowWork, pitch_state) == 0x220);
static_assert(offsetof(CameraFollowWork, f_224) == 0x224);
static_assert(offsetof(CameraFollowWork, flag_226) == 0x226);
static_assert(offsetof(CameraFollowWork, f_228) == 0x228);
static_assert(offsetof(CameraFollowWork, f_22c) == 0x22c);
static_assert(offsetof(CameraFollowWork, state) == 0x230);
static_assert(offsetof(CameraFollowWork, previous_target) == 0x240);
static_assert(offsetof(CameraFollowWork, v_250) == 0x250);
static_assert(offsetof(CameraFollowWork, f_264) == 0x264);
static_assert(offsetof(CameraFollowWork, f_268) == 0x268);

// The look camera's work block (the same 0x280 bytes when it is the active camera): its springs.
struct CameraLookWork {
    float yaw;  // +0x0 the yaw
    float yaw_speed;  // +0x4 camera_spring's speed of the yaw
    float pitch;  // +0x8 the pitch
    float pitch_speed;  // +0xc camera_spring's speed of the pitch
    float tilt;  // +0x10 the pitch turned so far (limited to +-1.47)
    float lean;  // +0x14 the lean forward when looking down
    float lean_speed;  // +0x18 camera_spring's speed of the lean
    uint8_t pad_01c[0x264];
};
static_assert(sizeof(CameraLookWork) == 0x280);
static_assert(offsetof(CameraLookWork, yaw) == 0x0);
static_assert(offsetof(CameraLookWork, yaw_speed) == 0x4);
static_assert(offsetof(CameraLookWork, pitch) == 0x8);
static_assert(offsetof(CameraLookWork, pitch_speed) == 0xc);
static_assert(offsetof(CameraLookWork, tilt) == 0x10);
static_assert(offsetof(CameraLookWork, lean) == 0x14);
static_assert(offsetof(CameraLookWork, lean_speed) == 0x18);

// The scripted camera's (type id 5, row 2 of the engine's type table) work block: the springs of its position and angles, the target it snaps, eases or swings to, the timer of the ease.
struct CameraScriptedWork {
    Vec4 position_speed;  // +0x0 the springs ... their speeds cleared; camera_types.cpp header: follows the target with springs (position w+0x00..)
    float position_k;  // +0x10 the springs: position k 0.3 / damping 0.3 / max 1 (+0x10.., on +0x1c)
    float position_damping;  // +0x14 position k 0.3 / damping 0.3 / max 1 (+0x10..)
    float position_max;  // +0x18 position k 0.3 / damping 0.3 / max 1 (+0x10..)
    int16_t position_on;  // +0x1c position k / damping / max (+0x10.., on +0x1c)
    uint8_t pad_01e[0x12];
    Vec4 angles_speed;  // +0x30 their speeds cleared; camera_types.cpp header: angles w+0x30..
    uint8_t pad_040[0x10];
    float angles_k;  // +0x50 angles 0.05 / 0.3 / 1 (+0x50.., on +0x5c)
    float angles_damping;  // +0x54 angles 0.05 / 0.3 / 1 (+0x50..): the damping
    float angles_max;  // +0x58 angles 0.05 / 0.3 / 1 (+0x50..): the max
    int16_t angles_on;  // +0x5c angles (+0x50.., on +0x5c)
    uint8_t pad_05e[0x22];
    Vec4 target_position;  // +0x80 1 snaps to the target position w+0x80
    Vec4 target_angles;  // +0x90 / angles w+0x90
    uint8_t pad_0a0[0x20];
    uint32_t f_c0;  // +0xc0
    uint8_t pad_0c4[0x1c];
    int32_t timer;  // +0xe0 2 cosine-eases there over the timer w+0xe0
    int32_t timer_length;  // +0xe4 (length w+0xe4)
    float f_e8;  // +0xe8
    float f_ec;  // +0xec
    float f_f0;  // +0xf0
    uint8_t pad_0f4[0x8];
    float swing[3];  // +0xfc 3 swings round the hero (yaw / pitch / distance w+0xfc..)
    uint8_t pad_108[0x8];
    Vec4 swing_centre;  // +0x110 the centre w+0x110 toward the hero
    int32_t collide;  // +0x120 (with w+0x120 set) the view pushed out of the collision; camera_scripted_set: t0 at its data +0x120
    float f_124;  // +0x124
    float f_128;  // +0x128
    uint8_t pad_12c[0x154];
};
static_assert(sizeof(CameraScriptedWork) == 0x280);
static_assert(offsetof(CameraScriptedWork, position_speed) == 0x0);
static_assert(offsetof(CameraScriptedWork, position_k) == 0x10);
static_assert(offsetof(CameraScriptedWork, position_damping) == 0x14);
static_assert(offsetof(CameraScriptedWork, position_max) == 0x18);
static_assert(offsetof(CameraScriptedWork, position_on) == 0x1c);
static_assert(offsetof(CameraScriptedWork, angles_speed) == 0x30);
static_assert(offsetof(CameraScriptedWork, angles_k) == 0x50);
static_assert(offsetof(CameraScriptedWork, angles_damping) == 0x54);
static_assert(offsetof(CameraScriptedWork, angles_max) == 0x58);
static_assert(offsetof(CameraScriptedWork, angles_on) == 0x5c);
static_assert(offsetof(CameraScriptedWork, target_position) == 0x80);
static_assert(offsetof(CameraScriptedWork, target_angles) == 0x90);
static_assert(offsetof(CameraScriptedWork, f_c0) == 0xc0);
static_assert(offsetof(CameraScriptedWork, timer) == 0xe0);
static_assert(offsetof(CameraScriptedWork, timer_length) == 0xe4);
static_assert(offsetof(CameraScriptedWork, f_e8) == 0xe8);
static_assert(offsetof(CameraScriptedWork, f_ec) == 0xec);
static_assert(offsetof(CameraScriptedWork, f_f0) == 0xf0);
static_assert(offsetof(CameraScriptedWork, swing) == 0xfc);
static_assert(offsetof(CameraScriptedWork, swing_centre) == 0x110);
static_assert(offsetof(CameraScriptedWork, collide) == 0x120);
static_assert(offsetof(CameraScriptedWork, f_124) == 0x124);
static_assert(offsetof(CameraScriptedWork, f_128) == 0x128);

// The orbit camera's (type id 6, row 3 of the engine's type table) work block: the orbit's targets, its centre and the centre's target.
struct CameraOrbitWork {
    uint8_t pad_000[0x4];
    float f_04;  // +0x4
    float f_08;  // +0x8
    float f_0c;  // +0xc
    float f_10;  // +0x10
    float targets[5];  // +0x14 yaw / pitch / distance / two offsets at cam+0x50.. sprung toward w+0x14..
    float f_28;  // +0x28
    float f_2c;  // +0x2c
    float f_30;  // +0x30
    float f_34;  // +0x34
    float f_38;  // +0x38
    float f_3c;  // +0x3c
    float f_40;  // +0x40
    float f_44;  // +0x44
    float f_48;  // +0x48
    float f_4c;  // +0x4c
    float f_50;  // +0x50
    float f_54;  // +0x54
    float f_58;  // +0x58
    float f_5c;  // +0x5c
    float f_60;  // +0x60
    uint8_t pad_064[0x1c];
    Vec4 centre_target;  // +0x80 the centre toward w+0x80
    float f_90;  // +0x90
    float f_94;  // +0x94
    float f_98;  // +0x98
    int32_t centre_snap;  // +0x9c (or put there with w+0x9c)
    float f_a0;  // +0xa0
    float f_a4;  // +0xa4
    float f_a8;  // +0xa8
    float f_ac;  // +0xac
    Vec4 centre;  // +0xb0 about the centre w+0xb0
    Vec4 hero_row;  // +0xc0 w+0xc0: the hero's +0x10 row (its lane z: cam6_place: the yaw turned by w+0xc8 first)
    uint8_t pad_0d0[0x20];
    uint32_t f_f0;  // +0xf0
    uint8_t pad_0f4[0x18c];
};
static_assert(sizeof(CameraOrbitWork) == 0x280);
static_assert(offsetof(CameraOrbitWork, f_04) == 0x4);
static_assert(offsetof(CameraOrbitWork, f_08) == 0x8);
static_assert(offsetof(CameraOrbitWork, f_0c) == 0xc);
static_assert(offsetof(CameraOrbitWork, f_10) == 0x10);
static_assert(offsetof(CameraOrbitWork, targets) == 0x14);
static_assert(offsetof(CameraOrbitWork, f_28) == 0x28);
static_assert(offsetof(CameraOrbitWork, f_2c) == 0x2c);
static_assert(offsetof(CameraOrbitWork, f_30) == 0x30);
static_assert(offsetof(CameraOrbitWork, f_34) == 0x34);
static_assert(offsetof(CameraOrbitWork, f_38) == 0x38);
static_assert(offsetof(CameraOrbitWork, f_3c) == 0x3c);
static_assert(offsetof(CameraOrbitWork, f_40) == 0x40);
static_assert(offsetof(CameraOrbitWork, f_44) == 0x44);
static_assert(offsetof(CameraOrbitWork, f_48) == 0x48);
static_assert(offsetof(CameraOrbitWork, f_4c) == 0x4c);
static_assert(offsetof(CameraOrbitWork, f_50) == 0x50);
static_assert(offsetof(CameraOrbitWork, f_54) == 0x54);
static_assert(offsetof(CameraOrbitWork, f_58) == 0x58);
static_assert(offsetof(CameraOrbitWork, f_5c) == 0x5c);
static_assert(offsetof(CameraOrbitWork, f_60) == 0x60);
static_assert(offsetof(CameraOrbitWork, centre_target) == 0x80);
static_assert(offsetof(CameraOrbitWork, f_90) == 0x90);
static_assert(offsetof(CameraOrbitWork, f_94) == 0x94);
static_assert(offsetof(CameraOrbitWork, f_98) == 0x98);
static_assert(offsetof(CameraOrbitWork, centre_snap) == 0x9c);
static_assert(offsetof(CameraOrbitWork, f_a0) == 0xa0);
static_assert(offsetof(CameraOrbitWork, f_a4) == 0xa4);
static_assert(offsetof(CameraOrbitWork, f_a8) == 0xa8);
static_assert(offsetof(CameraOrbitWork, f_ac) == 0xac);
static_assert(offsetof(CameraOrbitWork, centre) == 0xb0);
static_assert(offsetof(CameraOrbitWork, hero_row) == 0xc0);
static_assert(offsetof(CameraOrbitWork, f_f0) == 0xf0);

// The riding camera's (type id 7, row 4 of the engine's type table: the hero riding a moby) work block: the yaw behind the hero, the aim's height, the ridden moby.
struct CameraRideWork {
    Vec4 v_00;  // +0x0
    float f_10;  // +0x10
    float f_14;  // +0x14
    uint32_t f_18;  // +0x18
    int16_t f_1c;  // +0x1c
    int16_t f_1e;  // +0x1e
    uint8_t pad_020[0x10];
    float ramp;  // +0x30 or in hero state 0x25 taken in a ramp w+0x30 up to 1
    float f_34;  // +0x34
    float f_38;  // +0x38
    uint32_t f_3c;  // +0x3c
    uint8_t pad_040[0x30];
    Vec4 v_70;  // +0x70
    int32_t f_80;  // +0x80
    uint32_t f_84;  // +0x84
    float f_88;  // +0x88
    float aim_height;  // +0x8c the view turned toward the hero (+w+0x8c above)
    uint8_t pad_090[0x8];
    float f_98;  // +0x98
    float f_9c;  // +0x9c
    float f_a0;  // +0xa0
    float f_a4;  // +0xa4
    uint8_t pad_0a8[0x8];
    float f_b0;  // +0xb0
    float f_b4;  // +0xb4
    float yaw;  // +0xb8 a yaw w+0xb8 sprung behind the hero
    uint32_t f_bc;  // +0xbc
    uint32_t ridden_moby;  // +0xc0 the hero's moby ... is not the one w+0xc0 was set up for
    uint8_t pad_0c4[0x1bc];
};
static_assert(sizeof(CameraRideWork) == 0x280);
static_assert(offsetof(CameraRideWork, v_00) == 0x0);
static_assert(offsetof(CameraRideWork, f_10) == 0x10);
static_assert(offsetof(CameraRideWork, f_14) == 0x14);
static_assert(offsetof(CameraRideWork, f_18) == 0x18);
static_assert(offsetof(CameraRideWork, f_1c) == 0x1c);
static_assert(offsetof(CameraRideWork, f_1e) == 0x1e);
static_assert(offsetof(CameraRideWork, ramp) == 0x30);
static_assert(offsetof(CameraRideWork, f_34) == 0x34);
static_assert(offsetof(CameraRideWork, f_38) == 0x38);
static_assert(offsetof(CameraRideWork, f_3c) == 0x3c);
static_assert(offsetof(CameraRideWork, v_70) == 0x70);
static_assert(offsetof(CameraRideWork, f_80) == 0x80);
static_assert(offsetof(CameraRideWork, f_84) == 0x84);
static_assert(offsetof(CameraRideWork, f_88) == 0x88);
static_assert(offsetof(CameraRideWork, aim_height) == 0x8c);
static_assert(offsetof(CameraRideWork, f_98) == 0x98);
static_assert(offsetof(CameraRideWork, f_9c) == 0x9c);
static_assert(offsetof(CameraRideWork, f_a0) == 0xa0);
static_assert(offsetof(CameraRideWork, f_a4) == 0xa4);
static_assert(offsetof(CameraRideWork, f_b0) == 0xb0);
static_assert(offsetof(CameraRideWork, f_b4) == 0xb4);
static_assert(offsetof(CameraRideWork, yaw) == 0xb8);
static_assert(offsetof(CameraRideWork, f_bc) == 0xbc);
static_assert(offsetof(CameraRideWork, ridden_moby) == 0xc0);

// The hoverboard races' camera's (type 8 of Rilgar and Kalebo III) work block: the springs, the board's point, the orbit, the distances and their targets, the lean, the drift.
struct CameraRaceWork {
    Vec4 spring_speeds;  // +0x0 the position springs' speeds +0x00
    float tuning_k;  // +0x10 their tuning +0x10..+0x18; race_cam_params: k to +0x10
    float tuning_damp;  // +0x14 their tuning +0x10..+0x18; race_cam_params: damp to +0x14
    float f_18;  // +0x18
    int16_t orbit_flag;  // +0x1c the orbit flag +0x1c
    uint8_t pad_01e[0x12];
    Vec4 v_30;  // +0x30
    uint8_t pad_040[0x10];
    float f_50;  // +0x50
    float f_54;  // +0x54
    uint32_t f_58;  // +0x58
    int16_t f_5c;  // +0x5c
    uint8_t pad_05e[0x12];
    float f_70;  // +0x70
    uint8_t pad_074[0xc];
    Vec4 board_point;  // +0x80 the board's point +0x80 (its height +0x88)
    uint8_t pad_090[0x10];
    Vec4 up;  // +0xa0 the way up +0xa0
    Vec4 orbit_axis;  // +0xb0 the orbit's axis +0xb0
    uint32_t f_c0;  // +0xc0
    uint32_t f_c4;  // +0xc4
    float f_c8;  // +0xc8
    float lift;  // +0xcc the lift +0xcc
    uint8_t pad_0d0[0x8];
    float f_d8;  // +0xd8
    float f_dc;  // +0xdc
    float distance;  // +0xe0 the distance +0xe0
    float f_e4;  // +0xe4
    uint8_t pad_0e8[0x8];
    float height;  // +0xf0 / height +0xf0
    uint8_t pad_0f4[0xc];
    Vec4 v_100;  // +0x100
    float f_110;  // +0x110
    uint8_t pad_114[0xc];
    Vec4 lean_spring;  // +0x120 the sideways lean +0x140 and its spring +0x120..
    uint8_t pad_130[0x4];
    float f_134;  // +0x134
    float f_138;  // +0x138
    float f_13c;  // +0x13c
    float lean;  // +0x140 the sideways lean +0x140
    uint8_t pad_144[0xc];
    float orbit_springs;  // +0x150 the orbit's springs +0x150..
    float f_154;  // +0x154
    float f_158;  // +0x158
    float f_15c;  // +0x15c
    float f_160;  // +0x160
    float f_164;  // +0x164
    float f_168;  // +0x168
    float f_16c;  // +0x16c
    float f_170;  // +0x170
    float f_174;  // +0x174
    float f_178;  // +0x178
    float f_17c;  // +0x17c
    float lift_target;  // +0x180 lift to +0x180 (the targets +0x180..+0x194)
    float distance_target;  // +0x184 dist to +0x184
    float height_target;  // +0x188 height to +0x188
    float boost_lift;  // +0x18c boost_lift to +0x18c
    float boost_distance;  // +0x190 boost_dist to +0x190
    float boost_height;  // +0x194 boost_height to +0x194
    uint8_t pad_198[0x8];
    Vec4 v_1a0;  // +0x1a0
    Vec4 drift;  // +0x1b0 the drift +0x1b0
    Vec4 drift_speeds;  // +0x1c0 the drift +0x1b0 (its speeds +0x1c0)
    Vec4 next_point;  // +0x1d0 the board's next point +0x1d0
    uint8_t pad_1e0[0xa0];
};
static_assert(sizeof(CameraRaceWork) == 0x280);
static_assert(offsetof(CameraRaceWork, spring_speeds) == 0x0);
static_assert(offsetof(CameraRaceWork, tuning_k) == 0x10);
static_assert(offsetof(CameraRaceWork, tuning_damp) == 0x14);
static_assert(offsetof(CameraRaceWork, f_18) == 0x18);
static_assert(offsetof(CameraRaceWork, orbit_flag) == 0x1c);
static_assert(offsetof(CameraRaceWork, v_30) == 0x30);
static_assert(offsetof(CameraRaceWork, f_50) == 0x50);
static_assert(offsetof(CameraRaceWork, f_54) == 0x54);
static_assert(offsetof(CameraRaceWork, f_58) == 0x58);
static_assert(offsetof(CameraRaceWork, f_5c) == 0x5c);
static_assert(offsetof(CameraRaceWork, f_70) == 0x70);
static_assert(offsetof(CameraRaceWork, board_point) == 0x80);
static_assert(offsetof(CameraRaceWork, up) == 0xa0);
static_assert(offsetof(CameraRaceWork, orbit_axis) == 0xb0);
static_assert(offsetof(CameraRaceWork, f_c0) == 0xc0);
static_assert(offsetof(CameraRaceWork, f_c4) == 0xc4);
static_assert(offsetof(CameraRaceWork, f_c8) == 0xc8);
static_assert(offsetof(CameraRaceWork, lift) == 0xcc);
static_assert(offsetof(CameraRaceWork, f_d8) == 0xd8);
static_assert(offsetof(CameraRaceWork, f_dc) == 0xdc);
static_assert(offsetof(CameraRaceWork, distance) == 0xe0);
static_assert(offsetof(CameraRaceWork, f_e4) == 0xe4);
static_assert(offsetof(CameraRaceWork, height) == 0xf0);
static_assert(offsetof(CameraRaceWork, v_100) == 0x100);
static_assert(offsetof(CameraRaceWork, f_110) == 0x110);
static_assert(offsetof(CameraRaceWork, lean_spring) == 0x120);
static_assert(offsetof(CameraRaceWork, f_134) == 0x134);
static_assert(offsetof(CameraRaceWork, f_138) == 0x138);
static_assert(offsetof(CameraRaceWork, f_13c) == 0x13c);
static_assert(offsetof(CameraRaceWork, lean) == 0x140);
static_assert(offsetof(CameraRaceWork, orbit_springs) == 0x150);
static_assert(offsetof(CameraRaceWork, f_154) == 0x154);
static_assert(offsetof(CameraRaceWork, f_158) == 0x158);
static_assert(offsetof(CameraRaceWork, f_15c) == 0x15c);
static_assert(offsetof(CameraRaceWork, f_160) == 0x160);
static_assert(offsetof(CameraRaceWork, f_164) == 0x164);
static_assert(offsetof(CameraRaceWork, f_168) == 0x168);
static_assert(offsetof(CameraRaceWork, f_16c) == 0x16c);
static_assert(offsetof(CameraRaceWork, f_170) == 0x170);
static_assert(offsetof(CameraRaceWork, f_174) == 0x174);
static_assert(offsetof(CameraRaceWork, f_178) == 0x178);
static_assert(offsetof(CameraRaceWork, f_17c) == 0x17c);
static_assert(offsetof(CameraRaceWork, lift_target) == 0x180);
static_assert(offsetof(CameraRaceWork, distance_target) == 0x184);
static_assert(offsetof(CameraRaceWork, height_target) == 0x188);
static_assert(offsetof(CameraRaceWork, boost_lift) == 0x18c);
static_assert(offsetof(CameraRaceWork, boost_distance) == 0x190);
static_assert(offsetof(CameraRaceWork, boost_height) == 0x194);
static_assert(offsetof(CameraRaceWork, v_1a0) == 0x1a0);
static_assert(offsetof(CameraRaceWork, drift) == 0x1b0);
static_assert(offsetof(CameraRaceWork, drift_speeds) == 0x1c0);
static_assert(offsetof(CameraRaceWork, next_point) == 0x1d0);

// The path camera's (type 3 of Novalis, Rilgar, Batalia, Kalebo III and Drek's fleet: slides and rails) work block.
struct CameraPathWork {
    Vec4 v_00;  // +0x0
    float f_10;  // +0x10
    float f_14;  // +0x14
    uint32_t f_18;  // +0x18
    int16_t f_1c;  // +0x1c
    uint8_t pad_01e[0x2];
    float f_20;  // +0x20
    uint32_t f_24;  // +0x24
    uint8_t pad_028[0x8];
    Vec4 v_30;  // +0x30
    uint8_t pad_040[0x10];
    float f_50;  // +0x50
    float f_54;  // +0x54
    float f_58;  // +0x58
    int16_t f_5c;  // +0x5c
    uint8_t pad_05e[0x6];
    float f_64;  // +0x64
    uint8_t pad_068[0x18];
    Vec4 v_80;  // +0x80
    uint8_t pad_090[0x30];
    uint32_t f_c0;  // +0xc0
    uint8_t pad_0c4[0x4];
    float f_c8;  // +0xc8
    float f_cc;  // +0xcc
    uint8_t pad_0d0[0x10];
    float f_e0;  // +0xe0
    float f_e4;  // +0xe4
    uint8_t pad_0e8[0x8];
    float f_f0;  // +0xf0
    uint8_t pad_0f4[0xc];
    Vec4 v_100;  // +0x100
    uint8_t pad_110[0x10];
    Vec4 v_120;  // +0x120
    float f_130;  // +0x130
    float f_134;  // +0x134
    float f_138;  // +0x138
    uint32_t f_13c;  // +0x13c
    float f_140;  // +0x140
    uint8_t pad_144[0xc];
    uint32_t f_150;  // +0x150
    float f_154;  // +0x154
    uint32_t f_158;  // +0x158
    uint32_t f_15c;  // +0x15c
    uint32_t f_160;  // +0x160
    uint8_t pad_164[0x11c];
};
static_assert(sizeof(CameraPathWork) == 0x280);
static_assert(offsetof(CameraPathWork, v_00) == 0x0);
static_assert(offsetof(CameraPathWork, f_10) == 0x10);
static_assert(offsetof(CameraPathWork, f_14) == 0x14);
static_assert(offsetof(CameraPathWork, f_18) == 0x18);
static_assert(offsetof(CameraPathWork, f_1c) == 0x1c);
static_assert(offsetof(CameraPathWork, f_20) == 0x20);
static_assert(offsetof(CameraPathWork, f_24) == 0x24);
static_assert(offsetof(CameraPathWork, v_30) == 0x30);
static_assert(offsetof(CameraPathWork, f_50) == 0x50);
static_assert(offsetof(CameraPathWork, f_54) == 0x54);
static_assert(offsetof(CameraPathWork, f_58) == 0x58);
static_assert(offsetof(CameraPathWork, f_5c) == 0x5c);
static_assert(offsetof(CameraPathWork, f_64) == 0x64);
static_assert(offsetof(CameraPathWork, v_80) == 0x80);
static_assert(offsetof(CameraPathWork, f_c0) == 0xc0);
static_assert(offsetof(CameraPathWork, f_c8) == 0xc8);
static_assert(offsetof(CameraPathWork, f_cc) == 0xcc);
static_assert(offsetof(CameraPathWork, f_e0) == 0xe0);
static_assert(offsetof(CameraPathWork, f_e4) == 0xe4);
static_assert(offsetof(CameraPathWork, f_f0) == 0xf0);
static_assert(offsetof(CameraPathWork, v_100) == 0x100);
static_assert(offsetof(CameraPathWork, v_120) == 0x120);
static_assert(offsetof(CameraPathWork, f_130) == 0x130);
static_assert(offsetof(CameraPathWork, f_134) == 0x134);
static_assert(offsetof(CameraPathWork, f_138) == 0x138);
static_assert(offsetof(CameraPathWork, f_13c) == 0x13c);
static_assert(offsetof(CameraPathWork, f_140) == 0x140);
static_assert(offsetof(CameraPathWork, f_150) == 0x150);
static_assert(offsetof(CameraPathWork, f_154) == 0x154);
static_assert(offsetof(CameraPathWork, f_158) == 0x158);
static_assert(offsetof(CameraPathWork, f_15c) == 0x15c);
static_assert(offsetof(CameraPathWork, f_160) == 0x160);

// Camera type 19's (a scripted fly-through) work block: two springs, the path's leg, the paths' lengths, the phase and its timer, the field of view along the path.
struct CameraFlyWork {
    float spring_rate;  // +0x0 two springs +0 / +0x20 (rate, damping, a vector)
    float spring_damping;  // +0x4 two springs +0 / +0x20 (rate, damping, a vector)
    uint8_t pad_008[0x8];
    Vec4 spring_vector;  // +0x10 two springs +0 / +0x20 (rate, damping, a vector)
    float spring_2_rate;  // +0x20 two springs +0 / +0x20 (rate, damping, a vector)
    float spring_2_damping;  // +0x24 two springs +0 / +0x20 (rate, damping, a vector)
    uint8_t pad_028[0x8];
    Vec4 spring_2_vector;  // +0x30 two springs +0 / +0x20 (rate, damping, a vector)
    int32_t leg;  // +0x40 the path's leg +0x40
    float leg_fraction;  // +0x44 and its fraction +0x44
    float path_length;  // +0x48 the two paths' lengths +0x48 / +0x4c
    float look_path_length;  // +0x4c the two paths' lengths +0x48 / +0x4c
    float distance;  // +0x50 the distance flown +0x50
    int16_t phase;  // +0x54 the phase +0x54 (0 fading in, 1 flying, 2 fading out, 3 done)
    int16_t timer;  // +0x56 the timer +0x56
    int16_t fov_points[8];  // +0x58 the field of view's eight path points +0x58 (halves, -1 none)
    float fov_angles[8];  // +0x68 with their angles +0x68
    float start_fov;  // +0x88 the starting field of view +0x88
    uint8_t pad_08c[0x1f4];
};
static_assert(sizeof(CameraFlyWork) == 0x280);
static_assert(offsetof(CameraFlyWork, spring_rate) == 0x0);
static_assert(offsetof(CameraFlyWork, spring_damping) == 0x4);
static_assert(offsetof(CameraFlyWork, spring_vector) == 0x10);
static_assert(offsetof(CameraFlyWork, spring_2_rate) == 0x20);
static_assert(offsetof(CameraFlyWork, spring_2_damping) == 0x24);
static_assert(offsetof(CameraFlyWork, spring_2_vector) == 0x30);
static_assert(offsetof(CameraFlyWork, leg) == 0x40);
static_assert(offsetof(CameraFlyWork, leg_fraction) == 0x44);
static_assert(offsetof(CameraFlyWork, path_length) == 0x48);
static_assert(offsetof(CameraFlyWork, look_path_length) == 0x4c);
static_assert(offsetof(CameraFlyWork, distance) == 0x50);
static_assert(offsetof(CameraFlyWork, phase) == 0x54);
static_assert(offsetof(CameraFlyWork, timer) == 0x56);
static_assert(offsetof(CameraFlyWork, fov_points) == 0x58);
static_assert(offsetof(CameraFlyWork, fov_angles) == 0x68);
static_assert(offsetof(CameraFlyWork, start_fov) == 0x88);

// Oltanis' camera type 20's (a scripted fly-along) work block: described as type 19's (the same offsets and roles); a layout of its own.
struct CameraFlyAlongWork {
    float spring_rate;  // +0x0 two springs +0 / +0x20 (rate, damping, a vector)
    float spring_damping;  // +0x4 two springs +0 / +0x20 (rate, damping, a vector)
    uint8_t pad_008[0x8];
    Vec4 spring_vector;  // +0x10 two springs +0 / +0x20 (rate, damping, a vector)
    float spring_2_rate;  // +0x20 two springs +0 / +0x20 (rate, damping, a vector)
    float spring_2_damping;  // +0x24 two springs +0 / +0x20 (rate, damping, a vector)
    uint8_t pad_028[0x8];
    Vec4 spring_2_vector;  // +0x30 two springs +0 / +0x20 (rate, damping, a vector)
    int32_t leg;  // +0x40 the path's leg +0x40
    float leg_fraction;  // +0x44 and its fraction +0x44
    float path_length;  // +0x48 the two paths' lengths +0x48 / +0x4c
    float look_path_length;  // +0x4c the two paths' lengths +0x48 / +0x4c
    float distance;  // +0x50 the distance flown +0x50
    int16_t phase;  // +0x54 the phase +0x54 (0 fading in, 1 flying, 2 fading out, 3 done)
    int16_t timer;  // +0x56 the timer +0x56
    int16_t fov_points[8];  // +0x58 the field of view's eight path points +0x58 (halves, -1 none)
    float fov_angles[8];  // +0x68 with their angles +0x68
    float start_fov;  // +0x88 the starting field of view +0x88
    uint8_t pad_08c[0x1f4];
};
static_assert(sizeof(CameraFlyAlongWork) == 0x280);
static_assert(offsetof(CameraFlyAlongWork, spring_rate) == 0x0);
static_assert(offsetof(CameraFlyAlongWork, spring_damping) == 0x4);
static_assert(offsetof(CameraFlyAlongWork, spring_vector) == 0x10);
static_assert(offsetof(CameraFlyAlongWork, spring_2_rate) == 0x20);
static_assert(offsetof(CameraFlyAlongWork, spring_2_damping) == 0x24);
static_assert(offsetof(CameraFlyAlongWork, spring_2_vector) == 0x30);
static_assert(offsetof(CameraFlyAlongWork, leg) == 0x40);
static_assert(offsetof(CameraFlyAlongWork, leg_fraction) == 0x44);
static_assert(offsetof(CameraFlyAlongWork, path_length) == 0x48);
static_assert(offsetof(CameraFlyAlongWork, look_path_length) == 0x4c);
static_assert(offsetof(CameraFlyAlongWork, distance) == 0x50);
static_assert(offsetof(CameraFlyAlongWork, phase) == 0x54);
static_assert(offsetof(CameraFlyAlongWork, timer) == 0x56);
static_assert(offsetof(CameraFlyAlongWork, fov_points) == 0x58);
static_assert(offsetof(CameraFlyAlongWork, fov_angles) == 0x68);
static_assert(offsetof(CameraFlyAlongWork, start_fov) == 0x88);

// Oltanis' camera type 21's (the hero followed along a rail) work block: five springs, the frame counter, the keyframe record, the yaw targets and their ease.
struct CameraRailWork {
    uint8_t pad_000[0x60];
    float spring_values[5];  // +0x60 the five springs' values +0x60 .. +0x70
    float spring_velocities[5];  // +0x74 and their velocities +0x74 .. +0x84
    uint32_t frames;  // +0x88 the frame counter +0x88
    int32_t record;  // +0x8c the record +0x8c
    float last_yaw_targets[2];  // +0x90 the last yaw targets +0x90 / +0x94
    float ease;  // +0x98 and the ease +0x98
    uint8_t pad_09c[0x1e4];
};
static_assert(sizeof(CameraRailWork) == 0x280);
static_assert(offsetof(CameraRailWork, spring_values) == 0x60);
static_assert(offsetof(CameraRailWork, spring_velocities) == 0x74);
static_assert(offsetof(CameraRailWork, frames) == 0x88);
static_assert(offsetof(CameraRailWork, record) == 0x8c);
static_assert(offsetof(CameraRailWork, last_yaw_targets) == 0x90);
static_assert(offsetof(CameraRailWork, ease) == 0x98);

// Camera type 1's (a fixed camera that turns to the hero: Kerwan's and Eudora's) work block: the turn's spring and the look height.
struct CameraFixedWork {
    uint8_t pad_000[0x4];
    float f_04;  // +0x4
    float f_08;  // +0x8
    float f_0c;  // +0xc
    uint8_t pad_010[0x40];
    uint32_t f_50;  // +0x50
    uint8_t pad_054[0x8];
    float look_height;  // +0x5c the look height from the data (+0x18); cam_type1_update: his position + the look height
    uint8_t pad_060[0x20];
    uint32_t f_80;  // +0x80
    uint8_t pad_084[0x1fc];
};
static_assert(sizeof(CameraFixedWork) == 0x280);
static_assert(offsetof(CameraFixedWork, f_04) == 0x4);
static_assert(offsetof(CameraFixedWork, f_08) == 0x8);
static_assert(offsetof(CameraFixedWork, f_0c) == 0xc);
static_assert(offsetof(CameraFixedWork, f_50) == 0x50);
static_assert(offsetof(CameraFixedWork, look_height) == 0x5c);
static_assert(offsetof(CameraFixedWork, f_80) == 0x80);

// Kerwan's camera type 14's work block.
struct CameraType14Work {
    Vec4 v_00;  // +0x0
    Vec4 v_10;  // +0x10
    float f_20;  // +0x20
    float f_24;  // +0x24
    float f_28;  // +0x28
    uint8_t pad_02c[0x4];
    uint32_t f_30;  // +0x30
    uint8_t pad_034[0x7c];
    Vec4 v_b0;  // +0xb0
    uint32_t f_c0;  // +0xc0
    float f_c4;  // +0xc4
    uint8_t pad_0c8[0x8];
    float f_d0;  // +0xd0
    uint8_t pad_0d4[0x4];
    float f_d8;  // +0xd8
    uint8_t pad_0dc[0x4];
    float f_e0;  // +0xe0
    uint8_t pad_0e4[0xc];
    Vec4 v_f0;  // +0xf0
    Vec4 v_100;  // +0x100
    uint32_t f_110;  // +0x110
    uint32_t f_114;  // +0x114
    uint32_t f_118;  // +0x118
    uint32_t f_11c;  // +0x11c
    uint32_t f_120;  // +0x120
    float f_124;  // +0x124
    uint8_t pad_128[0x158];
};
static_assert(sizeof(CameraType14Work) == 0x280);
static_assert(offsetof(CameraType14Work, v_00) == 0x0);
static_assert(offsetof(CameraType14Work, v_10) == 0x10);
static_assert(offsetof(CameraType14Work, f_20) == 0x20);
static_assert(offsetof(CameraType14Work, f_24) == 0x24);
static_assert(offsetof(CameraType14Work, f_28) == 0x28);
static_assert(offsetof(CameraType14Work, f_30) == 0x30);
static_assert(offsetof(CameraType14Work, v_b0) == 0xb0);
static_assert(offsetof(CameraType14Work, f_c0) == 0xc0);
static_assert(offsetof(CameraType14Work, f_c4) == 0xc4);
static_assert(offsetof(CameraType14Work, f_d0) == 0xd0);
static_assert(offsetof(CameraType14Work, f_d8) == 0xd8);
static_assert(offsetof(CameraType14Work, f_e0) == 0xe0);
static_assert(offsetof(CameraType14Work, v_f0) == 0xf0);
static_assert(offsetof(CameraType14Work, v_100) == 0x100);
static_assert(offsetof(CameraType14Work, f_110) == 0x110);
static_assert(offsetof(CameraType14Work, f_114) == 0x114);
static_assert(offsetof(CameraType14Work, f_118) == 0x118);
static_assert(offsetof(CameraType14Work, f_11c) == 0x11c);
static_assert(offsetof(CameraType14Work, f_120) == 0x120);
static_assert(offsetof(CameraType14Work, f_124) == 0x124);

// The fixed words, 0x166c80 .. 0x16714f: the view matrices, the view (position, angles, shake), the active and previous camera, the work values after them.
struct CameraGlobals {
    Mat4 view_matrices[5];  // +0x0 the view matrices 0x166c80, 0x166cc0, 0x166d80 (the drawing passes read them)
    Vec4 position;  // +0x140 the view the renderer reads: position 0x166dc0
    Vec4 angles;  // +0x150 Euler angles 0x166dd0 (0x166dd8 the heading: advanced.cpp CAMERA_YAW)
    Vec4 shake;  // +0x160 the shake 0x166de0..
    float f_166df0;  // +0x170
    uint8_t pad_174[0x4];
    uint32_t f_166df8;  // +0x178
    uint8_t pad_17c[0x4];
    uint32_t active;  // +0x180 the active camera *(0x166e00)
    uint32_t previous;  // +0x184 the previous one *(0x166e04)
    uint8_t pad_188[0x8];
    Vec4 hero_smoothed;  // +0x190 the smoothed hero position 0x166e10
    float f_166e20;  // +0x1a0
    uint8_t pad_1a4[0xc];
    Vec4 axis;  // +0x1b0 axis 0x166e30
    Vec4 facing;  // +0x1c0 0.2 along the facing 0x166e40
    Vec4 v_166e50;  // +0x1d0
    Vec4 v_166e60;  // +0x1e0
    Vec4 v_166e70;  // +0x1f0
    Vec4 v_166e80;  // +0x200
    Vec4 v_166e90;  // +0x210
    Vec4 v_166ea0;  // +0x220
    float f_166eb0;  // +0x230
    float f_166eb4;  // +0x234
    float f_166eb8;  // +0x238
    float hero_headings[5];  // +0x23c the hero's heading over the last five frames (shifted down each frame, the newest at the end)
    uint32_t f_166ed0;  // +0x250
    int32_t f_166ed4;  // +0x254
    float f_166ed8;  // +0x258
    uint32_t f_166edc;  // +0x25c
    int32_t f_166ee0;  // +0x260
    uint32_t hero_platform;  // +0x264 the platform the hero stands on 0x166ee4
    float f_166ee8;  // +0x268
    uint32_t f_166eec;  // +0x26c
    int16_t transition_mode;  // +0x270 transition: mode (s16), +2 state, +3 kind
    uint8_t transition_state;  // +0x272 transition +2 state
    uint8_t transition_kind;  // +0x273 transition +3 kind
    uint8_t pad_274[0xc];
    uint32_t f_166f00;  // +0x280
    float f_166f04;  // +0x284
    float f_166f08;  // +0x288
    uint32_t f_166f0c;  // +0x28c
    float f_166f10;  // +0x290
    float f_166f14;  // +0x294
    uint8_t pad_298[0x8];
    Vec4 v_166f20;  // +0x2a0
    Vec4 v_166f30;  // +0x2b0
    Vec4 v_166f40;  // +0x2c0
    Vec4 v_166f50;  // +0x2d0
    float f_166f60;  // +0x2e0
    uint8_t pad_2e4[0x8];
    uint32_t f_166f6c;  // +0x2ec
    float f_166f70;  // +0x2f0
    int32_t f_166f74;  // +0x2f4
    uint8_t pad_2f8[0x8];
    Vec4 v_166f80;  // +0x300
    Vec4 v_166f90;  // +0x310
    Vec4 v_166fa0;  // +0x320
    Vec4 v_166fb0;  // +0x330
    Vec4 v_166fc0;  // +0x340
    Mat4 rows;  // +0x350 rows 0x166fd0..0x167000
    uint32_t follow_hook;  // +0x390 the follow-camera hook 0x167010
    int32_t underwater;  // +0x394 the hero under water 0x167014 (the view under the water's surface: the sound muffled, the fog's and the screen's water colours)
    int32_t frames;  // +0x398 the frame f%u 0x167018; camera_switch clears it
    uint8_t pad_39c[0x134];
};
static_assert(sizeof(CameraGlobals) == 0x4d0);
static_assert(offsetof(CameraGlobals, view_matrices) == 0x0);
static_assert(offsetof(CameraGlobals, position) == 0x140);
static_assert(offsetof(CameraGlobals, angles) == 0x150);
static_assert(offsetof(CameraGlobals, shake) == 0x160);
static_assert(offsetof(CameraGlobals, f_166df0) == 0x170);
static_assert(offsetof(CameraGlobals, f_166df8) == 0x178);
static_assert(offsetof(CameraGlobals, active) == 0x180);
static_assert(offsetof(CameraGlobals, previous) == 0x184);
static_assert(offsetof(CameraGlobals, hero_smoothed) == 0x190);
static_assert(offsetof(CameraGlobals, f_166e20) == 0x1a0);
static_assert(offsetof(CameraGlobals, axis) == 0x1b0);
static_assert(offsetof(CameraGlobals, facing) == 0x1c0);
static_assert(offsetof(CameraGlobals, v_166e50) == 0x1d0);
static_assert(offsetof(CameraGlobals, v_166e60) == 0x1e0);
static_assert(offsetof(CameraGlobals, v_166e70) == 0x1f0);
static_assert(offsetof(CameraGlobals, v_166e80) == 0x200);
static_assert(offsetof(CameraGlobals, v_166e90) == 0x210);
static_assert(offsetof(CameraGlobals, v_166ea0) == 0x220);
static_assert(offsetof(CameraGlobals, f_166eb0) == 0x230);
static_assert(offsetof(CameraGlobals, f_166eb4) == 0x234);
static_assert(offsetof(CameraGlobals, f_166eb8) == 0x238);
static_assert(offsetof(CameraGlobals, hero_headings) == 0x23c);
static_assert(offsetof(CameraGlobals, f_166ed0) == 0x250);
static_assert(offsetof(CameraGlobals, f_166ed4) == 0x254);
static_assert(offsetof(CameraGlobals, f_166ed8) == 0x258);
static_assert(offsetof(CameraGlobals, f_166edc) == 0x25c);
static_assert(offsetof(CameraGlobals, f_166ee0) == 0x260);
static_assert(offsetof(CameraGlobals, hero_platform) == 0x264);
static_assert(offsetof(CameraGlobals, f_166ee8) == 0x268);
static_assert(offsetof(CameraGlobals, f_166eec) == 0x26c);
static_assert(offsetof(CameraGlobals, transition_mode) == 0x270);
static_assert(offsetof(CameraGlobals, transition_state) == 0x272);
static_assert(offsetof(CameraGlobals, transition_kind) == 0x273);
static_assert(offsetof(CameraGlobals, f_166f00) == 0x280);
static_assert(offsetof(CameraGlobals, f_166f04) == 0x284);
static_assert(offsetof(CameraGlobals, f_166f08) == 0x288);
static_assert(offsetof(CameraGlobals, f_166f0c) == 0x28c);
static_assert(offsetof(CameraGlobals, f_166f10) == 0x290);
static_assert(offsetof(CameraGlobals, f_166f14) == 0x294);
static_assert(offsetof(CameraGlobals, v_166f20) == 0x2a0);
static_assert(offsetof(CameraGlobals, v_166f30) == 0x2b0);
static_assert(offsetof(CameraGlobals, v_166f40) == 0x2c0);
static_assert(offsetof(CameraGlobals, v_166f50) == 0x2d0);
static_assert(offsetof(CameraGlobals, f_166f60) == 0x2e0);
static_assert(offsetof(CameraGlobals, f_166f6c) == 0x2ec);
static_assert(offsetof(CameraGlobals, f_166f70) == 0x2f0);
static_assert(offsetof(CameraGlobals, f_166f74) == 0x2f4);
static_assert(offsetof(CameraGlobals, v_166f80) == 0x300);
static_assert(offsetof(CameraGlobals, v_166f90) == 0x310);
static_assert(offsetof(CameraGlobals, v_166fa0) == 0x320);
static_assert(offsetof(CameraGlobals, v_166fb0) == 0x330);
static_assert(offsetof(CameraGlobals, v_166fc0) == 0x340);
static_assert(offsetof(CameraGlobals, rows) == 0x350);
static_assert(offsetof(CameraGlobals, follow_hook) == 0x390);
static_assert(offsetof(CameraGlobals, underwater) == 0x394);
static_assert(offsetof(CameraGlobals, frames) == 0x398);

// The view's implementation: the fields live in EE memory (RAC1_CAMERAS=ee, the default), or the words of the blocks
// kStored names in a host object (native: cameras_state.h), each access to them then through cameras_state_at() and each
// EE address handed out through cameras_state_lend().
// orig: (host) RAC1_CAMERAS=native (cameras_state.cpp)
extern bool g_cameras_native;
// orig: (host) native: the host bytes of `n` bytes at `off` in the block whose Veldin address is `base`: the object's, or
// the EE memory's for a word not owned or lent now (cameras_state.h)
uint8_t* cameras_state_at(uint32_t base, uint32_t off, uint32_t n);
// orig: (host) native: the EE address of `n` bytes at `off` in the block `base`, the owned words among them lent to EE
// memory until the game frame ends (cameras_state.h)
uint32_t cameras_state_lend(uint32_t base, uint32_t off, uint32_t n);

namespace cam_detail {
// the blocks (Veldin's address B of a view's fields) whose words the native storage may own: the cameras' live flags,
// the view's position, angles and shake (0x166dc0), the fixed words from 0x166e00 (those stored<B>() names), the per-frame copy of the active camera's record (0x168f50;
// its +0x70 is also the word 0x168fc0) and of its work block (0x169610)
template <uint32_t B>
inline constexpr bool kStored =
    B == 0x169890u || B == 0x166dc0u || B == 0x166e00u || B == 0x168f50u || B == 0x168fc0u || B == 0x169610u;
// the field at `off` of block B lives in the host object's storage now (native, a block kStored names)
template <uint32_t B>
[[gnu::always_inline]] inline bool native() {
    if constexpr (kStored<B>) return __builtin_expect(g_cameras_native, false);
    else return false;
}
// some of the `n` bytes at `off` of block B lie in the words the native storage may own: every live flag, every word of
// the per-frame copies (the record's 0xa0 bytes, the work block's 0x280); the view's 0x40 bytes from 0x166dc0; the fixed words from 0x166e00 up to 0x167020
// (`rows` and the words after it among them)
template <uint32_t B>
[[gnu::always_inline]] constexpr bool stored(uint32_t off, [[maybe_unused]] uint32_t n) {
    if constexpr (B == 0x169890u || B == 0x168fc0u) return true;
    else if constexpr (B == 0x168f50u) return off < 0xa0;
    else if constexpr (B == 0x169610u) return off < 0x280;
    else if constexpr (B == 0x166dc0u) return off < 0x40;
    else if constexpr (B == 0x166e00u)
        return off < 0x220;
    else return false;
}
// the `n` bytes at `off` of block B go through the host object's storage now (native, words stored() names among them)
template <uint32_t B>
[[gnu::always_inline]] inline bool native(uint32_t off, uint32_t n) {
    if constexpr (kStored<B>) return __builtin_expect(g_cameras_native, false) && stored<B>(off, n);
    else return false;
}
// the EE address of the field at `off`: B 0, `off` is the address; else Veldin's address B translated, plus `off`
template <uint32_t B>
[[gnu::always_inline]] inline uint32_t key(uint32_t off) {
    if constexpr (B == 0) return off;
    else return ov_site<B>() + off;
}
// (host) a field at `off` of block B about to be reached: the camera records and the work blocks (also by their EE address, B 0) are a part a
// player's context may have elsewhere during the moby pass, and so is what the active and the previous camera's pointers name (player_parts.h)
template <uint32_t B>
[[gnu::always_inline]] inline void in_place([[maybe_unused]] uint32_t off) {
    if constexpr (B == 0 || B == 0x167150u || B == 0x169110u || B == 0x169390u) player_parts_need(kPartCameras);
    else if constexpr (B == 0x166e00u) player_parts_need(off < 8 ? kPartCameras | kPartCameraWords : kPartCameraWords);
}
// ... and its address, to read or write there
template <uint32_t B>
[[gnu::always_inline]] inline uint32_t at(uint32_t off) {
    in_place<B>(off);
    return key<B>(off);
}
template <typename T>
using Stored = std::conditional_t<std::is_same_v<T, float>, float, std::conditional_t<sizeof(T) == 8, uint64_t, uint32_t>>;
// A read of the field at EE address `a` as T, through the EE accessor the original uses for T.
template <typename T>
[[gnu::always_inline]] inline T load(uint32_t a) {
    if constexpr (std::is_same_v<T, float>) return lwc1(a);
    else if constexpr (std::is_same_v<T, int32_t>) return lw(a);
    else if constexpr (std::is_same_v<T, uint32_t>) return lwu(a);
    else if constexpr (std::is_same_v<T, int16_t>) return lh(a);
    else if constexpr (std::is_same_v<T, uint16_t>) return lhu(a);
    else if constexpr (std::is_same_v<T, uint8_t>) return lbu(a);
    else if constexpr (std::is_same_v<T, uint64_t>) return ld(a);
    else static_assert(sizeof(T) == 0, "no EE load for this type");
}
// A write of the field at EE address `a` (T its type): a float through swc1, an integer through sw / sh / sb / sd by its
// size, the value given as those take it.
template <typename T>
[[gnu::always_inline]] inline void store(uint32_t a, Stored<T> v) {
    if constexpr (std::is_same_v<T, float>) swc1(a, v);
    else if constexpr (sizeof(T) == 4) sw(a, v);
    else if constexpr (sizeof(T) == 2) sh(a, v);
    else if constexpr (sizeof(T) == 1) sb(a, v);
    else sd(a, v);
}
// A read of the field at `off` of block B as T (load's; native: from cameras_state_at's bytes).
template <typename T, uint32_t B>
[[gnu::always_inline]] inline T read(uint32_t off) {
    in_place<B>(off);
    if (native<B>(off, sizeof(T))) {
        T v;
        std::memcpy(&v, cameras_state_at(B, off, sizeof(T)), sizeof(T));
        return v;
    }
    return load<T>(at<B>(off));
}
// A write of the field at `off` of block B (store's; native: its bytes as T into cameras_state_at's).
template <typename T, uint32_t B>
[[gnu::always_inline]] inline void write(uint32_t off, Stored<T> v) {
    in_place<B>(off);
    if (native<B>(off, sizeof(T))) {
        const T t = static_cast<T>(v);
        std::memcpy(cameras_state_at(B, off, sizeof(T)), &t, sizeof(T));
        return;
    }
    store<T>(at<B>(off), v);
}
// The EE address of `n` bytes at `off` of block B, for a callee that takes one (native: lent first).
template <uint32_t B>
[[gnu::always_inline]] inline uint32_t addr(uint32_t off, uint32_t n) {
    in_place<B>(off);
    if (native<B>(off, n)) return cameras_state_lend(B, off, n);
    return at<B>(off);
}
// The host bytes of `n` bytes at `off` of block B (V() / M()'s in EE memory; native: cameras_state_at's).
template <uint32_t B>
[[gnu::always_inline]] inline uint8_t* host(uint32_t off, uint32_t n) {
    in_place<B>(off);
    if (native<B>(off, n)) return cameras_state_at(B, off, n);
    return static_cast<uint8_t*>(ee_ram_ptr(at<B>(off)));
}
}  // namespace cam_detail

// A scalar field of type T.
template <typename T, uint32_t B>
class CamScalar {
public:
    using Stored = cam_detail::Stored<T>;
    [[gnu::always_inline]] constexpr explicit CamScalar(uint32_t off) : off_(off) {}
    CamScalar(const CamScalar&) = delete;
    CamScalar(CamScalar&&) = delete;
    // the value, read now
    [[gnu::always_inline]] operator T() const { return cam_detail::read<T, B>(off_); }
    // the same bytes read as U (the original's other load of the field)
    template <typename U>
    [[gnu::always_inline]] U as() const {
        static_assert(sizeof(U) == sizeof(T));
        return cam_detail::read<U, B>(off_);
    }
    // the field written
    [[gnu::always_inline]] const CamScalar& operator=(Stored v) const {
        cam_detail::write<T, B>(off_, v);
        return *this;
    }
    // another field's value written into this one (read first, then written)
    [[gnu::always_inline]] const CamScalar& operator=(const CamScalar& o) const { return *this = static_cast<Stored>(static_cast<T>(o)); }
    // v's bytes written as U (the original's other store of the field)
    template <typename U, typename W>
    [[gnu::always_inline]] void set_as(W v) const {
        static_assert(sizeof(U) == sizeof(T));
        cam_detail::write<U, B>(off_, v);
    }
    // the field's EE address, for a callee that takes one (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, sizeof(T)); }
    // the EE address of `n` bytes from the field on, for a callee that reads or writes a block from it (native: the owned
    // words among them lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr(uint32_t n) const { return cam_detail::addr<B>(off_, n); }
    // the field as a host reference, for a callee that takes one: the EE memory's bytes (ee), the object's (native)
#if defined(__WIIU__)
    [[gnu::always_inline]] T& ref() const {
        // (in EE memory, a byte or a halfword at its swizzled place on a big-endian host, ee_ref; the same address elsewhere)
        if constexpr (sizeof(T) < 4)
            if (!cam_detail::native<B>(off_, sizeof(T))) return ee_ref<T>(cam_detail::at<B>(off_));
        return *reinterpret_cast<T*>(cam_detail::host<B>(off_, sizeof(T)));
    }
#else
    [[gnu::always_inline]] T& ref() const { return *reinterpret_cast<T*>(cam_detail::host<B>(off_, sizeof(T))); }
#endif
    // the host bytes of `n` bytes from the field on, for a callee that reads or writes a block from it in place of its EE
    // address: the EE memory's bytes (ee), the object's (native; no EE address handed out)
    [[gnu::always_inline]] uint8_t* bytes(uint32_t n) const { return cam_detail::host<B>(off_, n); }
    // a 4-byte field as a float cell (ovl_common.h), for a callee that reads and writes it as an EE word: the field's EE
    // address (ee), the object's bytes (native)
    [[gnu::always_inline]] F32Cell cell() const {
        static_assert(sizeof(T) == 4);
        if (cam_detail::native<B>(off_, 4)) return F32Cell::host(cameras_state_at(B, off_, 4));
        return F32Cell::ee(cam_detail::at<B>(off_));
    }

private:
    uint32_t off_;
};

// A vector field: its lanes are float fields, ref() its host reference.
template <uint32_t B>
class CamVec4 {
public:
    [[gnu::always_inline]] constexpr explicit CamVec4(uint32_t off) : x(off), y(off + 4), z(off + 8), w(off + 12), off_(off) {}
    CamVec4(const CamVec4&) = delete;
    CamVec4(CamVec4&&) = delete;
    CamScalar<float, B> x, y, z, w;
    // the vector's host reference (V()), valid for the expression or call that uses it
    [[gnu::always_inline]] Vec4& ref() const {
        if (cam_detail::native<B>(off_, 16)) return *reinterpret_cast<Vec4*>(cameras_state_at(B, off_, sizeof(Vec4)));
        return V(cam_detail::at<B>(off_));
    }
    // the 16 bytes at EE `src` copied in (lq_sq)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 16)) {
            std::memcpy(cameras_state_at(B, off_, 16), ee_ram_ptr(src & ~15u), 16);
            return;
        }
        lq_sq(cam_detail::at<B>(off_), src);
    }
    // another vector field's 16 bytes copied in (lq_sq: the EE addresses of both in ee; native: the bytes where each
    // lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CamVec4<B2>& src) const {
        if (cam_detail::native<B>(off_, 16) || cam_detail::native<B2>(src.off_, 16)) {
            std::memmove(cam_detail::host<B>(off_, 16), cam_detail::host<B2>(src.off_, 16), 16);
            return;
        }
        lq_sq(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_));
    }
    // a vector's 16 bytes written at once (sq_v: lq_sq's 16-byte write), for a value read at once elsewhere (another
    // view's value())
    [[gnu::always_inline]] void set(const Vec4& v) const {
        if (cam_detail::native<B>(off_, 16)) {
            std::memcpy(cameras_state_at(B, off_, 16), &v, 16);
            return;
        }
        sq_v(cam_detail::at<B>(off_), v);
    }
    // the vector's 16 bytes copied to EE `dst & ~15` (lq_sq)
    [[gnu::always_inline]] void copy_to_ee(uint32_t dst) const {
        if (cam_detail::native<B>(off_, 16)) {
            std::memcpy(ee_ram_ptr(dst & ~15u), cameras_state_at(B, off_, 16), 16);
            return;
        }
        lq_sq(dst, cam_detail::at<B>(off_));
    }
    // the vector's 16 bytes read at once (lq_v), for a callee that takes the vector as a value
    [[gnu::always_inline]] Vec4 value() const {
        if (cam_detail::native<B>(off_, 16)) {
            Vec4 v;
            std::memcpy(&v, cameras_state_at(B, off_, 16), 16);
            return v;
        }
        return lq_v(cam_detail::at<B>(off_));
    }
    // lanes `lane` and `lane + 1` written as one doubleword (sd: the original's 64-bit store of both)
    [[gnu::always_inline]] void set_dword(uint32_t lane, uint64_t v) const {
        if (cam_detail::native<B>(off_ + lane * 4, 8)) {
            std::memcpy(cameras_state_at(B, off_ + lane * 4, 8), &v, 8);
            return;
        }
        sd(cam_detail::at<B>(off_ + lane * 4), v);
    }
    // the vector's EE address, for a callee that takes one (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 16); }

private:
    template <uint32_t>
    friend class CamVec4;
    uint32_t off_;
};

// A matrix field: its rows are vector fields, ref() its host reference.
template <uint32_t B>
class CamMat4 {
public:
    [[gnu::always_inline]] constexpr explicit CamMat4(uint32_t off) : r0(off), r1(off + 0x10), r2(off + 0x20), r3(off + 0x30), off_(off) {}
    CamMat4(const CamMat4&) = delete;
    CamMat4(CamMat4&&) = delete;
    CamVec4<B> r0, r1, r2, r3;
    // row i, i at run time (no bounds check, as the original's: past r3 it is the next matrix's row)
    [[gnu::always_inline]] CamVec4<B> row(uint32_t i) const { return CamVec4<B>(off_ + i * 0x10); }
    // the matrix's host reference (M()), valid for the expression or call that uses it
    [[gnu::always_inline]] Mat4& ref() const {
        if (cam_detail::native<B>(off_, 64)) return *reinterpret_cast<Mat4*>(cameras_state_at(B, off_, sizeof(Mat4)));
        return M(cam_detail::at<B>(off_));
    }
    // the matrix's EE address, for a callee that takes one (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 64); }

private:
    uint32_t off_;
};

// An array of fields E, `kStride` bytes apart; [i] is element i (no bounds check, as the original's).
template <typename E, uint32_t kStride>
class CamArray {
public:
    [[gnu::always_inline]] constexpr explicit CamArray(uint32_t off) : off_(off) {}
    CamArray(const CamArray&) = delete;
    CamArray(CamArray&&) = delete;
    [[gnu::always_inline]] E operator[](uint32_t i) const { return E(off_ + i * kStride); }
    [[gnu::always_inline]] E operator[](int32_t i) const { return E(off_ + static_cast<uint32_t>(i) * kStride); }

private:
    uint32_t off_;
};


// One camera's fields (B 0: the record at an EE address; else its offset from Veldin's address B, translated).
template <uint32_t B>
class CameraView {
public:
    [[gnu::always_inline]] constexpr explicit CameraView(uint32_t off)
        : rows(off + 0x0),
          matrix(off + 0x0),
          position(off + 0x30),
          v_40(off + 0x40),
          f_50(off + 0x50),
          f_54(off + 0x54),
          f_58(off + 0x58),
          f_5c(off + 0x5c),
          f_60(off + 0x60),
          drawn_position(off + 0x64),
          work(off + 0x70),
          trigger(off + 0x74),
          blend_speed(off + 0x78),
          priority(off + 0x7c),
          switch_state(off + 0x7d),
          request(off + 0x7e),
          f_80(off + 0x80),
          f_82(off + 0x82),
          level_index(off + 0x84),
          type(off + 0x86),
          f_88(off + 0x88),
          f_89(off + 0x89),
          f_8a(off + 0x8a),
          type_row(off + 0x8c),
          active(off + 0x8e),
          off_(off) {}
    CameraView(const CameraView&) = delete;
    CameraView(CameraView&&) = delete;
    CamArray<CamVec4<B>, 16> rows;
    CamMat4<B> matrix;
    CamVec4<B> position;
    CamVec4<B> v_40;
    CamScalar<float, B> f_50;
    CamScalar<float, B> f_54;
    CamScalar<float, B> f_58;
    CamScalar<float, B> f_5c;
    CamScalar<float, B> f_60;
    CamArray<CamScalar<float, B>, 4> drawn_position;
    CamScalar<uint32_t, B> work;
    CamScalar<uint32_t, B> trigger;
    CamScalar<float, B> blend_speed;
    CamScalar<uint8_t, B> priority;
    CamScalar<uint8_t, B> switch_state;
    CamScalar<int16_t, B> request;
    CamScalar<int16_t, B> f_80;
    CamScalar<int16_t, B> f_82;
    CamScalar<int16_t, B> level_index;
    CamScalar<int16_t, B> type;
    CamScalar<uint8_t, B> f_88;
    CamScalar<uint8_t, B> f_89;
    CamScalar<int16_t, B> f_8a;
    CamScalar<int16_t, B> type_row;
    CamScalar<int16_t, B> active;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0xa0); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0xa0 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0xa0)) {
            std::memcpy(cam_detail::host<B>(off_, 0xa0), ee_ram_ptr(src), 0xa0);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0xa0);
    }
    // another block's 0xa0 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0xa0) || cam_detail::native<B2>(src.off_, 0xa0)) {
            std::memmove(cam_detail::host<B>(off_, 0xa0), cam_detail::host<B2>(src.off_, 0xa0), 0xa0);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0xa0);
    }

private:
    template <uint32_t>
    friend class CameraView;
    uint32_t off_;
};

// The follow camera's work block's fields.
template <uint32_t B>
class CameraFollowWorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraFollowWorkView(uint32_t off)
        : position(off + 0x0),
          mode(off + 0x10),
          f_12(off + 0x12),
          f_14(off + 0x14),
          f_16(off + 0x16),
          blend(off + 0x20),
          f_22(off + 0x22),
          f_24(off + 0x24),
          f_28(off + 0x28),
          f_2c(off + 0x2c),
          f_30(off + 0x30),
          f_34(off + 0x34),
          f_38(off + 0x38),
          target(off + 0x40),
          v_50(off + 0x50),
          v_60(off + 0x60),
          v_70(off + 0x70),
          v_80(off + 0x80),
          height_point(off + 0x90),
          v_a0(off + 0xa0),
          v_b0(off + 0xb0),
          v_c0(off + 0xc0),
          look_point(off + 0xd0),
          v_e0(off + 0xe0),
          height(off + 0xf0),
          look_height(off + 0xf4),
          look_height_rate(off + 0xf8),
          f_fc(off + 0xfc),
          hero_moby(off + 0x100),
          f_104(off + 0x104),
          f_105(off + 0x105),
          f_106(off + 0x106),
          f_108(off + 0x108),
          f_10c(off + 0x10c),
          f_110(off + 0x110),
          f_114(off + 0x114),
          flag_116(off + 0x116),
          f_117(off + 0x117),
          f_118(off + 0x118),
          f_11a(off + 0x11a),
          spring_rate(off + 0x11c),
          spring_rate_2(off + 0x120),
          f_124(off + 0x124),
          f_128(off + 0x128),
          offset(off + 0x130),
          offset_spring(off + 0x140),
          f_150(off + 0x150),
          f_154(off + 0x154),
          f_158(off + 0x158),
          distance(off + 0x15c),
          distance_up(off + 0x160),
          f_164(off + 0x164),
          f_168(off + 0x168),
          f_16c(off + 0x16c),
          f_16e(off + 0x16e),
          f_170(off + 0x170),
          f_174(off + 0x174),
          f_178(off + 0x178),
          f_17c(off + 0x17c),
          f_180(off + 0x180),
          f_184(off + 0x184),
          f_188(off + 0x188),
          spring(off + 0x190),
          f_194(off + 0x194),
          f_198(off + 0x198),
          f_19c(off + 0x19c),
          f_1a0(off + 0x1a0),
          f_1a4(off + 0x1a4),
          spring_2(off + 0x1a8),
          f_1ac(off + 0x1ac),
          f_1b0(off + 0x1b0),
          f_1b4(off + 0x1b4),
          flags(off + 0x1b8),
          turn_speed(off + 0x1bc),
          f_1c0(off + 0x1c0),
          scripted_yaw(off + 0x1c4),
          f_1c8(off + 0x1c8),
          scripted_pitch(off + 0x1cc),
          collision(off + 0x1d0),
          v_1e0(off + 0x1e0),
          v_1f0(off + 0x1f0),
          pull_in(off + 0x200),
          f_204(off + 0x204),
          f_206(off + 0x206),
          wall_side(off + 0x208),
          f_20a(off + 0x20a),
          f_20c(off + 0x20c),
          f_210(off + 0x210),
          f_214(off + 0x214),
          f_218(off + 0x218),
          f_21c(off + 0x21c),
          pitch_state(off + 0x220),
          f_224(off + 0x224),
          flag_226(off + 0x226),
          f_228(off + 0x228),
          f_22c(off + 0x22c),
          state(off + 0x230),
          previous_target(off + 0x240),
          v_250(off + 0x250),
          f_264(off + 0x264),
          f_268(off + 0x268),
          off_(off) {}
    CameraFollowWorkView(const CameraFollowWorkView&) = delete;
    CameraFollowWorkView(CameraFollowWorkView&&) = delete;
    CamVec4<B> position;
    CamScalar<int16_t, B> mode;
    CamScalar<int16_t, B> f_12;
    CamScalar<int16_t, B> f_14;
    CamScalar<int16_t, B> f_16;
    CamScalar<int16_t, B> blend;
    CamScalar<int16_t, B> f_22;
    CamScalar<float, B> f_24;
    CamScalar<float, B> f_28;
    CamScalar<float, B> f_2c;
    CamScalar<float, B> f_30;
    CamScalar<float, B> f_34;
    CamScalar<float, B> f_38;
    CamVec4<B> target;
    CamVec4<B> v_50;
    CamVec4<B> v_60;
    CamVec4<B> v_70;
    CamVec4<B> v_80;
    CamVec4<B> height_point;
    CamVec4<B> v_a0;
    CamVec4<B> v_b0;
    CamVec4<B> v_c0;
    CamVec4<B> look_point;
    CamVec4<B> v_e0;
    CamScalar<float, B> height;
    CamScalar<float, B> look_height;
    CamScalar<float, B> look_height_rate;
    CamScalar<uint32_t, B> f_fc;
    CamScalar<uint32_t, B> hero_moby;
    CamScalar<uint8_t, B> f_104;
    CamScalar<uint8_t, B> f_105;
    CamScalar<int16_t, B> f_106;
    CamScalar<float, B> f_108;
    CamScalar<float, B> f_10c;
    CamScalar<float, B> f_110;
    CamScalar<int16_t, B> f_114;
    CamScalar<uint8_t, B> flag_116;
    CamScalar<uint8_t, B> f_117;
    CamScalar<int16_t, B> f_118;
    CamScalar<int16_t, B> f_11a;
    CamScalar<float, B> spring_rate;
    CamScalar<float, B> spring_rate_2;
    CamScalar<float, B> f_124;
    CamScalar<float, B> f_128;
    CamVec4<B> offset;
    CamVec4<B> offset_spring;
    CamScalar<float, B> f_150;
    CamScalar<float, B> f_154;
    CamScalar<float, B> f_158;
    CamScalar<float, B> distance;
    CamScalar<float, B> distance_up;
    CamScalar<float, B> f_164;
    CamScalar<float, B> f_168;
    CamScalar<int16_t, B> f_16c;
    CamScalar<int16_t, B> f_16e;
    CamScalar<float, B> f_170;
    CamScalar<uint32_t, B> f_174;
    CamScalar<float, B> f_178;
    CamScalar<float, B> f_17c;
    CamScalar<uint32_t, B> f_180;
    CamScalar<float, B> f_184;
    CamScalar<float, B> f_188;
    CamScalar<uint32_t, B> spring;
    CamScalar<uint32_t, B> f_194;
    CamScalar<float, B> f_198;
    CamScalar<float, B> f_19c;
    CamScalar<float, B> f_1a0;
    CamScalar<float, B> f_1a4;
    CamScalar<float, B> spring_2;
    CamScalar<float, B> f_1ac;
    CamScalar<float, B> f_1b0;
    CamScalar<float, B> f_1b4;
    CamScalar<int32_t, B> flags;
    CamScalar<float, B> turn_speed;
    CamScalar<float, B> f_1c0;
    CamScalar<float, B> scripted_yaw;
    CamScalar<float, B> f_1c8;
    CamScalar<float, B> scripted_pitch;
    CamVec4<B> collision;
    CamVec4<B> v_1e0;
    CamVec4<B> v_1f0;
    CamScalar<float, B> pull_in;
    CamScalar<int16_t, B> f_204;
    CamScalar<int16_t, B> f_206;
    CamScalar<int16_t, B> wall_side;
    CamScalar<int16_t, B> f_20a;
    CamScalar<float, B> f_20c;
    CamScalar<float, B> f_210;
    CamScalar<float, B> f_214;
    CamScalar<uint32_t, B> f_218;
    CamScalar<int32_t, B> f_21c;
    CamScalar<int32_t, B> pitch_state;
    CamScalar<int16_t, B> f_224;
    CamScalar<int16_t, B> flag_226;
    CamScalar<float, B> f_228;
    CamScalar<float, B> f_22c;
    CamScalar<int32_t, B> state;
    CamVec4<B> previous_target;
    CamVec4<B> v_250;
    CamScalar<uint32_t, B> f_264;
    CamScalar<int16_t, B> f_268;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraFollowWorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraFollowWorkView;
    uint32_t off_;
};

// The look camera's work block's fields.
template <uint32_t B>
class CameraLookWorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraLookWorkView(uint32_t off)
        : yaw(off + 0x0),
          yaw_speed(off + 0x4),
          pitch(off + 0x8),
          pitch_speed(off + 0xc),
          tilt(off + 0x10),
          lean(off + 0x14),
          lean_speed(off + 0x18),
          off_(off) {}
    CameraLookWorkView(const CameraLookWorkView&) = delete;
    CameraLookWorkView(CameraLookWorkView&&) = delete;
    CamScalar<float, B> yaw;
    CamScalar<float, B> yaw_speed;
    CamScalar<float, B> pitch;
    CamScalar<float, B> pitch_speed;
    CamScalar<float, B> tilt;
    CamScalar<float, B> lean;
    CamScalar<float, B> lean_speed;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraLookWorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraLookWorkView;
    uint32_t off_;
};

// The fields of CameraScriptedWork.
template <uint32_t B>
class CameraScriptedWorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraScriptedWorkView(uint32_t off)
        : position_speed(off + 0x0),
          position_k(off + 0x10),
          position_damping(off + 0x14),
          position_max(off + 0x18),
          position_on(off + 0x1c),
          angles_speed(off + 0x30),
          angles_k(off + 0x50),
          angles_damping(off + 0x54),
          angles_max(off + 0x58),
          angles_on(off + 0x5c),
          target_position(off + 0x80),
          target_angles(off + 0x90),
          f_c0(off + 0xc0),
          timer(off + 0xe0),
          timer_length(off + 0xe4),
          f_e8(off + 0xe8),
          f_ec(off + 0xec),
          f_f0(off + 0xf0),
          swing(off + 0xfc),
          swing_centre(off + 0x110),
          collide(off + 0x120),
          f_124(off + 0x124),
          f_128(off + 0x128),
          off_(off) {}
    CameraScriptedWorkView(const CameraScriptedWorkView&) = delete;
    CameraScriptedWorkView(CameraScriptedWorkView&&) = delete;
    CamVec4<B> position_speed;
    CamScalar<float, B> position_k;
    CamScalar<float, B> position_damping;
    CamScalar<float, B> position_max;
    CamScalar<int16_t, B> position_on;
    CamVec4<B> angles_speed;
    CamScalar<float, B> angles_k;
    CamScalar<float, B> angles_damping;
    CamScalar<float, B> angles_max;
    CamScalar<int16_t, B> angles_on;
    CamVec4<B> target_position;
    CamVec4<B> target_angles;
    CamScalar<uint32_t, B> f_c0;
    CamScalar<int32_t, B> timer;
    CamScalar<int32_t, B> timer_length;
    CamScalar<float, B> f_e8;
    CamScalar<float, B> f_ec;
    CamScalar<float, B> f_f0;
    CamArray<CamScalar<float, B>, 4> swing;
    CamVec4<B> swing_centre;
    CamScalar<int32_t, B> collide;
    CamScalar<float, B> f_124;
    CamScalar<float, B> f_128;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraScriptedWorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraScriptedWorkView;
    uint32_t off_;
};

// The fields of CameraOrbitWork.
template <uint32_t B>
class CameraOrbitWorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraOrbitWorkView(uint32_t off)
        : f_04(off + 0x4),
          f_08(off + 0x8),
          f_0c(off + 0xc),
          f_10(off + 0x10),
          targets(off + 0x14),
          f_28(off + 0x28),
          f_2c(off + 0x2c),
          f_30(off + 0x30),
          f_34(off + 0x34),
          f_38(off + 0x38),
          f_3c(off + 0x3c),
          f_40(off + 0x40),
          f_44(off + 0x44),
          f_48(off + 0x48),
          f_4c(off + 0x4c),
          f_50(off + 0x50),
          f_54(off + 0x54),
          f_58(off + 0x58),
          f_5c(off + 0x5c),
          f_60(off + 0x60),
          centre_target(off + 0x80),
          f_90(off + 0x90),
          f_94(off + 0x94),
          f_98(off + 0x98),
          centre_snap(off + 0x9c),
          f_a0(off + 0xa0),
          f_a4(off + 0xa4),
          f_a8(off + 0xa8),
          f_ac(off + 0xac),
          centre(off + 0xb0),
          hero_row(off + 0xc0),
          f_f0(off + 0xf0),
          off_(off) {}
    CameraOrbitWorkView(const CameraOrbitWorkView&) = delete;
    CameraOrbitWorkView(CameraOrbitWorkView&&) = delete;
    CamScalar<float, B> f_04;
    CamScalar<float, B> f_08;
    CamScalar<float, B> f_0c;
    CamScalar<float, B> f_10;
    CamArray<CamScalar<float, B>, 4> targets;
    CamScalar<float, B> f_28;
    CamScalar<float, B> f_2c;
    CamScalar<float, B> f_30;
    CamScalar<float, B> f_34;
    CamScalar<float, B> f_38;
    CamScalar<float, B> f_3c;
    CamScalar<float, B> f_40;
    CamScalar<float, B> f_44;
    CamScalar<float, B> f_48;
    CamScalar<float, B> f_4c;
    CamScalar<float, B> f_50;
    CamScalar<float, B> f_54;
    CamScalar<float, B> f_58;
    CamScalar<float, B> f_5c;
    CamScalar<float, B> f_60;
    CamVec4<B> centre_target;
    CamScalar<float, B> f_90;
    CamScalar<float, B> f_94;
    CamScalar<float, B> f_98;
    CamScalar<int32_t, B> centre_snap;
    CamScalar<float, B> f_a0;
    CamScalar<float, B> f_a4;
    CamScalar<float, B> f_a8;
    CamScalar<float, B> f_ac;
    CamVec4<B> centre;
    CamVec4<B> hero_row;
    CamScalar<uint32_t, B> f_f0;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraOrbitWorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraOrbitWorkView;
    uint32_t off_;
};

// The fields of CameraRideWork.
template <uint32_t B>
class CameraRideWorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraRideWorkView(uint32_t off)
        : v_00(off + 0x0),
          f_10(off + 0x10),
          f_14(off + 0x14),
          f_18(off + 0x18),
          f_1c(off + 0x1c),
          f_1e(off + 0x1e),
          ramp(off + 0x30),
          f_34(off + 0x34),
          f_38(off + 0x38),
          f_3c(off + 0x3c),
          v_70(off + 0x70),
          f_80(off + 0x80),
          f_84(off + 0x84),
          f_88(off + 0x88),
          aim_height(off + 0x8c),
          f_98(off + 0x98),
          f_9c(off + 0x9c),
          f_a0(off + 0xa0),
          f_a4(off + 0xa4),
          f_b0(off + 0xb0),
          f_b4(off + 0xb4),
          yaw(off + 0xb8),
          f_bc(off + 0xbc),
          ridden_moby(off + 0xc0),
          off_(off) {}
    CameraRideWorkView(const CameraRideWorkView&) = delete;
    CameraRideWorkView(CameraRideWorkView&&) = delete;
    CamVec4<B> v_00;
    CamScalar<float, B> f_10;
    CamScalar<float, B> f_14;
    CamScalar<uint32_t, B> f_18;
    CamScalar<int16_t, B> f_1c;
    CamScalar<int16_t, B> f_1e;
    CamScalar<float, B> ramp;
    CamScalar<float, B> f_34;
    CamScalar<float, B> f_38;
    CamScalar<uint32_t, B> f_3c;
    CamVec4<B> v_70;
    CamScalar<int32_t, B> f_80;
    CamScalar<uint32_t, B> f_84;
    CamScalar<float, B> f_88;
    CamScalar<float, B> aim_height;
    CamScalar<float, B> f_98;
    CamScalar<float, B> f_9c;
    CamScalar<float, B> f_a0;
    CamScalar<float, B> f_a4;
    CamScalar<float, B> f_b0;
    CamScalar<float, B> f_b4;
    CamScalar<float, B> yaw;
    CamScalar<uint32_t, B> f_bc;
    CamScalar<uint32_t, B> ridden_moby;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraRideWorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraRideWorkView;
    uint32_t off_;
};

// The fields of CameraRaceWork.
template <uint32_t B>
class CameraRaceWorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraRaceWorkView(uint32_t off)
        : spring_speeds(off + 0x0),
          tuning_k(off + 0x10),
          tuning_damp(off + 0x14),
          f_18(off + 0x18),
          orbit_flag(off + 0x1c),
          v_30(off + 0x30),
          f_50(off + 0x50),
          f_54(off + 0x54),
          f_58(off + 0x58),
          f_5c(off + 0x5c),
          f_70(off + 0x70),
          board_point(off + 0x80),
          up(off + 0xa0),
          orbit_axis(off + 0xb0),
          f_c0(off + 0xc0),
          f_c4(off + 0xc4),
          f_c8(off + 0xc8),
          lift(off + 0xcc),
          f_d8(off + 0xd8),
          f_dc(off + 0xdc),
          distance(off + 0xe0),
          f_e4(off + 0xe4),
          height(off + 0xf0),
          v_100(off + 0x100),
          f_110(off + 0x110),
          lean_spring(off + 0x120),
          f_134(off + 0x134),
          f_138(off + 0x138),
          f_13c(off + 0x13c),
          lean(off + 0x140),
          orbit_springs(off + 0x150),
          f_154(off + 0x154),
          f_158(off + 0x158),
          f_15c(off + 0x15c),
          f_160(off + 0x160),
          f_164(off + 0x164),
          f_168(off + 0x168),
          f_16c(off + 0x16c),
          f_170(off + 0x170),
          f_174(off + 0x174),
          f_178(off + 0x178),
          f_17c(off + 0x17c),
          lift_target(off + 0x180),
          distance_target(off + 0x184),
          height_target(off + 0x188),
          boost_lift(off + 0x18c),
          boost_distance(off + 0x190),
          boost_height(off + 0x194),
          v_1a0(off + 0x1a0),
          drift(off + 0x1b0),
          drift_speeds(off + 0x1c0),
          next_point(off + 0x1d0),
          off_(off) {}
    CameraRaceWorkView(const CameraRaceWorkView&) = delete;
    CameraRaceWorkView(CameraRaceWorkView&&) = delete;
    CamVec4<B> spring_speeds;
    CamScalar<float, B> tuning_k;
    CamScalar<float, B> tuning_damp;
    CamScalar<float, B> f_18;
    CamScalar<int16_t, B> orbit_flag;
    CamVec4<B> v_30;
    CamScalar<float, B> f_50;
    CamScalar<float, B> f_54;
    CamScalar<uint32_t, B> f_58;
    CamScalar<int16_t, B> f_5c;
    CamScalar<float, B> f_70;
    CamVec4<B> board_point;
    CamVec4<B> up;
    CamVec4<B> orbit_axis;
    CamScalar<uint32_t, B> f_c0;
    CamScalar<uint32_t, B> f_c4;
    CamScalar<float, B> f_c8;
    CamScalar<float, B> lift;
    CamScalar<float, B> f_d8;
    CamScalar<float, B> f_dc;
    CamScalar<float, B> distance;
    CamScalar<float, B> f_e4;
    CamScalar<float, B> height;
    CamVec4<B> v_100;
    CamScalar<float, B> f_110;
    CamVec4<B> lean_spring;
    CamScalar<float, B> f_134;
    CamScalar<float, B> f_138;
    CamScalar<float, B> f_13c;
    CamScalar<float, B> lean;
    CamScalar<float, B> orbit_springs;
    CamScalar<float, B> f_154;
    CamScalar<float, B> f_158;
    CamScalar<float, B> f_15c;
    CamScalar<float, B> f_160;
    CamScalar<float, B> f_164;
    CamScalar<float, B> f_168;
    CamScalar<float, B> f_16c;
    CamScalar<float, B> f_170;
    CamScalar<float, B> f_174;
    CamScalar<float, B> f_178;
    CamScalar<float, B> f_17c;
    CamScalar<float, B> lift_target;
    CamScalar<float, B> distance_target;
    CamScalar<float, B> height_target;
    CamScalar<float, B> boost_lift;
    CamScalar<float, B> boost_distance;
    CamScalar<float, B> boost_height;
    CamVec4<B> v_1a0;
    CamVec4<B> drift;
    CamVec4<B> drift_speeds;
    CamVec4<B> next_point;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraRaceWorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraRaceWorkView;
    uint32_t off_;
};

// The fields of CameraPathWork.
template <uint32_t B>
class CameraPathWorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraPathWorkView(uint32_t off)
        : v_00(off + 0x0),
          f_10(off + 0x10),
          f_14(off + 0x14),
          f_18(off + 0x18),
          f_1c(off + 0x1c),
          f_20(off + 0x20),
          f_24(off + 0x24),
          v_30(off + 0x30),
          f_50(off + 0x50),
          f_54(off + 0x54),
          f_58(off + 0x58),
          f_5c(off + 0x5c),
          f_64(off + 0x64),
          v_80(off + 0x80),
          f_c0(off + 0xc0),
          f_c8(off + 0xc8),
          f_cc(off + 0xcc),
          f_e0(off + 0xe0),
          f_e4(off + 0xe4),
          f_f0(off + 0xf0),
          v_100(off + 0x100),
          v_120(off + 0x120),
          f_130(off + 0x130),
          f_134(off + 0x134),
          f_138(off + 0x138),
          f_13c(off + 0x13c),
          f_140(off + 0x140),
          f_150(off + 0x150),
          f_154(off + 0x154),
          f_158(off + 0x158),
          f_15c(off + 0x15c),
          f_160(off + 0x160),
          off_(off) {}
    CameraPathWorkView(const CameraPathWorkView&) = delete;
    CameraPathWorkView(CameraPathWorkView&&) = delete;
    CamVec4<B> v_00;
    CamScalar<float, B> f_10;
    CamScalar<float, B> f_14;
    CamScalar<uint32_t, B> f_18;
    CamScalar<int16_t, B> f_1c;
    CamScalar<float, B> f_20;
    CamScalar<uint32_t, B> f_24;
    CamVec4<B> v_30;
    CamScalar<float, B> f_50;
    CamScalar<float, B> f_54;
    CamScalar<float, B> f_58;
    CamScalar<int16_t, B> f_5c;
    CamScalar<float, B> f_64;
    CamVec4<B> v_80;
    CamScalar<uint32_t, B> f_c0;
    CamScalar<float, B> f_c8;
    CamScalar<float, B> f_cc;
    CamScalar<float, B> f_e0;
    CamScalar<float, B> f_e4;
    CamScalar<float, B> f_f0;
    CamVec4<B> v_100;
    CamVec4<B> v_120;
    CamScalar<float, B> f_130;
    CamScalar<float, B> f_134;
    CamScalar<float, B> f_138;
    CamScalar<uint32_t, B> f_13c;
    CamScalar<float, B> f_140;
    CamScalar<uint32_t, B> f_150;
    CamScalar<float, B> f_154;
    CamScalar<uint32_t, B> f_158;
    CamScalar<uint32_t, B> f_15c;
    CamScalar<uint32_t, B> f_160;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraPathWorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraPathWorkView;
    uint32_t off_;
};

// The fields of CameraFlyWork.
template <uint32_t B>
class CameraFlyWorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraFlyWorkView(uint32_t off)
        : spring_rate(off + 0x0),
          spring_damping(off + 0x4),
          spring_vector(off + 0x10),
          spring_2_rate(off + 0x20),
          spring_2_damping(off + 0x24),
          spring_2_vector(off + 0x30),
          leg(off + 0x40),
          leg_fraction(off + 0x44),
          path_length(off + 0x48),
          look_path_length(off + 0x4c),
          distance(off + 0x50),
          phase(off + 0x54),
          timer(off + 0x56),
          fov_points(off + 0x58),
          fov_angles(off + 0x68),
          start_fov(off + 0x88),
          off_(off) {}
    CameraFlyWorkView(const CameraFlyWorkView&) = delete;
    CameraFlyWorkView(CameraFlyWorkView&&) = delete;
    CamScalar<float, B> spring_rate;
    CamScalar<float, B> spring_damping;
    CamVec4<B> spring_vector;
    CamScalar<float, B> spring_2_rate;
    CamScalar<float, B> spring_2_damping;
    CamVec4<B> spring_2_vector;
    CamScalar<int32_t, B> leg;
    CamScalar<float, B> leg_fraction;
    CamScalar<float, B> path_length;
    CamScalar<float, B> look_path_length;
    CamScalar<float, B> distance;
    CamScalar<int16_t, B> phase;
    CamScalar<int16_t, B> timer;
    CamArray<CamScalar<int16_t, B>, 2> fov_points;
    CamArray<CamScalar<float, B>, 4> fov_angles;
    CamScalar<float, B> start_fov;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraFlyWorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraFlyWorkView;
    uint32_t off_;
};

// The fields of CameraFlyAlongWork.
template <uint32_t B>
class CameraFlyAlongWorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraFlyAlongWorkView(uint32_t off)
        : spring_rate(off + 0x0),
          spring_damping(off + 0x4),
          spring_vector(off + 0x10),
          spring_2_rate(off + 0x20),
          spring_2_damping(off + 0x24),
          spring_2_vector(off + 0x30),
          leg(off + 0x40),
          leg_fraction(off + 0x44),
          path_length(off + 0x48),
          look_path_length(off + 0x4c),
          distance(off + 0x50),
          phase(off + 0x54),
          timer(off + 0x56),
          fov_points(off + 0x58),
          fov_angles(off + 0x68),
          start_fov(off + 0x88),
          off_(off) {}
    CameraFlyAlongWorkView(const CameraFlyAlongWorkView&) = delete;
    CameraFlyAlongWorkView(CameraFlyAlongWorkView&&) = delete;
    CamScalar<float, B> spring_rate;
    CamScalar<float, B> spring_damping;
    CamVec4<B> spring_vector;
    CamScalar<float, B> spring_2_rate;
    CamScalar<float, B> spring_2_damping;
    CamVec4<B> spring_2_vector;
    CamScalar<int32_t, B> leg;
    CamScalar<float, B> leg_fraction;
    CamScalar<float, B> path_length;
    CamScalar<float, B> look_path_length;
    CamScalar<float, B> distance;
    CamScalar<int16_t, B> phase;
    CamScalar<int16_t, B> timer;
    CamArray<CamScalar<int16_t, B>, 2> fov_points;
    CamArray<CamScalar<float, B>, 4> fov_angles;
    CamScalar<float, B> start_fov;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraFlyAlongWorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraFlyAlongWorkView;
    uint32_t off_;
};

// The fields of CameraRailWork.
template <uint32_t B>
class CameraRailWorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraRailWorkView(uint32_t off)
        : spring_values(off + 0x60),
          spring_velocities(off + 0x74),
          frames(off + 0x88),
          record(off + 0x8c),
          last_yaw_targets(off + 0x90),
          ease(off + 0x98),
          off_(off) {}
    CameraRailWorkView(const CameraRailWorkView&) = delete;
    CameraRailWorkView(CameraRailWorkView&&) = delete;
    CamArray<CamScalar<float, B>, 4> spring_values;
    CamArray<CamScalar<float, B>, 4> spring_velocities;
    CamScalar<uint32_t, B> frames;
    CamScalar<int32_t, B> record;
    CamArray<CamScalar<float, B>, 4> last_yaw_targets;
    CamScalar<float, B> ease;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraRailWorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraRailWorkView;
    uint32_t off_;
};

// The fields of CameraFixedWork.
template <uint32_t B>
class CameraFixedWorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraFixedWorkView(uint32_t off)
        : f_04(off + 0x4),
          f_08(off + 0x8),
          f_0c(off + 0xc),
          f_50(off + 0x50),
          look_height(off + 0x5c),
          f_80(off + 0x80),
          off_(off) {}
    CameraFixedWorkView(const CameraFixedWorkView&) = delete;
    CameraFixedWorkView(CameraFixedWorkView&&) = delete;
    CamScalar<float, B> f_04;
    CamScalar<float, B> f_08;
    CamScalar<float, B> f_0c;
    CamScalar<uint32_t, B> f_50;
    CamScalar<float, B> look_height;
    CamScalar<uint32_t, B> f_80;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraFixedWorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraFixedWorkView;
    uint32_t off_;
};

// The fields of CameraType14Work.
template <uint32_t B>
class CameraType14WorkView {
public:
    [[gnu::always_inline]] constexpr explicit CameraType14WorkView(uint32_t off)
        : v_00(off + 0x0),
          v_10(off + 0x10),
          f_20(off + 0x20),
          f_24(off + 0x24),
          f_28(off + 0x28),
          f_30(off + 0x30),
          v_b0(off + 0xb0),
          f_c0(off + 0xc0),
          f_c4(off + 0xc4),
          f_d0(off + 0xd0),
          f_d8(off + 0xd8),
          f_e0(off + 0xe0),
          v_f0(off + 0xf0),
          v_100(off + 0x100),
          f_110(off + 0x110),
          f_114(off + 0x114),
          f_118(off + 0x118),
          f_11c(off + 0x11c),
          f_120(off + 0x120),
          f_124(off + 0x124),
          off_(off) {}
    CameraType14WorkView(const CameraType14WorkView&) = delete;
    CameraType14WorkView(CameraType14WorkView&&) = delete;
    CamVec4<B> v_00;
    CamVec4<B> v_10;
    CamScalar<float, B> f_20;
    CamScalar<float, B> f_24;
    CamScalar<float, B> f_28;
    CamScalar<uint32_t, B> f_30;
    CamVec4<B> v_b0;
    CamScalar<uint32_t, B> f_c0;
    CamScalar<float, B> f_c4;
    CamScalar<float, B> f_d0;
    CamScalar<float, B> f_d8;
    CamScalar<float, B> f_e0;
    CamVec4<B> v_f0;
    CamVec4<B> v_100;
    CamScalar<uint32_t, B> f_110;
    CamScalar<uint32_t, B> f_114;
    CamScalar<uint32_t, B> f_118;
    CamScalar<uint32_t, B> f_11c;
    CamScalar<uint32_t, B> f_120;
    CamScalar<float, B> f_124;
    // the EE address of the block (native: its words lent until the game frame ends)
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::addr<B>(off_, 0x280); }
    // the EE address of the block as a key, without a lend: for a pointer word that names the block (its readers go
    // through the view)
    [[gnu::always_inline]] uint32_t ee_key() const { return cam_detail::key<B>(off_); }
    // the 0x280 bytes at EE `src` copied into the block (mem_copy128; native: into the bytes where the block lives)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (cam_detail::native<B>(off_, 0x280)) {
            std::memcpy(cam_detail::host<B>(off_, 0x280), ee_ram_ptr(src), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), src, 0x280);
    }
    // another block's 0x280 bytes copied into this one (mem_copy128 on their EE addresses in ee; native: the bytes
    // where each lives, no EE address handed out)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CameraType14WorkView<B2>& src) const {
        if (cam_detail::native<B>(off_, 0x280) || cam_detail::native<B2>(src.off_, 0x280)) {
            std::memmove(cam_detail::host<B>(off_, 0x280), cam_detail::host<B2>(src.off_, 0x280), 0x280);
            return;
        }
        mem_copy128(cam_detail::at<B>(off_), cam_detail::at<B2>(src.off_), 0x280);
    }

private:
    template <uint32_t>
    friend class CameraType14WorkView;
    uint32_t off_;
};

// The fixed words by name, the cameras by index, the active and previous camera, the work block and its copy.
struct CameraSystemView {
    static constexpr CamArray<CamMat4<0x166c80>, 64> view_matrices{0x0};
    static constexpr CamVec4<0x166dc0> position{0x0};
    static constexpr CamVec4<0x166dc0> angles{0x10};
    static constexpr CamVec4<0x166dc0> shake{0x20};
    static constexpr CamScalar<float, 0x166dc0> f_166df0{0x30};
    static constexpr CamScalar<uint32_t, 0x166dc0> f_166df8{0x38};
    static constexpr CamScalar<uint32_t, 0x166e00> active{0x0};
    static constexpr CamScalar<uint32_t, 0x166e00> previous{0x4};
    static constexpr CamVec4<0x166e00> hero_smoothed{0x10};
    static constexpr CamScalar<float, 0x166e00> f_166e20{0x20};
    static constexpr CamVec4<0x166e00> axis{0x30};
    static constexpr CamVec4<0x166e00> facing{0x40};
    static constexpr CamVec4<0x166e00> v_166e50{0x50};
    static constexpr CamVec4<0x166e00> v_166e60{0x60};
    static constexpr CamVec4<0x166e00> v_166e70{0x70};
    static constexpr CamVec4<0x166e00> v_166e80{0x80};
    static constexpr CamVec4<0x166e00> v_166e90{0x90};
    static constexpr CamVec4<0x166e00> v_166ea0{0xa0};
    static constexpr CamScalar<float, 0x166e00> f_166eb0{0xb0};
    static constexpr CamScalar<float, 0x166e00> f_166eb4{0xb4};
    static constexpr CamScalar<float, 0x166e00> f_166eb8{0xb8};
    static constexpr CamArray<CamScalar<float, 0x166e00>, 4> hero_headings{0xbc};
    static constexpr CamScalar<uint32_t, 0x166e00> f_166ed0{0xd0};
    static constexpr CamScalar<int32_t, 0x166e00> f_166ed4{0xd4};
    static constexpr CamScalar<float, 0x166e00> f_166ed8{0xd8};
    static constexpr CamScalar<uint32_t, 0x166e00> f_166edc{0xdc};
    static constexpr CamScalar<int32_t, 0x166e00> f_166ee0{0xe0};
    static constexpr CamScalar<uint32_t, 0x166e00> hero_platform{0xe4};
    static constexpr CamScalar<float, 0x166e00> f_166ee8{0xe8};
    static constexpr CamScalar<uint32_t, 0x166e00> f_166eec{0xec};
    static constexpr CamScalar<int16_t, 0x166e00> transition_mode{0xf0};
    static constexpr CamScalar<uint8_t, 0x166e00> transition_state{0xf2};
    static constexpr CamScalar<uint8_t, 0x166e00> transition_kind{0xf3};
    static constexpr CamScalar<uint32_t, 0x166e00> f_166f00{0x100};
    static constexpr CamScalar<float, 0x166e00> f_166f04{0x104};
    static constexpr CamScalar<float, 0x166e00> f_166f08{0x108};
    static constexpr CamScalar<uint32_t, 0x166e00> f_166f0c{0x10c};
    static constexpr CamScalar<float, 0x166e00> f_166f10{0x110};
    static constexpr CamScalar<float, 0x166e00> f_166f14{0x114};
    static constexpr CamVec4<0x166e00> v_166f20{0x120};
    static constexpr CamVec4<0x166e00> v_166f30{0x130};
    static constexpr CamVec4<0x166e00> v_166f40{0x140};
    static constexpr CamVec4<0x166e00> v_166f50{0x150};
    static constexpr CamScalar<float, 0x166e00> f_166f60{0x160};
    static constexpr CamScalar<uint32_t, 0x166e00> f_166f6c{0x16c};
    static constexpr CamScalar<float, 0x166e00> f_166f70{0x170};
    static constexpr CamScalar<int32_t, 0x166e00> f_166f74{0x174};
    static constexpr CamVec4<0x166e00> v_166f80{0x180};
    static constexpr CamVec4<0x166e00> v_166f90{0x190};
    static constexpr CamVec4<0x166e00> v_166fa0{0x1a0};
    static constexpr CamVec4<0x166e00> v_166fb0{0x1b0};
    static constexpr CamVec4<0x166e00> v_166fc0{0x1c0};
    static constexpr CamMat4<0x166e00> rows{0x1d0};
    static constexpr CamScalar<uint32_t, 0x166e00> follow_hook{0x210};
    static constexpr CamScalar<int32_t, 0x166e00> underwater{0x214};
    static constexpr CamScalar<uint8_t, 0x166e00> underwater_byte{0x214};
    static constexpr CamScalar<int32_t, 0x166e00> frames{0x218};
    static constexpr CamScalar<uint32_t, 0x168fc0> f_168fc0{0x0};
    static constexpr CamArray<CamScalar<uint32_t, 0x168ff0>, 4> callbacks{0x0};
    static constexpr CamScalar<int32_t, 0x169100> effect_count{0x0};
    static constexpr CamArray<CamScalar<int32_t, 0x169890>, 4> live{0x0};
    static constexpr CamArray<CameraView<0x167150>, 0xa0> cameras{0};
    static constexpr CameraFollowWorkView<0x169110> work{0};
    static constexpr CameraFollowWorkView<0x169390> work_copy{0};
    // the active camera's record and work block copied each frame (sub_001eb128): the copy's +0x70 names the block's copy
    static constexpr CameraView<0x168f50> snapshot{0};
    static constexpr CameraFollowWorkView<0x169610> snapshot_work{0};
    // the active camera: its pointer read now, the record it names
    [[gnu::always_inline]] static CameraView<0> active_camera() { return CameraView<0>(active); }
    // the previous camera: its pointer read now, the record it names
    [[gnu::always_inline]] static CameraView<0> previous_camera() { return CameraView<0>(previous); }
};
[[gnu::always_inline]] inline CameraSystemView camera_view() { return CameraSystemView{}; }
// the camera whose record is at EE address `ee` (a camera handed on: `cam`, the active / previous pointer's value)
[[gnu::always_inline]] inline CameraView<0> camera_at(uint32_t ee) { return CameraView<0>(ee); }
// the follow camera's work block at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraFollowWorkView<0> camera_follow_work_at(uint32_t ee) { return CameraFollowWorkView<0>(ee); }
// the look camera's work block at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraLookWorkView<0> camera_look_work_at(uint32_t ee) { return CameraLookWorkView<0>(ee); }
// CameraScriptedWork at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraScriptedWorkView<0> camera_scripted_work_at(uint32_t ee) { return CameraScriptedWorkView<0>(ee); }
// CameraOrbitWork at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraOrbitWorkView<0> camera_orbit_work_at(uint32_t ee) { return CameraOrbitWorkView<0>(ee); }
// CameraRideWork at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraRideWorkView<0> camera_ride_work_at(uint32_t ee) { return CameraRideWorkView<0>(ee); }
// CameraRaceWork at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraRaceWorkView<0> camera_race_work_at(uint32_t ee) { return CameraRaceWorkView<0>(ee); }
// CameraPathWork at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraPathWorkView<0> camera_path_work_at(uint32_t ee) { return CameraPathWorkView<0>(ee); }
// CameraFlyWork at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraFlyWorkView<0> camera_fly_work_at(uint32_t ee) { return CameraFlyWorkView<0>(ee); }
// CameraFlyAlongWork at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraFlyAlongWorkView<0> camera_fly_along_work_at(uint32_t ee) { return CameraFlyAlongWorkView<0>(ee); }
// CameraRailWork at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraRailWorkView<0> camera_rail_work_at(uint32_t ee) { return CameraRailWorkView<0>(ee); }
// CameraFixedWork at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraFixedWorkView<0> camera_fixed_work_at(uint32_t ee) { return CameraFixedWorkView<0>(ee); }
// CameraType14Work at EE address `ee` (a camera's +0x70)
[[gnu::always_inline]] inline CameraType14WorkView<0> camera_type14_work_at(uint32_t ee) { return CameraType14WorkView<0>(ee); }

}  // namespace rac1

#endif  // RAC1_GAME_CAMERA_CAMERAS_H
