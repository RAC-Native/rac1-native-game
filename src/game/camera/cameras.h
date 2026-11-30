#ifndef RAC1_GAME_CAMERA_CAMERAS_H
#define RAC1_GAME_CAMERA_CAMERAS_H
// The cameras' state: 48 camera records (`Camera`, 0xa0 bytes each, from 0x167150), their live flags (0x169890), the
// active camera's work block (0x169110, 0x280 bytes; its layout is the active camera type's: `CameraFollowWork` for the
// follow camera, `CameraLookWork` for the look camera) and the previous camera's copy of it (0x169390), and the fixed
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
// Bridges, for what the game hands on by its EE address: camera_at(ee) (a camera record), camera_follow_work_at(ee) /
// camera_look_work_at(ee) (a work block: a camera's +0x70).
// A field object is not copied: `auto x = camera_view().active` does not compile (a copy would read later); read into a
// value of the field's type instead.
//
// Names: from the comments of camera.cpp, camera_follow.cpp, camera_look.cpp and camera_mods.cpp (each field's comment
// below); a field named by its offset (`f_` a scalar, `v_` a vector) has a role nobody has described yet. 0x167014
// (the hero under water, read by the sound) lies among the fixed words but is not camera state: it has no field.
#include <game/math/vecmath.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

#include <cstddef>
#include <cstdint>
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

// The fixed words, 0x166c80 .. 0x16714f: the view matrices, the view (position, angles, shake), the active and previous camera, the work values after them.
struct CameraGlobals {
    Mat4 view_matrices[5];  // +0x0 the view matrices 0x166c80, 0x166cc0, 0x166d80 (the drawing passes read them)
    Vec4 position;  // +0x140 the view the renderer reads: position 0x166dc0
    Vec4 angles;  // +0x150 Euler angles 0x166dd0 (0x166dd8 the heading: advanced.cpp CAMERA_YAW)
    Vec4 shake;  // +0x160 the shake 0x166de0..
    float f_166df0;  // +0x170
    uint8_t pad_174[0xc];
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
    uint8_t pad_394[0x4];
    int32_t frames;  // +0x398 the frame f%u 0x167018; camera_switch clears it
    uint8_t pad_39c[0x134];
};
static_assert(sizeof(CameraGlobals) == 0x4d0);
static_assert(offsetof(CameraGlobals, view_matrices) == 0x0);
static_assert(offsetof(CameraGlobals, position) == 0x140);
static_assert(offsetof(CameraGlobals, angles) == 0x150);
static_assert(offsetof(CameraGlobals, shake) == 0x160);
static_assert(offsetof(CameraGlobals, f_166df0) == 0x170);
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
static_assert(offsetof(CameraGlobals, frames) == 0x398);

// The view's implementation.
namespace cam_detail {
// the EE address of the field at `off`: B 0, `off` is the address; else Veldin's address B translated, plus `off`
template <uint32_t B>
[[gnu::always_inline]] inline uint32_t at(uint32_t off) {
    if constexpr (B == 0) return off;
    else return ov_site<B>() + off;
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
    [[gnu::always_inline]] operator T() const { return cam_detail::load<T>(cam_detail::at<B>(off_)); }
    // the same bytes read as U (the original's other load of the field)
    template <typename U>
    [[gnu::always_inline]] U as() const {
        static_assert(sizeof(U) == sizeof(T));
        return cam_detail::load<U>(cam_detail::at<B>(off_));
    }
    // the field written
    [[gnu::always_inline]] const CamScalar& operator=(Stored v) const {
        cam_detail::store<T>(cam_detail::at<B>(off_), v);
        return *this;
    }
    // another field's value written into this one (read first, then written)
    [[gnu::always_inline]] const CamScalar& operator=(const CamScalar& o) const { return *this = static_cast<Stored>(static_cast<T>(o)); }
    // v's bytes written as U (the original's other store of the field)
    template <typename U, typename W>
    [[gnu::always_inline]] void set_as(W v) const {
        static_assert(sizeof(U) == sizeof(T));
        cam_detail::store<U>(cam_detail::at<B>(off_), v);
    }
    // the field's EE address, for a callee that takes one
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::at<B>(off_); }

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
    [[gnu::always_inline]] Vec4& ref() const { return V(cam_detail::at<B>(off_)); }
    // the 16 bytes at EE `src` copied in (lq_sq)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const { lq_sq(cam_detail::at<B>(off_), src); }
    // the vector's EE address, for a callee that takes one
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::at<B>(off_); }

private:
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
    // the matrix's host reference (M()), valid for the expression or call that uses it
    [[gnu::always_inline]] Mat4& ref() const { return M(cam_detail::at<B>(off_)); }
    // the matrix's EE address, for a callee that takes one
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::at<B>(off_); }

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
    // the EE address of the block
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::at<B>(off_); }

private:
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
    // the EE address of the block
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::at<B>(off_); }

private:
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
    // the EE address of the block
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::at<B>(off_); }

private:
    uint32_t off_;
};

// The fixed words by name, the cameras by index, the active and previous camera, the work block and its copy.
struct CameraSystemView {
    static constexpr CamArray<CamMat4<0x166c80>, 64> view_matrices{0x0};
    static constexpr CamVec4<0x166dc0> position{0x0};
    static constexpr CamVec4<0x166dc0> angles{0x10};
    static constexpr CamVec4<0x166dc0> shake{0x20};
    static constexpr CamScalar<float, 0x166dc0> f_166df0{0x30};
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

}  // namespace rac1

#endif  // RAC1_GAME_CAMERA_CAMERAS_H
