#ifndef RAC1_GAME_HERO_HERO_H
#define RAC1_GAME_HERO_HERO_H
// The hero's block: `Hero` is its layout (0x2310 bytes, the original's), `hero_view()` reads and writes its fields by name.
//
// The view holds no address in its interface: each field is reached as `hero_view().pos`, `hero_view().state`, ... and
// the block's place in memory is known only to the view's implementation below (today the EE memory the original uses, so
// every read and write is the original's, through the same EE accessor: a float field through lwc1 / swc1, a word through
// lw / lwu / sw, a halfword through lh / lhu / sh, a byte through lbu / sb, a vector or a matrix through V() / M()).
//   hero_view().state                 the field's value, read now (operator T); .as<U>() reads the same bytes as U
//   hero_view().state = v             the field written (v converted as the EE store converts it); .set_as<U>(v) writes v's bytes as U
//   hero_view().pos.x                 a vector's lane, a float field; hero_view().pos[i] lane i, i at run time
//   hero_view().pos.ref()             a vector's (matrix's) host reference into the block (V() / M()); a scalar's the same
//                                     (hero_view().speed.ref(), a float& for a callee that takes one)
//   hero_view().speed.ee_addr()       the field's EE address, for a callee that takes one
//   hero_view().yaw_vel.cell()        a 4-byte field as an F32Cell (ovl_common.h), for a callee that reads and writes it as
//                                     an EE word (its EE address: the callee's own EE loads and stores)
//   hero_view().pos.copy_from_ee(a)   a vector's 16 bytes copied from EE `a & ~15` (lq_sq's read and write); .copy_to_ee(a)
//                                     the other way, .copy_from(hero_view().vel) from another vector field
//   hero_view().field_at<T>(off)      the scalar field of type T at `off` (an offset of the layout: offsetof(Hero, ...)), for
//                                     a walk over a list of fields
//   hero_view().pos.value()           a vector's 16 bytes read at once (one 16-byte EE read, as lq_sq's), for a callee that
//                                     takes the vector as a value
//   hero_view().matrix.copy_rows_to_ee(a, n)  a matrix's first `n` bytes (whole rows) copied to EE `a` (mem_copy)
//   hero_view().health.ee_key()       the field's EE address as a key, without a lend: for a HUD element or a particle that
//                                     keeps it and reads the field back with HeroView::at<T>(key); not a place to read
//   HeroView::at<T>(a)                the value of type T at EE `a`: the field there when `a` lies in the block (the view's
//                                     read), else EE memory (the original's load)
//   hero_view().slots[k].item         an element of an array (slots, rings), k at run time
// A field object is not copied: `auto x = hero_view().state` does not compile (a copy would read later); read into a value
// of the field's type instead.
//
// Names: from what the ports' comments and the class files say of each field; a field named by its offset (word_*,
// float_*, half_*, byte_*, vec_*, mat_*) has a role nobody has described yet. The five moby links (+0x964, +0x994, +0x15f0,
// +0x1620, +0x2080) are plain words. The posed joints (+0xac0 on) are padding here.
#include <game/math/vecmath.h>
#include <game/ovl/globals.h>
#include <game/ovl/ovl_common.h>
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
#include <game/ovl/player_parts.h>
#endif

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace rac1 {

// One slot of the hero: a moby he carries or wears, 0x50 bytes.
struct HeroSlot {
    Vec4 pos;  // +0x00 the slot's place
    Vec4 rot;  // +0x10 the slot's rotation
    uint32_t moby;  // +0x20 the slot's moby
    uint32_t moby_2;  // +0x24 the slot's second moby
    uint8_t pad_28[0x4];
    uint32_t word_2c;  // +0x2c role unknown (slot 3: a glow moby)
    uint32_t button;  // +0x30 the button of the slot's item (a pad mask)
    int32_t delay;  // +0x34 the slot's delay before it closes
    int16_t timer_38;  // +0x38 the slot's timer
    uint8_t byte_3a;  // +0x3a role unknown (set: the slot keeps its own place)
    uint8_t byte_3b;  // +0x3b role unknown (a counter while the slot closes)
    uint8_t byte_3c;  // +0x3c role unknown
    uint8_t byte_3d;  // +0x3d role unknown (the timer's start)
    uint8_t pad_3e[0x2];
    int32_t word_40;  // +0x40 role unknown
    int32_t state;  // +0x44 the slot's state (2: in use)
    int32_t item;  // +0x48 the slot's item kind (slot 0: the item in hand)
    float float_4c;  // +0x4c role unknown
};
static_assert(sizeof(HeroSlot) == 0x50);
static_assert(offsetof(HeroSlot, pos) == 0x0);
static_assert(offsetof(HeroSlot, rot) == 0x10);
static_assert(offsetof(HeroSlot, moby) == 0x20);
static_assert(offsetof(HeroSlot, moby_2) == 0x24);
static_assert(offsetof(HeroSlot, word_2c) == 0x2c);
static_assert(offsetof(HeroSlot, button) == 0x30);
static_assert(offsetof(HeroSlot, delay) == 0x34);
static_assert(offsetof(HeroSlot, timer_38) == 0x38);
static_assert(offsetof(HeroSlot, byte_3a) == 0x3a);
static_assert(offsetof(HeroSlot, byte_3b) == 0x3b);
static_assert(offsetof(HeroSlot, byte_3c) == 0x3c);
static_assert(offsetof(HeroSlot, byte_3d) == 0x3d);
static_assert(offsetof(HeroSlot, word_40) == 0x40);
static_assert(offsetof(HeroSlot, state) == 0x44);
static_assert(offsetof(HeroSlot, item) == 0x48);
static_assert(offsetof(HeroSlot, float_4c) == 0x4c);

// The block, as the original lays it out.
struct Hero {
    Mat4 matrix;                 // +0x0000 his matrix (its first three rows are copied into his moby's matrix, +0xc0)
    Mat4 move_matrix;            // +0x0040 the matrix the stick's direction is seen through
    Vec4 pos;                    // +0x0080 his position
    Vec4 rot;                    // +0x0090 his rotation as Euler angles (z: the facing, his yaw)
    float rot_vel_x;             // +0x00a0 the spring velocity of rot.x
    float rot_vel_y;             // +0x00a4 the spring velocity of rot.y
    uint8_t pad_00a8[0x8];
    Vec4 vec_b0;                 // +0x00b0 role unknown
    Vec4 camera_focus;           // +0x00c0 the camera focus (his feet + 0.5 when within 4 of the ground, else his centre)
    Vec4 centre;                 // +0x00d0 his centre
    Vec4 move_vel;               // +0x00e0 the velocity of his walk (speed +0x194 along the facing)
    Vec4 vec_f0;                 // +0x00f0 role unknown
    Vec4 vel;                    // +0x0100 his velocity
    Vec4 vec_110;                // +0x0110 role unknown
    Vec4 vec_120;                // +0x0120 role unknown
    Vec4 move_vel_kept;          // +0x0130 a copy of the walk's velocity, made on skates
    Vec4 vec_140;                // +0x0140 role unknown
    Vec4 push_vel;               // +0x0150 a push added to the walk's velocity, its horizontal part reduced each frame
    float float_160;             // +0x0160 role unknown
    float float_164;             // +0x0164 role unknown
    float float_168;             // +0x0168 role unknown
    float float_16c;             // +0x016c role unknown
    Vec4 move_dir;               // +0x0170 the direction the yaw springs toward (seen through move_matrix)
    float target_yaw;            // +0x0180 the yaw he turns to
    float yaw_vel;               // +0x0184 the yaw spring's velocity
    float turn_rate;             // +0x0188 his turn rate (the yaw spring's rest)
    uint8_t pad_018c[0x4];
    float target_speed;          // +0x0190 the speed he moves toward
    float speed;                 // +0x0194 his speed
    int32_t state_frames;        // +0x0198 the frames spent in his state
    int32_t word_19c;            // +0x019c role unknown
    int32_t word_1a0;            // +0x01a0 role unknown
    int32_t anim_timer;          // +0x01a4 the timer a change of the hero moby's animation resets
    uint32_t word_1a8;           // +0x01a8 role unknown
    int32_t word_1ac;            // +0x01ac role unknown
    int16_t half_1b0;            // +0x01b0 role unknown
    int16_t half_1b2;            // +0x01b2 role unknown
    int32_t word_1b4;            // +0x01b4 role unknown
    int32_t word_1b8;            // +0x01b8 role unknown
    uint32_t item_frames;        // +0x01bc the frames with an item in hand
    int32_t word_1c0;            // +0x01c0 role unknown
    int32_t word_1c4;            // +0x01c4 role unknown
    int16_t half_1c8;            // +0x01c8 role unknown
    int16_t half_1ca;            // +0x01ca role unknown
    int32_t word_1cc;            // +0x01cc role unknown
    int32_t word_1d0;            // +0x01d0 role unknown
    int32_t word_1d4;            // +0x01d4 role unknown
    int16_t half_1d8;            // +0x01d8 role unknown
    int16_t half_1da;            // +0x01da role unknown
    int16_t half_1dc;            // +0x01dc role unknown
    int16_t half_1de;            // +0x01de role unknown
    int16_t half_1e0;            // +0x01e0 role unknown
    int16_t half_1e2;            // +0x01e2 role unknown
    int16_t half_1e4;            // +0x01e4 role unknown
    int16_t half_1e6;            // +0x01e6 role unknown
    int16_t half_1e8;            // +0x01e8 role unknown
    int16_t push_timer;          // +0x01ea the timer of the push off an edge point
    int16_t half_1ec;            // +0x01ec role unknown
    int16_t half_1ee;            // +0x01ee role unknown
    int16_t half_1f0;            // +0x01f0 role unknown
    int16_t half_1f2;            // +0x01f2 role unknown
    int16_t half_1f4;            // +0x01f4 role unknown
    int16_t half_1f6;            // +0x01f6 role unknown
    int16_t half_1f8;            // +0x01f8 role unknown
    uint8_t pad_01fa[0x6];
    Vec4 slope_normal;           // +0x0200 the normal of the slope he slides on
    Vec4 vec_210;                // +0x0210 role unknown
    float float_220;             // +0x0220 role unknown
    float float_224;             // +0x0224 role unknown
    float float_228;             // +0x0228 role unknown
    float float_22c;             // +0x022c role unknown
    float float_230;             // +0x0230 role unknown
    float radius;                // +0x0234 his radius
    float float_238;             // +0x0238 role unknown
    int32_t word_23c;            // +0x023c role unknown
    int32_t word_240;            // +0x0240 role unknown
    float push_speed;            // +0x0244 the speed of the push off an edge point
    float float_248;             // +0x0248 role unknown
    uint8_t pad_024c[0x4];
    float float_250;             // +0x0250 role unknown
    uint8_t byte_254;            // +0x0254 role unknown
    uint8_t byte_255;            // +0x0255 role unknown
    uint8_t pad_0256[0x1];
    uint8_t byte_257;            // +0x0257 role unknown
    float float_258;             // +0x0258 role unknown
    float float_25c;             // +0x025c role unknown
    int32_t word_260;            // +0x0260 role unknown
    uint8_t pad_0264[0xc];
    Vec4 ground_normal;          // +0x0270 his ground's normal
    Vec4 vec_280;                // +0x0280 role unknown
    Vec4 up;                     // +0x0290 his up axis
    Vec4 ground_point;           // +0x02a0 the ground probe's contact point
    Vec4 vec_2b0;                // +0x02b0 role unknown
    float floats_2c0[2];         // +0x02c0 role unknown (a height difference probed at each of his two sides)
    float floats_2c8[2];         // +0x02c8 role unknown (an angle probed at each of his two sides)
    float floats_2d0[2];         // +0x02d0 role unknown (an angle probed at each of his two sides)
    float ground_z;              // +0x02d8 his ground's height
    float float_2dc;             // +0x02dc role unknown
    float float_2e0;             // +0x02e0 role unknown
    float move_pitch;            // +0x02e4 the pitch of his walk
    float float_2e8;             // +0x02e8 role unknown
    float float_2ec;             // +0x02ec role unknown
    float water_z;               // +0x02f0 the height of the water he is in
    float float_2f4;             // +0x02f4 role unknown
    int32_t word_2f8;            // +0x02f8 role unknown
    int32_t word_2fc;            // +0x02fc role unknown
    int32_t word_300;            // +0x0300 role unknown
    float ground_z_vel;          // +0x0304 the height spring's velocity
    int16_t half_308;            // +0x0308 role unknown
    int16_t half_30a;            // +0x030a role unknown
    uint16_t half_30c;           // +0x030c role unknown
    int16_t half_30e;            // +0x030e role unknown
    Vec4 vec_310;                // +0x0310 role unknown
    Vec4 vec_320;                // +0x0320 role unknown
    Vec4 vec_330;                // +0x0330 role unknown
    uint8_t pad_0340[0x10];
    Vec4 carry_vel;              // +0x0350 a moving platform's carry velocity
    int32_t platform_moby;       // +0x0360 the moving platform he rides
    int32_t platform_latch;      // +0x0364 the platform ride flags (1: position latched, 2: rotation latched)
    uint8_t pad_0368[0x48];
    float float_3b0;             // +0x03b0 role unknown
    float float_3b4;             // +0x03b4 role unknown
    int16_t half_3b8;            // +0x03b8 role unknown
    uint8_t pad_03ba[0x2];
    int16_t half_3bc;            // +0x03bc role unknown
    int16_t half_3be;            // +0x03be role unknown
    uint8_t pad_03c0[0x10];
    int32_t word_3d0;            // +0x03d0 role unknown
    int32_t word_3d4;            // +0x03d4 role unknown
    float float_3d8;             // +0x03d8 role unknown
    float float_3dc;             // +0x03dc role unknown
    int32_t word_3e0;            // +0x03e0 role unknown
    int32_t word_3e4;            // +0x03e4 role unknown
    int32_t word_3e8;            // +0x03e8 role unknown
    int32_t word_3ec;            // +0x03ec role unknown
    float float_3f0;             // +0x03f0 role unknown
    float float_3f4;             // +0x03f4 role unknown
    float float_3f8;             // +0x03f8 role unknown
    uint8_t pad_03fc[0x4];
    Vec4 vec_400;                // +0x0400 role unknown
    float apex_z;                // +0x0410 the jump's apex height
    float float_414;             // +0x0414 role unknown
    int32_t word_418;            // +0x0418 role unknown
    int16_t half_41c;            // +0x041c role unknown
    int16_t half_41e;            // +0x041e role unknown
    int32_t word_420;            // +0x0420 role unknown
    float float_424;             // +0x0424 role unknown
    float float_428;             // +0x0428 role unknown
    float float_42c;             // +0x042c role unknown
    float float_430;             // +0x0430 role unknown
    float float_434;             // +0x0434 role unknown
    float float_438;             // +0x0438 role unknown
    float float_43c;             // +0x043c role unknown
    float float_440;             // +0x0440 role unknown
    float float_444;             // +0x0444 role unknown
    float float_448;             // +0x0448 role unknown
    int32_t word_44c;            // +0x044c role unknown
    int32_t word_450;            // +0x0450 role unknown
    float float_454;             // +0x0454 role unknown
    float float_458;             // +0x0458 role unknown
    float float_45c;             // +0x045c role unknown
    Vec4 vec_460;                // +0x0460 role unknown
    Vec4 vec_470;                // +0x0470 role unknown
    float float_480;             // +0x0480 role unknown
    float float_484;             // +0x0484 role unknown
    float float_488;             // +0x0488 role unknown
    float float_48c;             // +0x048c role unknown
    float float_490;             // +0x0490 role unknown
    float float_494;             // +0x0494 role unknown
    int16_t half_498;            // +0x0498 role unknown
    int16_t half_49a;            // +0x049a role unknown
    int16_t half_49c;            // +0x049c role unknown
    int16_t half_49e;            // +0x049e role unknown
    float float_4a0;             // +0x04a0 role unknown
    int16_t half_4a4;            // +0x04a4 role unknown
    int16_t half_4a6;            // +0x04a6 role unknown
    int16_t half_4a8;            // +0x04a8 role unknown
    int16_t half_4aa;            // +0x04aa role unknown
    int16_t half_4ac;            // +0x04ac role unknown
    uint8_t byte_4ae;            // +0x04ae role unknown
    uint8_t byte_4af;            // +0x04af role unknown
    float comet_gravity;         // +0x04b0 the comet strike's gravity
    uint8_t pad_04b4[0x4];
    float comet_dive;            // +0x04b8 the comet strike's dive flag
    int32_t word_4bc;            // +0x04bc role unknown
    float float_4c0;             // +0x04c0 role unknown
    int32_t word_4c4;            // +0x04c4 role unknown
    uint8_t pad_04c8[0x8];
    Vec4 vec_4d0;                // +0x04d0 role unknown
    float float_4e0;             // +0x04e0 role unknown
    float float_4e4;             // +0x04e4 role unknown
    int32_t word_4e8;            // +0x04e8 role unknown
    float float_4ec;             // +0x04ec role unknown
    float float_4f0;             // +0x04f0 role unknown
    uint32_t word_4f4;           // +0x04f4 role unknown
    int32_t word_4f8;            // +0x04f8 role unknown
    uint8_t pad_04fc[0x4];
    Vec4 vec_500;                // +0x0500 role unknown
    Vec4 vec_510;                // +0x0510 role unknown
    Vec4 vec_520;                // +0x0520 role unknown
    Vec4 vec_530;                // +0x0530 role unknown
    Vec4 vec_540;                // +0x0540 role unknown
    float float_550;             // +0x0550 role unknown
    float float_554;             // +0x0554 role unknown
    uint8_t pad_0558[0x8];
    int32_t word_560;            // +0x0560 role unknown
    int32_t word_564;            // +0x0564 role unknown
    float float_568;             // +0x0568 role unknown
    int32_t word_56c;            // +0x056c role unknown
    int32_t word_570;            // +0x0570 role unknown
    float rail_speed;            // +0x0574 his speed along the rail
    int32_t rail_step;           // +0x0578 the direction he steps along the rail
    float float_57c;             // +0x057c role unknown
    float float_580;             // +0x0580 role unknown
    int32_t word_584;            // +0x0584 role unknown
    float float_588;             // +0x0588 role unknown
    uint32_t rail_stance;        // +0x058c the grind's stance (added to the grind animation 0x31)
    int32_t word_590;            // +0x0590 role unknown
    uint32_t word_594;           // +0x0594 role unknown
    int32_t word_598;            // +0x0598 role unknown
    float float_59c;             // +0x059c role unknown
    int32_t word_5a0;            // +0x05a0 role unknown
    int32_t word_5a4;            // +0x05a4 role unknown
    int32_t rail_lean;           // +0x05a8 the side he leans to on the rail (-1: none)
    float float_5ac;             // +0x05ac role unknown
    float rail_base_speed;       // +0x05b0 the rail speed's base
    int32_t word_5b4;            // +0x05b4 role unknown
    int32_t word_5b8;            // +0x05b8 role unknown
    int16_t half_5bc;            // +0x05bc role unknown
    int16_t half_5be;            // +0x05be role unknown
    int32_t word_5c0;            // +0x05c0 role unknown
    int32_t word_5c4;            // +0x05c4 role unknown
    float float_5c8;             // +0x05c8 role unknown
    float float_5cc;             // +0x05cc role unknown
    float float_5d0;             // +0x05d0 role unknown
    float float_5d4;             // +0x05d4 role unknown
    uint32_t word_5d8;           // +0x05d8 role unknown
    float float_5dc;             // +0x05dc role unknown
    Vec4 vec_5e0;                // +0x05e0 role unknown
    int32_t word_5f0;            // +0x05f0 role unknown
    int32_t word_5f4;            // +0x05f4 role unknown
    float float_5f8;             // +0x05f8 role unknown
    int32_t word_5fc;            // +0x05fc role unknown
    int32_t path_leave_frames;   // +0x0600 the frames since he started to leave the path (+0x5f0)
    float path_speed;            // +0x0604 his speed along the path
    uint8_t pad_0608[0x4];
    int32_t word_60c;            // +0x060c role unknown
    float path_yaw;              // +0x0610 the path's direction, its yaw
    float path_pitch;            // +0x0614 the path's direction, its pitch
    float path_spring_speed;     // +0x0618 the spring speed that pulls him onto the path
    uint8_t pad_061c[0x24];
    Mat4 mat_640;                // +0x0640 role unknown
    Vec4 vec_680;                // +0x0680 role unknown
    float float_690;             // +0x0690 role unknown
    float float_694;             // +0x0694 role unknown
    int32_t stroke_timer;        // +0x0698 the paddle stroke's timer
    float float_69c;             // +0x069c role unknown
    int32_t word_6a0;            // +0x06a0 role unknown
    uint32_t word_6a4;           // +0x06a4 role unknown
    float float_6a8;             // +0x06a8 role unknown
    float float_6ac;             // +0x06ac role unknown
    float float_6b0;             // +0x06b0 role unknown
    float float_6b4;             // +0x06b4 role unknown
    uint8_t pad_06b8[0x18];
    float floats_6d0[3];         // +0x06d0 role unknown (three angles of a board trick, each kept within +-pi with a turn counted in +0x700)
    uint8_t pad_06dc[0x4];
    int32_t trick_flags[4];      // +0x06e0 the four board tricks' flags
    int32_t combo_tricks;        // +0x06f0 the tricks in the board's combo
    float float_6f4;             // +0x06f4 role unknown
    int32_t word_6f8;            // +0x06f8 role unknown
    int32_t word_6fc;            // +0x06fc role unknown
    int32_t words_700[3];        // +0x0700 role unknown (the turns counted on each of the three angles +0x6d0)
    int32_t trick_turns;         // +0x070c the board trick's turns, in 360ths of a flip
    uint32_t word_710;           // +0x0710 role unknown
    int32_t word_714;            // +0x0714 role unknown
    uint8_t pad_0718[0x8];
    Vec4 vec_720;                // +0x0720 role unknown
    uint8_t pad_0730[0x10];
    Vec4 vec_740;                // +0x0740 role unknown
    Vec4 vec_750;                // +0x0750 role unknown
    Vec4 vec_760;                // +0x0760 role unknown
    Vec4 vec_770;                // +0x0770 role unknown
    Vec4 vec_780;                // +0x0780 role unknown
    Vec4 vec_790;                // +0x0790 role unknown
    int16_t halves_7a0[8];       // +0x07a0 role unknown (a halfword per racer, read as its lap)
    int16_t halves_7b0[8];       // +0x07b0 role unknown (a halfword per racer, read as its waypoint)
    int16_t racer_places[8];     // +0x07c0 the racers' places
    float floats_7d0[32];        // +0x07d0 a ring of 32 floats (index +0x8b2, count +0x8b0)
    uint8_t pad_0850[0x4];
    float float_854;             // +0x0854 role unknown
    float float_858;             // +0x0858 role unknown
    float float_85c;             // +0x085c role unknown
    float float_860;             // +0x0860 role unknown
    int32_t race_boost;          // +0x0864 the race's boost
    float float_868;             // +0x0868 role unknown
    uint32_t board_moby;         // +0x086c his board, the moby attached to his hand
    int32_t word_870;            // +0x0870 role unknown
    float float_874;             // +0x0874 role unknown
    float float_878;             // +0x0878 role unknown
    float float_87c;             // +0x087c role unknown
    uint32_t word_880;           // +0x0880 role unknown
    int16_t half_884;            // +0x0884 role unknown
    int16_t half_886;            // +0x0886 role unknown
    int16_t half_888;            // +0x0888 role unknown
    int16_t half_88a;            // +0x088a role unknown
    uint8_t byte_88c;            // +0x088c role unknown
    uint8_t byte_88d;            // +0x088d role unknown
    uint8_t board_orbit;         // +0x088e set: the race camera orbits the board's point
    uint8_t byte_88f;            // +0x088f role unknown
    int32_t word_890;            // +0x0890 role unknown
    uint32_t race_frames;        // +0x0894 the race's frames
    int16_t half_898;            // +0x0898 role unknown
    int16_t lap;                 // +0x089a the lap of the race
    int16_t half_89c;            // +0x089c role unknown
    int16_t half_89e;            // +0x089e role unknown
    float float_8a0;             // +0x08a0 role unknown
    float float_8a4;             // +0x08a4 role unknown
    int32_t race_score;          // +0x08a8 the race's score
    int16_t half_8ac;            // +0x08ac role unknown
    uint8_t byte_8ae;            // +0x08ae role unknown
    uint8_t byte_8af;            // +0x08af role unknown
    int16_t half_8b0;            // +0x08b0 role unknown
    int16_t half_8b2;            // +0x08b2 role unknown
    uint32_t word_8b4;           // +0x08b4 role unknown
    float float_8b8;             // +0x08b8 role unknown
    int16_t half_8bc;            // +0x08bc role unknown
    int16_t half_8be;            // +0x08be role unknown
    int32_t race_place;          // +0x08c0 his place in the race
    int32_t boost_frames;        // +0x08c4 the board's boost frames
    int16_t half_8c8;            // +0x08c8 role unknown
    uint16_t half_8ca;           // +0x08ca role unknown
    int16_t half_8cc;            // +0x08cc role unknown
    uint8_t race_bolt;           // +0x08ce the race's bolt (carried or not)
    uint8_t byte_8cf;            // +0x08cf role unknown
    uint8_t pad_08d0[0x10];
    int32_t word_8e0;            // +0x08e0 role unknown
    float float_8e4;             // +0x08e4 role unknown
    float float_8e8;             // +0x08e8 role unknown
    float float_8ec;             // +0x08ec role unknown
    int32_t word_8f0;            // +0x08f0 role unknown
    int32_t word_8f4;            // +0x08f4 role unknown
    int16_t half_8f8;            // +0x08f8 role unknown
    uint8_t pad_08fa[0x2];
    float sink_speed;            // +0x08fc his sink speed under water
    int16_t half_900;            // +0x0900 role unknown
    int16_t half_902;            // +0x0902 role unknown
    uint16_t half_904;           // +0x0904 role unknown
    uint16_t half_906;           // +0x0906 role unknown
    uint16_t half_908;           // +0x0908 role unknown
    int16_t half_90a;            // +0x090a role unknown
    uint16_t half_90c;           // +0x090c role unknown
    int16_t half_90e;            // +0x090e role unknown
    int32_t word_910;            // +0x0910 role unknown
    int32_t word_914;            // +0x0914 role unknown
    uint8_t pad_0918[0x8];
    Vec4 stick_vec;              // +0x0920 the stick as a vector (stick_r, stick_a, stick_b as spherical angles)
    float stick_r;               // +0x0930 the stick's length
    float stick_b;               // +0x0934 the stick's second angle
    float stick_a;               // +0x0938 the stick's first angle
    uint8_t pad_093c[0x4];
    float float_940;             // +0x0940 role unknown
    float float_944;             // +0x0944 role unknown
    float tilt_0;                // +0x0948 the hero moby's first tilt (eased toward tilt_target_0)
    float tilt_1;                // +0x094c the hero moby's second tilt (eased toward tilt_target_1)
    float tilt_target_0;         // +0x0950 the first tilt's target
    float tilt_target_1;         // +0x0954 the second tilt's target
    uint8_t pad_0958[0x8];
    float reel_speed;            // +0x0960 the swingshot's reel speed
    uint32_t riding_moby;        // +0x0964 the moby of his riding states (a moby link)
    int32_t hook_clear;          // +0x0968 set when the picked hook point (class 0x2f6) has a clear line
    float reel_frames;           // +0x096c the frames left of the swingshot's pull
    float float_970;             // +0x0970 role unknown
    int32_t word_974;            // +0x0974 role unknown
    int32_t word_978;            // +0x0978 role unknown
    float rope_len;              // +0x097c the rope's length while he hangs below the hook
    float rope_len_target;       // +0x0980 the length the rope's length eases to
    float hook_score;            // +0x0984 the picked hook point's score
    int32_t word_988;            // +0x0988 role unknown
    uint8_t pad_098c[0x4];
    uint32_t word_990;           // +0x0990 role unknown
    uint32_t riding_moby_2;      // +0x0994 the second moby of his riding states (a moby link)
    float target_score;          // +0x0998 the picked target's score (class 0x323)
    int16_t half_99c;            // +0x099c role unknown
    int16_t target_clear;        // +0x099e set when the picked target (class 0x323) is in reach with a clear line
    float swing_rope_rest;       // +0x09a0 the length the swing's rope springs to
    float swing_rope_len;        // +0x09a4 the swing's rope length
    float float_9a8;             // +0x09a8 role unknown
    float float_9ac;             // +0x09ac role unknown
    float float_9b0;             // +0x09b0 role unknown
    float swing_push;            // +0x09b4 the swing's push
    float float_9b8;             // +0x09b8 role unknown
    int16_t half_9bc;            // +0x09bc role unknown
    int16_t half_9be;            // +0x09be role unknown
    uint8_t pad_09c0[0x4];
    float float_9c4;             // +0x09c4 role unknown
    float float_9c8;             // +0x09c8 role unknown
    float float_9cc;             // +0x09cc role unknown
    float carry_heading;         // +0x09d0 his heading along the path that carries him
    float float_9d4;             // +0x09d4 role unknown
    uint8_t pad_09d8[0x4];
    float carry_speed;           // +0x09dc his speed along the path that carries him (eases toward the path's)
    float carry_pull;            // +0x09e0 the pull toward the path that carries him (sprung)
    float float_9e4;             // +0x09e4 role unknown
    float float_9e8;             // +0x09e8 role unknown
    uint8_t pad_09ec[0x4];
    Vec4 vec_9f0;                // +0x09f0 role unknown
    Vec4 vec_a00;                // +0x0a00 role unknown
    Vec4 vec_a10;                // +0x0a10 role unknown
    Vec4 vec_a20;                // +0x0a20 role unknown
    uint8_t pad_0a30[0x20];
    uint32_t word_a50;           // +0x0a50 role unknown
    int32_t word_a54;            // +0x0a54 role unknown
    int32_t word_a58;            // +0x0a58 role unknown
    float float_a5c;             // +0x0a5c role unknown
    int32_t word_a60;            // +0x0a60 role unknown
    int32_t swing_hit;           // +0x0a64 the hit sound played once per swing
    float hop_heading;           // +0x0a68 the hop's heading
    float float_a6c;             // +0x0a6c role unknown
    float float_a70;             // +0x0a70 role unknown
    float float_a74;             // +0x0a74 role unknown
    float float_a78;             // +0x0a78 role unknown
    int32_t word_a7c;            // +0x0a7c role unknown
    int32_t word_a80;            // +0x0a80 role unknown
    uint32_t ridden_moby;        // +0x0a84 the moby he rides in a special mode
    uint32_t rider_moby;         // +0x0a88 the rider moby attached to him
    uint32_t extra_moby;         // +0x0a8c a special mode's extra moby
    float anim_speed;            // +0x0a90 his animation's speed
    float anim_rate;             // +0x0a94 his animation's rate
    int32_t anim_flags;          // +0x0a98 his animation's flags (bit 1: the looping table wraps)
    int32_t word_a9c;            // +0x0a9c role unknown
    uint32_t scripted_rate_row;  // +0x0aa0 the row of the hero moby's scripted rate (table 0x17bdf0)
    uint32_t scripted_rate_step; // +0x0aa4 the step of the hero moby's scripted rate
    float anim_pos;              // +0x0aa8 the position in the looping table
    float anim_window;           // +0x0aac the looping table's window
    int32_t word_ab0;            // +0x0ab0 role unknown
    int32_t anim_set;            // +0x0ab4 his animation set (0x1a: the dizzy idle)
    int32_t word_ab8;            // +0x0ab8 role unknown
    uint8_t pad_0abc[0x244];
    uint32_t anim_layers[2];     // +0x0d00 his two animation layers' records
    uint32_t hand_layers[2];     // +0x0d08 the hand animation layers
    uint32_t word_d10;           // +0x0d10 role unknown
    int32_t word_d14;            // +0x0d14 role unknown
    uint8_t pad_0d18[0x8];
    float float_d20;             // +0x0d20 role unknown
    uint8_t pad_0d24[0x2cc];
    int32_t event_active;        // +0x0ff0 a random event runs
    int32_t event_time;          // +0x0ff4 the time of the next random event
    int32_t event_range;         // +0x0ff8 the random events' interval
    int16_t half_ffc;            // +0x0ffc role unknown
    int16_t half_ffe;            // +0x0ffe role unknown
    uint8_t pad_1000[0x4];
    float float_1004;            // +0x1004 role unknown
    float float_1008;            // +0x1008 role unknown
    uint8_t pad_100c[0x4];
    int32_t word_1010;           // +0x1010 role unknown
    float float_1014;            // +0x1014 role unknown
    float float_1018;            // +0x1018 role unknown
    uint8_t pad_101c[0x4];
    Vec4 fidget_angles[4];       // +0x1020 the idle fidgets' random angles (y and z of each)
    int32_t fidget_timers[4];    // +0x1060 the idle fidgets' timers
    HeroSlot slots[7];           // +0x1070 the slots: a moby each, the item kind at +0x48 (slot 0's: the item in hand)
    float float_12a0;            // +0x12a0 role unknown
    float float_12a4;            // +0x12a4 role unknown
    int32_t word_12a8;           // +0x12a8 role unknown
    int16_t half_12ac;           // +0x12ac role unknown
    uint16_t half_12ae;          // +0x12ae role unknown
    uint32_t word_12b0;          // +0x12b0 role unknown
    uint8_t pad_12b4[0x4];
    uint32_t word_12b8;          // +0x12b8 role unknown
    float float_12bc;            // +0x12bc role unknown
    uint8_t pad_12c0[0x20];
    int16_t half_12e0;           // +0x12e0 role unknown
    uint8_t swinging;            // +0x12e2 he swings
    uint8_t byte_12e3;           // +0x12e3 role unknown
    uint8_t byte_12e4;           // +0x12e4 role unknown
    uint8_t byte_12e5;           // +0x12e5 role unknown
    uint8_t lava;                // +0x12e6 the surface under him is lava (kind 3)
    uint8_t byte_12e7;           // +0x12e7 role unknown
    uint8_t byte_12e8;           // +0x12e8 role unknown
    uint8_t byte_12e9;           // +0x12e9 role unknown
    uint8_t byte_12ea;           // +0x12ea role unknown
    uint8_t quicksand;           // +0x12eb the surface under him is quicksand (kind 0xb)
    uint8_t byte_12ec;           // +0x12ec role unknown
    uint8_t byte_12ed;           // +0x12ed role unknown
    uint8_t byte_12ee;           // +0x12ee role unknown
    uint8_t pad_12ef[0x301];
    uint32_t ship_moby;          // +0x15f0 the ship he flies (a moby link)
    int16_t half_15f4;           // +0x15f4 role unknown
    uint8_t ship_ammo;           // +0x15f6 his ship's missiles loaded
    uint8_t ship_ammo_max;       // +0x15f7 his ship's missiles at most
    uint8_t byte_15f8;           // +0x15f8 role unknown
    uint8_t byte_15f9;           // +0x15f9 role unknown
    uint8_t byte_15fa;           // +0x15fa role unknown
    uint8_t byte_15fb;           // +0x15fb role unknown
    float ship_shield;           // +0x15fc his ship's shield (the HUD's health)
    float ship_shield_max;       // +0x1600 his ship's shield at most
    float float_1604;            // +0x1604 role unknown
    float float_1608;            // +0x1608 role unknown
    int16_t half_160c;           // +0x160c role unknown
    uint8_t byte_160e;           // +0x160e role unknown
    uint8_t byte_160f;           // +0x160f role unknown
    uint8_t pad_1610[0x4];
    uint32_t word_1614;          // +0x1614 role unknown
    uint8_t pad_1618[0x8];
    uint32_t moby_2;             // +0x1620 a second moby (a moby link)
    uint32_t word_1624;          // +0x1624 role unknown
    float float_1628;            // +0x1628 role unknown
    float float_162c;            // +0x162c role unknown
    int32_t word_1630;           // +0x1630 role unknown
    int16_t camera_request;      // +0x1634 a special mode's camera request
    int16_t half_1636;           // +0x1636 role unknown
    uint8_t pad_1638[0x8];
    Vec4 walk_target;            // +0x1640 the point he walks to (state 0x65)
    int32_t word_1650;           // +0x1650 role unknown
    uint8_t pad_1654[0xc];
    int32_t bounces;             // +0x1660 the count of consecutive bounces (state 0x69)
    uint8_t pad_1664[0x148];
    int32_t word_17ac;           // +0x17ac role unknown
    uint8_t pad_17b0[0x1e0];
    int16_t half_1990;           // +0x1990 role unknown
    uint8_t pad_1992[0x2];
    float float_1994;            // +0x1994 role unknown
    float float_1998;            // +0x1998 role unknown
    float float_199c;            // +0x199c role unknown
    uint8_t pad_19a0[0x94];
    float float_1a34;            // +0x1a34 role unknown
    uint8_t pad_1a38[0x8];
    int16_t half_1a40;           // +0x1a40 role unknown
    uint8_t pad_1a42[0x2];
    float float_1a44;            // +0x1a44 role unknown
    float float_1a48;            // +0x1a48 role unknown
    uint8_t pad_1a4c[0x98];
    float float_1ae4;            // +0x1ae4 role unknown
    uint8_t pad_1ae8[0x8];
    int16_t half_1af0;           // +0x1af0 role unknown
    uint8_t pad_1af2[0x2];
    float float_1af4;            // +0x1af4 role unknown
    float float_1af8;            // +0x1af8 role unknown
    uint8_t pad_1afc[0x4];
    Vec4 pos_ring[32];           // +0x1b00 a ring of 32 of his positions (index +0x21b0, count +0x21b4), stepped back through by the collision resolve
    Vec4 cutscene_pos;           // +0x1d00 his position kept for a cutscene
    Vec4 cutscene_rot;           // +0x1d10 his rotation kept for a cutscene
    Vec4 stick_move;             // +0x1d20 the move vector from the stick
    Vec4 vec_1d30;               // +0x1d30 role unknown
    uint8_t pad_1d40[0x8];
    float float_1d48;            // +0x1d48 role unknown
    uint8_t pad_1d4c[0x4];
    Vec4 glow_points[3];         // +0x1d50 the three glows' points (item mode 3)
    Vec4 vec_1d80;               // +0x1d80 role unknown
    uint8_t pad_1d90[0x1];
    uint8_t byte_1d91;           // +0x1d91 role unknown
    uint8_t pad_1d92[0xe];
    Vec4 vec_1da0;               // +0x1da0 role unknown
    uint8_t pad_1db0[0x20];
    Vec4 queue_vec[8];           // +0x1dd0 the queue's vectors
    uint32_t queue_word[8];      // +0x1e50 the queue's words
    float queue_a[8];            // +0x1e70 the queue's first floats
    float queue_b[8];            // +0x1e90 the queue's second floats
    int16_t queue_count;         // +0x1eb0 the queue's count
    int16_t queued_once;         // +0x1eb2 the hero moby queued once
    uint8_t pad_1eb4[0xc];
    int32_t word_1ec0;           // +0x1ec0 role unknown
    float float_1ec4;            // +0x1ec4 role unknown
    float float_1ec8;            // +0x1ec8 role unknown
    float float_1ecc;            // +0x1ecc role unknown
    uint32_t word_1ed0;          // +0x1ed0 role unknown
    uint32_t word_1ed4;          // +0x1ed4 role unknown
    uint32_t word_1ed8;          // +0x1ed8 role unknown
    float float_1edc;            // +0x1edc role unknown
    float float_1ee0;            // +0x1ee0 role unknown
    float float_1ee4;            // +0x1ee4 role unknown
    float float_1ee8;            // +0x1ee8 role unknown
    uint8_t pad_1eec[0x4];
    float float_1ef0;            // +0x1ef0 role unknown
    uint8_t pad_1ef4[0x8];
    float float_1efc;            // +0x1efc role unknown
    float float_1f00;            // +0x1f00 role unknown
    float float_1f04;            // +0x1f04 role unknown
    uint32_t word_1f08;          // +0x1f08 role unknown
    uint8_t pad_1f0c[0x4];
    Vec4 vec_1f10;               // +0x1f10 role unknown
    uint32_t word_1f20;          // +0x1f20 role unknown
    uint32_t word_1f24;          // +0x1f24 role unknown
    uint32_t word_1f28;          // +0x1f28 role unknown
    float float_1f2c;            // +0x1f2c role unknown
    float float_1f30;            // +0x1f30 role unknown
    float float_1f34;            // +0x1f34 role unknown
    float float_1f38;            // +0x1f38 role unknown
    uint8_t byte_1f3c;           // +0x1f3c role unknown
    uint8_t byte_1f3d;           // +0x1f3d role unknown
    uint8_t byte_1f3e;           // +0x1f3e role unknown
    uint8_t byte_1f3f;           // +0x1f3f role unknown
    uint32_t word_1f40;          // +0x1f40 role unknown
    float float_1f44;            // +0x1f44 role unknown
    float float_1f48;            // +0x1f48 role unknown
    float float_1f4c;            // +0x1f4c role unknown
    uint8_t pad_1f50[0x90];
    int32_t word_1fe0;           // +0x1fe0 role unknown
    uint8_t pad_1fe4[0x10];
    uint8_t drone_turn;          // +0x1ff4 the drones' turn counter this frame
    uint8_t byte_1ff5;           // +0x1ff5 role unknown
    uint8_t drone_count;         // +0x1ff6 the number of drones
    uint8_t drones_alive;        // +0x1ff7 how many of the drones are not dying
    float swarm_spin;            // +0x1ff8 the drone swarm's spin
    uint32_t swarm_targets[9];   // +0x1ffc the drone swarm's targets taken
    uint32_t swarm_drones[6];    // +0x2020 the drone swarm's drones (each one's index in its pvar +0x54)
    uint8_t pad_2038[0x8];
    int32_t word_2040;           // +0x2040 role unknown
    float float_2044;            // +0x2044 role unknown
    int32_t word_2048;           // +0x2048 role unknown
    uint8_t pad_204c[0x4];
    uint32_t suck_slots[10];     // +0x2050 the Suck Cannon's slots: the mobys it holds (5, or 10 with the gold cannon)
    int32_t word_2078;           // +0x2078 role unknown
    uint32_t word_207c;          // +0x207c role unknown
    uint32_t moby;               // +0x2080 his moby (a moby link)
    int32_t state;               // +0x2084 his state
    int32_t word_2088;           // +0x2088 role unknown
    int32_t substate;            // +0x208c his sub-state
    int32_t prev_state;          // +0x2090 his previous state
    int32_t word_2094;           // +0x2094 role unknown
    int32_t word_2098;           // +0x2098 role unknown
    int32_t word_209c;           // +0x209c role unknown
    int32_t word_20a0;           // +0x20a0 role unknown
    uint8_t form;                // +0x20a4 his form (1: Clank)
    uint8_t byte_20a5;           // +0x20a5 role unknown
    uint8_t byte_20a6;           // +0x20a6 role unknown
    uint8_t byte_20a7;           // +0x20a7 role unknown
    uint8_t holds;               // +0x20a8 he holds a moby
    uint8_t byte_20a9;           // +0x20a9 role unknown
    uint8_t holds_2;             // +0x20aa he holds a moby (the second flag)
    uint8_t byte_20ab;           // +0x20ab role unknown
    uint8_t byte_20ac;           // +0x20ac role unknown
    uint8_t byte_20ad;           // +0x20ad role unknown
    uint8_t item_hidden;         // +0x20ae the item in hand hidden
    uint8_t byte_20af;           // +0x20af role unknown
    uint8_t byte_20b0;           // +0x20b0 role unknown
    uint8_t respawn;             // +0x20b1 the respawn flag (set when he is lost or leaves the map)
    uint8_t byte_20b2;           // +0x20b2 role unknown
    uint8_t move_mode;           // +0x20b3 his move mode
    uint8_t short_bursts;        // +0x20b4 the Pyrocitor's short bursts counted (the third shows a help message)
    uint8_t byte_20b5;           // +0x20b5 role unknown
    uint8_t pad_20b6[0x2];
    int32_t slot_requests[7];    // +0x20b8 the slots' requested item kinds
    int32_t slot_kinds[7];       // +0x20d4 the slots' item kinds
    int32_t slot_words_20f0[7];  // +0x20f0 role unknown (a word per slot)
    int32_t slot_words_210c[7];  // +0x210c role unknown (a word per slot)
    float ring[32];              // +0x2128 a ring of 32 floats
    int32_t ring_index;          // +0x21a8 the float ring's write index
    int32_t ring_count;          // +0x21ac the float ring's fill count
    int32_t word_21b0;           // +0x21b0 role unknown
    int32_t word_21b4;           // +0x21b4 role unknown
    int32_t word_21b8;           // +0x21b8 role unknown
    int32_t word_21bc;           // +0x21bc role unknown
    int32_t word_21c0;           // +0x21c0 role unknown
    uint8_t cheat_ring[16];      // +0x21c4 the cheat input's ring of move codes
    int32_t cheat_index;         // +0x21d4 the cheat ring's index
    int16_t delayed_sounds[32];  // +0x21d8 the 8 delayed sounds (four halfwords each: active, a, b, c)
    int32_t held_slots[8];       // +0x2218 the 8 held sound slots (-1: none)
    uint32_t held_owners[8];     // +0x2238 the held slots' owners (0: his moby)
    uint8_t pad_2258[0x18];
    int32_t word_2270;           // +0x2270 role unknown
    uint32_t look_target;        // +0x2274 the look target of his head
    uint32_t attached_moby;      // +0x2278 the moby attached to his animation (the first of a pair, +0x227c the second)
    uint32_t word_227c;          // +0x227c role unknown
    uint32_t attacker;           // +0x2280 the moby that last hit him
    int32_t word_2284;           // +0x2284 role unknown
    float float_2288;            // +0x2288 role unknown
    float float_228c;            // +0x228c role unknown
    float float_2290;            // +0x2290 role unknown
    uint32_t word_2294;          // +0x2294 role unknown
    int32_t word_2298;           // +0x2298 role unknown
    float stick_tilt;            // +0x229c the stick's tilt
    int32_t word_22a0;           // +0x22a0 role unknown
    float float_22a4;            // +0x22a4 role unknown
    int32_t health;              // +0x22a8 his health
    uint32_t word_22ac;          // +0x22ac role unknown
    int16_t half_22b0;           // +0x22b0 role unknown
    int16_t half_22b2;           // +0x22b2 role unknown
    int32_t word_22b4;           // +0x22b4 role unknown
    float float_22b8;            // +0x22b8 role unknown
    uint8_t pad_22bc[0x4];
    uint32_t word_22c0;          // +0x22c0 role unknown
    int32_t word_22c4;           // +0x22c4 role unknown
    int16_t leaning;             // +0x22c8 he leans against a wall
    uint8_t byte_22ca;           // +0x22ca role unknown
    uint8_t byte_22cb;           // +0x22cb role unknown
    int16_t entry_state;         // +0x22cc the state a special mode is entered from
    int16_t half_22ce;           // +0x22ce role unknown
    uint8_t pad_22d0[0x2];
    int16_t half_22d2;           // +0x22d2 role unknown
    int16_t half_22d4;           // +0x22d4 role unknown
    int16_t half_22d6;           // +0x22d6 role unknown
    int16_t half_22d8;           // +0x22d8 role unknown
    int16_t half_22da;           // +0x22da role unknown
    int16_t scale_index;         // +0x22dc the scale curve's index
    int16_t half_22de;           // +0x22de role unknown
    int16_t half_22e0;           // +0x22e0 role unknown
    uint8_t pad_22e2[0x2];
    int32_t glow_colour;         // +0x22e4 the three glows' colour (item mode 3)
    float glow_phase_0;          // +0x22e8 the first weapon glow moby's phase angle
    float glow_phase_1;          // +0x22ec the second weapon glow moby's phase angle
    float glow_phase_2;          // +0x22f0 the third weapon glow moby's phase angle
    int32_t word_22f4;           // +0x22f4 role unknown
    uint32_t tint;               // +0x22f8 his tint
    int16_t half_22fc;           // +0x22fc role unknown
    int16_t half_22fe;           // +0x22fe role unknown
    uint32_t word_2300;          // +0x2300 role unknown
    uint8_t pad_2304[0xc];
};
static_assert(sizeof(Hero) == 0x2310);
static_assert(offsetof(Hero, matrix) == 0x0);
static_assert(offsetof(Hero, move_matrix) == 0x40);
static_assert(offsetof(Hero, pos) == 0x80);
static_assert(offsetof(Hero, rot) == 0x90);
static_assert(offsetof(Hero, rot_vel_x) == 0xa0);
static_assert(offsetof(Hero, rot_vel_y) == 0xa4);
static_assert(offsetof(Hero, vec_b0) == 0xb0);
static_assert(offsetof(Hero, camera_focus) == 0xc0);
static_assert(offsetof(Hero, centre) == 0xd0);
static_assert(offsetof(Hero, move_vel) == 0xe0);
static_assert(offsetof(Hero, vec_f0) == 0xf0);
static_assert(offsetof(Hero, vel) == 0x100);
static_assert(offsetof(Hero, vec_110) == 0x110);
static_assert(offsetof(Hero, vec_120) == 0x120);
static_assert(offsetof(Hero, move_vel_kept) == 0x130);
static_assert(offsetof(Hero, vec_140) == 0x140);
static_assert(offsetof(Hero, push_vel) == 0x150);
static_assert(offsetof(Hero, float_160) == 0x160);
static_assert(offsetof(Hero, float_164) == 0x164);
static_assert(offsetof(Hero, float_168) == 0x168);
static_assert(offsetof(Hero, float_16c) == 0x16c);
static_assert(offsetof(Hero, move_dir) == 0x170);
static_assert(offsetof(Hero, target_yaw) == 0x180);
static_assert(offsetof(Hero, yaw_vel) == 0x184);
static_assert(offsetof(Hero, turn_rate) == 0x188);
static_assert(offsetof(Hero, target_speed) == 0x190);
static_assert(offsetof(Hero, speed) == 0x194);
static_assert(offsetof(Hero, state_frames) == 0x198);
static_assert(offsetof(Hero, word_19c) == 0x19c);
static_assert(offsetof(Hero, word_1a0) == 0x1a0);
static_assert(offsetof(Hero, anim_timer) == 0x1a4);
static_assert(offsetof(Hero, word_1a8) == 0x1a8);
static_assert(offsetof(Hero, word_1ac) == 0x1ac);
static_assert(offsetof(Hero, half_1b0) == 0x1b0);
static_assert(offsetof(Hero, half_1b2) == 0x1b2);
static_assert(offsetof(Hero, word_1b4) == 0x1b4);
static_assert(offsetof(Hero, word_1b8) == 0x1b8);
static_assert(offsetof(Hero, item_frames) == 0x1bc);
static_assert(offsetof(Hero, word_1c0) == 0x1c0);
static_assert(offsetof(Hero, word_1c4) == 0x1c4);
static_assert(offsetof(Hero, half_1c8) == 0x1c8);
static_assert(offsetof(Hero, half_1ca) == 0x1ca);
static_assert(offsetof(Hero, word_1cc) == 0x1cc);
static_assert(offsetof(Hero, word_1d0) == 0x1d0);
static_assert(offsetof(Hero, word_1d4) == 0x1d4);
static_assert(offsetof(Hero, half_1d8) == 0x1d8);
static_assert(offsetof(Hero, half_1da) == 0x1da);
static_assert(offsetof(Hero, half_1dc) == 0x1dc);
static_assert(offsetof(Hero, half_1de) == 0x1de);
static_assert(offsetof(Hero, half_1e0) == 0x1e0);
static_assert(offsetof(Hero, half_1e2) == 0x1e2);
static_assert(offsetof(Hero, half_1e4) == 0x1e4);
static_assert(offsetof(Hero, half_1e6) == 0x1e6);
static_assert(offsetof(Hero, half_1e8) == 0x1e8);
static_assert(offsetof(Hero, push_timer) == 0x1ea);
static_assert(offsetof(Hero, half_1ec) == 0x1ec);
static_assert(offsetof(Hero, half_1ee) == 0x1ee);
static_assert(offsetof(Hero, half_1f0) == 0x1f0);
static_assert(offsetof(Hero, half_1f2) == 0x1f2);
static_assert(offsetof(Hero, half_1f4) == 0x1f4);
static_assert(offsetof(Hero, half_1f6) == 0x1f6);
static_assert(offsetof(Hero, half_1f8) == 0x1f8);
static_assert(offsetof(Hero, slope_normal) == 0x200);
static_assert(offsetof(Hero, vec_210) == 0x210);
static_assert(offsetof(Hero, float_220) == 0x220);
static_assert(offsetof(Hero, float_224) == 0x224);
static_assert(offsetof(Hero, float_228) == 0x228);
static_assert(offsetof(Hero, float_22c) == 0x22c);
static_assert(offsetof(Hero, float_230) == 0x230);
static_assert(offsetof(Hero, radius) == 0x234);
static_assert(offsetof(Hero, float_238) == 0x238);
static_assert(offsetof(Hero, word_23c) == 0x23c);
static_assert(offsetof(Hero, word_240) == 0x240);
static_assert(offsetof(Hero, push_speed) == 0x244);
static_assert(offsetof(Hero, float_248) == 0x248);
static_assert(offsetof(Hero, float_250) == 0x250);
static_assert(offsetof(Hero, byte_254) == 0x254);
static_assert(offsetof(Hero, byte_255) == 0x255);
static_assert(offsetof(Hero, byte_257) == 0x257);
static_assert(offsetof(Hero, float_258) == 0x258);
static_assert(offsetof(Hero, float_25c) == 0x25c);
static_assert(offsetof(Hero, word_260) == 0x260);
static_assert(offsetof(Hero, ground_normal) == 0x270);
static_assert(offsetof(Hero, vec_280) == 0x280);
static_assert(offsetof(Hero, up) == 0x290);
static_assert(offsetof(Hero, ground_point) == 0x2a0);
static_assert(offsetof(Hero, vec_2b0) == 0x2b0);
static_assert(offsetof(Hero, floats_2c0) == 0x2c0);
static_assert(offsetof(Hero, floats_2c8) == 0x2c8);
static_assert(offsetof(Hero, floats_2d0) == 0x2d0);
static_assert(offsetof(Hero, ground_z) == 0x2d8);
static_assert(offsetof(Hero, float_2dc) == 0x2dc);
static_assert(offsetof(Hero, float_2e0) == 0x2e0);
static_assert(offsetof(Hero, move_pitch) == 0x2e4);
static_assert(offsetof(Hero, float_2e8) == 0x2e8);
static_assert(offsetof(Hero, float_2ec) == 0x2ec);
static_assert(offsetof(Hero, water_z) == 0x2f0);
static_assert(offsetof(Hero, float_2f4) == 0x2f4);
static_assert(offsetof(Hero, word_2f8) == 0x2f8);
static_assert(offsetof(Hero, word_2fc) == 0x2fc);
static_assert(offsetof(Hero, word_300) == 0x300);
static_assert(offsetof(Hero, ground_z_vel) == 0x304);
static_assert(offsetof(Hero, half_308) == 0x308);
static_assert(offsetof(Hero, half_30a) == 0x30a);
static_assert(offsetof(Hero, half_30c) == 0x30c);
static_assert(offsetof(Hero, half_30e) == 0x30e);
static_assert(offsetof(Hero, vec_310) == 0x310);
static_assert(offsetof(Hero, vec_320) == 0x320);
static_assert(offsetof(Hero, vec_330) == 0x330);
static_assert(offsetof(Hero, carry_vel) == 0x350);
static_assert(offsetof(Hero, platform_moby) == 0x360);
static_assert(offsetof(Hero, platform_latch) == 0x364);
static_assert(offsetof(Hero, float_3b0) == 0x3b0);
static_assert(offsetof(Hero, float_3b4) == 0x3b4);
static_assert(offsetof(Hero, half_3b8) == 0x3b8);
static_assert(offsetof(Hero, half_3bc) == 0x3bc);
static_assert(offsetof(Hero, half_3be) == 0x3be);
static_assert(offsetof(Hero, word_3d0) == 0x3d0);
static_assert(offsetof(Hero, word_3d4) == 0x3d4);
static_assert(offsetof(Hero, float_3d8) == 0x3d8);
static_assert(offsetof(Hero, float_3dc) == 0x3dc);
static_assert(offsetof(Hero, word_3e0) == 0x3e0);
static_assert(offsetof(Hero, word_3e4) == 0x3e4);
static_assert(offsetof(Hero, word_3e8) == 0x3e8);
static_assert(offsetof(Hero, word_3ec) == 0x3ec);
static_assert(offsetof(Hero, float_3f0) == 0x3f0);
static_assert(offsetof(Hero, float_3f4) == 0x3f4);
static_assert(offsetof(Hero, float_3f8) == 0x3f8);
static_assert(offsetof(Hero, vec_400) == 0x400);
static_assert(offsetof(Hero, apex_z) == 0x410);
static_assert(offsetof(Hero, float_414) == 0x414);
static_assert(offsetof(Hero, word_418) == 0x418);
static_assert(offsetof(Hero, half_41c) == 0x41c);
static_assert(offsetof(Hero, half_41e) == 0x41e);
static_assert(offsetof(Hero, word_420) == 0x420);
static_assert(offsetof(Hero, float_424) == 0x424);
static_assert(offsetof(Hero, float_428) == 0x428);
static_assert(offsetof(Hero, float_42c) == 0x42c);
static_assert(offsetof(Hero, float_430) == 0x430);
static_assert(offsetof(Hero, float_434) == 0x434);
static_assert(offsetof(Hero, float_438) == 0x438);
static_assert(offsetof(Hero, float_43c) == 0x43c);
static_assert(offsetof(Hero, float_440) == 0x440);
static_assert(offsetof(Hero, float_444) == 0x444);
static_assert(offsetof(Hero, float_448) == 0x448);
static_assert(offsetof(Hero, word_44c) == 0x44c);
static_assert(offsetof(Hero, word_450) == 0x450);
static_assert(offsetof(Hero, float_454) == 0x454);
static_assert(offsetof(Hero, float_458) == 0x458);
static_assert(offsetof(Hero, float_45c) == 0x45c);
static_assert(offsetof(Hero, vec_460) == 0x460);
static_assert(offsetof(Hero, vec_470) == 0x470);
static_assert(offsetof(Hero, float_480) == 0x480);
static_assert(offsetof(Hero, float_484) == 0x484);
static_assert(offsetof(Hero, float_488) == 0x488);
static_assert(offsetof(Hero, float_48c) == 0x48c);
static_assert(offsetof(Hero, float_490) == 0x490);
static_assert(offsetof(Hero, float_494) == 0x494);
static_assert(offsetof(Hero, half_498) == 0x498);
static_assert(offsetof(Hero, half_49a) == 0x49a);
static_assert(offsetof(Hero, half_49c) == 0x49c);
static_assert(offsetof(Hero, half_49e) == 0x49e);
static_assert(offsetof(Hero, float_4a0) == 0x4a0);
static_assert(offsetof(Hero, half_4a4) == 0x4a4);
static_assert(offsetof(Hero, half_4a6) == 0x4a6);
static_assert(offsetof(Hero, half_4a8) == 0x4a8);
static_assert(offsetof(Hero, half_4aa) == 0x4aa);
static_assert(offsetof(Hero, half_4ac) == 0x4ac);
static_assert(offsetof(Hero, byte_4ae) == 0x4ae);
static_assert(offsetof(Hero, byte_4af) == 0x4af);
static_assert(offsetof(Hero, comet_gravity) == 0x4b0);
static_assert(offsetof(Hero, comet_dive) == 0x4b8);
static_assert(offsetof(Hero, word_4bc) == 0x4bc);
static_assert(offsetof(Hero, float_4c0) == 0x4c0);
static_assert(offsetof(Hero, word_4c4) == 0x4c4);
static_assert(offsetof(Hero, vec_4d0) == 0x4d0);
static_assert(offsetof(Hero, float_4e0) == 0x4e0);
static_assert(offsetof(Hero, float_4e4) == 0x4e4);
static_assert(offsetof(Hero, word_4e8) == 0x4e8);
static_assert(offsetof(Hero, float_4ec) == 0x4ec);
static_assert(offsetof(Hero, float_4f0) == 0x4f0);
static_assert(offsetof(Hero, word_4f4) == 0x4f4);
static_assert(offsetof(Hero, word_4f8) == 0x4f8);
static_assert(offsetof(Hero, vec_500) == 0x500);
static_assert(offsetof(Hero, vec_510) == 0x510);
static_assert(offsetof(Hero, vec_520) == 0x520);
static_assert(offsetof(Hero, vec_530) == 0x530);
static_assert(offsetof(Hero, vec_540) == 0x540);
static_assert(offsetof(Hero, float_550) == 0x550);
static_assert(offsetof(Hero, float_554) == 0x554);
static_assert(offsetof(Hero, word_560) == 0x560);
static_assert(offsetof(Hero, word_564) == 0x564);
static_assert(offsetof(Hero, float_568) == 0x568);
static_assert(offsetof(Hero, word_56c) == 0x56c);
static_assert(offsetof(Hero, word_570) == 0x570);
static_assert(offsetof(Hero, rail_speed) == 0x574);
static_assert(offsetof(Hero, rail_step) == 0x578);
static_assert(offsetof(Hero, float_57c) == 0x57c);
static_assert(offsetof(Hero, float_580) == 0x580);
static_assert(offsetof(Hero, word_584) == 0x584);
static_assert(offsetof(Hero, float_588) == 0x588);
static_assert(offsetof(Hero, rail_stance) == 0x58c);
static_assert(offsetof(Hero, word_590) == 0x590);
static_assert(offsetof(Hero, word_594) == 0x594);
static_assert(offsetof(Hero, word_598) == 0x598);
static_assert(offsetof(Hero, float_59c) == 0x59c);
static_assert(offsetof(Hero, word_5a0) == 0x5a0);
static_assert(offsetof(Hero, word_5a4) == 0x5a4);
static_assert(offsetof(Hero, rail_lean) == 0x5a8);
static_assert(offsetof(Hero, float_5ac) == 0x5ac);
static_assert(offsetof(Hero, rail_base_speed) == 0x5b0);
static_assert(offsetof(Hero, word_5b4) == 0x5b4);
static_assert(offsetof(Hero, word_5b8) == 0x5b8);
static_assert(offsetof(Hero, half_5bc) == 0x5bc);
static_assert(offsetof(Hero, half_5be) == 0x5be);
static_assert(offsetof(Hero, word_5c0) == 0x5c0);
static_assert(offsetof(Hero, word_5c4) == 0x5c4);
static_assert(offsetof(Hero, float_5c8) == 0x5c8);
static_assert(offsetof(Hero, float_5cc) == 0x5cc);
static_assert(offsetof(Hero, float_5d0) == 0x5d0);
static_assert(offsetof(Hero, float_5d4) == 0x5d4);
static_assert(offsetof(Hero, word_5d8) == 0x5d8);
static_assert(offsetof(Hero, float_5dc) == 0x5dc);
static_assert(offsetof(Hero, vec_5e0) == 0x5e0);
static_assert(offsetof(Hero, word_5f0) == 0x5f0);
static_assert(offsetof(Hero, word_5f4) == 0x5f4);
static_assert(offsetof(Hero, float_5f8) == 0x5f8);
static_assert(offsetof(Hero, word_5fc) == 0x5fc);
static_assert(offsetof(Hero, path_leave_frames) == 0x600);
static_assert(offsetof(Hero, path_speed) == 0x604);
static_assert(offsetof(Hero, word_60c) == 0x60c);
static_assert(offsetof(Hero, path_yaw) == 0x610);
static_assert(offsetof(Hero, path_pitch) == 0x614);
static_assert(offsetof(Hero, path_spring_speed) == 0x618);
static_assert(offsetof(Hero, mat_640) == 0x640);
static_assert(offsetof(Hero, vec_680) == 0x680);
static_assert(offsetof(Hero, float_690) == 0x690);
static_assert(offsetof(Hero, float_694) == 0x694);
static_assert(offsetof(Hero, stroke_timer) == 0x698);
static_assert(offsetof(Hero, float_69c) == 0x69c);
static_assert(offsetof(Hero, word_6a0) == 0x6a0);
static_assert(offsetof(Hero, word_6a4) == 0x6a4);
static_assert(offsetof(Hero, float_6a8) == 0x6a8);
static_assert(offsetof(Hero, float_6ac) == 0x6ac);
static_assert(offsetof(Hero, float_6b0) == 0x6b0);
static_assert(offsetof(Hero, float_6b4) == 0x6b4);
static_assert(offsetof(Hero, floats_6d0) == 0x6d0);
static_assert(offsetof(Hero, trick_flags) == 0x6e0);
static_assert(offsetof(Hero, combo_tricks) == 0x6f0);
static_assert(offsetof(Hero, float_6f4) == 0x6f4);
static_assert(offsetof(Hero, word_6f8) == 0x6f8);
static_assert(offsetof(Hero, word_6fc) == 0x6fc);
static_assert(offsetof(Hero, words_700) == 0x700);
static_assert(offsetof(Hero, trick_turns) == 0x70c);
static_assert(offsetof(Hero, word_710) == 0x710);
static_assert(offsetof(Hero, word_714) == 0x714);
static_assert(offsetof(Hero, vec_720) == 0x720);
static_assert(offsetof(Hero, vec_740) == 0x740);
static_assert(offsetof(Hero, vec_750) == 0x750);
static_assert(offsetof(Hero, vec_760) == 0x760);
static_assert(offsetof(Hero, vec_770) == 0x770);
static_assert(offsetof(Hero, vec_780) == 0x780);
static_assert(offsetof(Hero, vec_790) == 0x790);
static_assert(offsetof(Hero, halves_7a0) == 0x7a0);
static_assert(offsetof(Hero, halves_7b0) == 0x7b0);
static_assert(offsetof(Hero, racer_places) == 0x7c0);
static_assert(offsetof(Hero, floats_7d0) == 0x7d0);
static_assert(offsetof(Hero, float_854) == 0x854);
static_assert(offsetof(Hero, float_858) == 0x858);
static_assert(offsetof(Hero, float_85c) == 0x85c);
static_assert(offsetof(Hero, float_860) == 0x860);
static_assert(offsetof(Hero, race_boost) == 0x864);
static_assert(offsetof(Hero, float_868) == 0x868);
static_assert(offsetof(Hero, board_moby) == 0x86c);
static_assert(offsetof(Hero, word_870) == 0x870);
static_assert(offsetof(Hero, float_874) == 0x874);
static_assert(offsetof(Hero, float_878) == 0x878);
static_assert(offsetof(Hero, float_87c) == 0x87c);
static_assert(offsetof(Hero, word_880) == 0x880);
static_assert(offsetof(Hero, half_884) == 0x884);
static_assert(offsetof(Hero, half_886) == 0x886);
static_assert(offsetof(Hero, half_888) == 0x888);
static_assert(offsetof(Hero, half_88a) == 0x88a);
static_assert(offsetof(Hero, byte_88c) == 0x88c);
static_assert(offsetof(Hero, byte_88d) == 0x88d);
static_assert(offsetof(Hero, board_orbit) == 0x88e);
static_assert(offsetof(Hero, byte_88f) == 0x88f);
static_assert(offsetof(Hero, word_890) == 0x890);
static_assert(offsetof(Hero, race_frames) == 0x894);
static_assert(offsetof(Hero, half_898) == 0x898);
static_assert(offsetof(Hero, lap) == 0x89a);
static_assert(offsetof(Hero, half_89c) == 0x89c);
static_assert(offsetof(Hero, half_89e) == 0x89e);
static_assert(offsetof(Hero, float_8a0) == 0x8a0);
static_assert(offsetof(Hero, float_8a4) == 0x8a4);
static_assert(offsetof(Hero, race_score) == 0x8a8);
static_assert(offsetof(Hero, half_8ac) == 0x8ac);
static_assert(offsetof(Hero, byte_8ae) == 0x8ae);
static_assert(offsetof(Hero, byte_8af) == 0x8af);
static_assert(offsetof(Hero, half_8b0) == 0x8b0);
static_assert(offsetof(Hero, half_8b2) == 0x8b2);
static_assert(offsetof(Hero, word_8b4) == 0x8b4);
static_assert(offsetof(Hero, float_8b8) == 0x8b8);
static_assert(offsetof(Hero, half_8bc) == 0x8bc);
static_assert(offsetof(Hero, half_8be) == 0x8be);
static_assert(offsetof(Hero, race_place) == 0x8c0);
static_assert(offsetof(Hero, boost_frames) == 0x8c4);
static_assert(offsetof(Hero, half_8c8) == 0x8c8);
static_assert(offsetof(Hero, half_8ca) == 0x8ca);
static_assert(offsetof(Hero, half_8cc) == 0x8cc);
static_assert(offsetof(Hero, race_bolt) == 0x8ce);
static_assert(offsetof(Hero, byte_8cf) == 0x8cf);
static_assert(offsetof(Hero, word_8e0) == 0x8e0);
static_assert(offsetof(Hero, float_8e4) == 0x8e4);
static_assert(offsetof(Hero, float_8e8) == 0x8e8);
static_assert(offsetof(Hero, float_8ec) == 0x8ec);
static_assert(offsetof(Hero, word_8f0) == 0x8f0);
static_assert(offsetof(Hero, word_8f4) == 0x8f4);
static_assert(offsetof(Hero, half_8f8) == 0x8f8);
static_assert(offsetof(Hero, sink_speed) == 0x8fc);
static_assert(offsetof(Hero, half_900) == 0x900);
static_assert(offsetof(Hero, half_902) == 0x902);
static_assert(offsetof(Hero, half_904) == 0x904);
static_assert(offsetof(Hero, half_906) == 0x906);
static_assert(offsetof(Hero, half_908) == 0x908);
static_assert(offsetof(Hero, half_90a) == 0x90a);
static_assert(offsetof(Hero, half_90c) == 0x90c);
static_assert(offsetof(Hero, half_90e) == 0x90e);
static_assert(offsetof(Hero, word_910) == 0x910);
static_assert(offsetof(Hero, word_914) == 0x914);
static_assert(offsetof(Hero, stick_vec) == 0x920);
static_assert(offsetof(Hero, stick_r) == 0x930);
static_assert(offsetof(Hero, stick_b) == 0x934);
static_assert(offsetof(Hero, stick_a) == 0x938);
static_assert(offsetof(Hero, float_940) == 0x940);
static_assert(offsetof(Hero, float_944) == 0x944);
static_assert(offsetof(Hero, tilt_0) == 0x948);
static_assert(offsetof(Hero, tilt_1) == 0x94c);
static_assert(offsetof(Hero, tilt_target_0) == 0x950);
static_assert(offsetof(Hero, tilt_target_1) == 0x954);
static_assert(offsetof(Hero, reel_speed) == 0x960);
static_assert(offsetof(Hero, riding_moby) == 0x964);
static_assert(offsetof(Hero, hook_clear) == 0x968);
static_assert(offsetof(Hero, reel_frames) == 0x96c);
static_assert(offsetof(Hero, float_970) == 0x970);
static_assert(offsetof(Hero, word_974) == 0x974);
static_assert(offsetof(Hero, word_978) == 0x978);
static_assert(offsetof(Hero, rope_len) == 0x97c);
static_assert(offsetof(Hero, rope_len_target) == 0x980);
static_assert(offsetof(Hero, hook_score) == 0x984);
static_assert(offsetof(Hero, word_988) == 0x988);
static_assert(offsetof(Hero, word_990) == 0x990);
static_assert(offsetof(Hero, riding_moby_2) == 0x994);
static_assert(offsetof(Hero, target_score) == 0x998);
static_assert(offsetof(Hero, half_99c) == 0x99c);
static_assert(offsetof(Hero, target_clear) == 0x99e);
static_assert(offsetof(Hero, swing_rope_rest) == 0x9a0);
static_assert(offsetof(Hero, swing_rope_len) == 0x9a4);
static_assert(offsetof(Hero, float_9a8) == 0x9a8);
static_assert(offsetof(Hero, float_9ac) == 0x9ac);
static_assert(offsetof(Hero, float_9b0) == 0x9b0);
static_assert(offsetof(Hero, swing_push) == 0x9b4);
static_assert(offsetof(Hero, float_9b8) == 0x9b8);
static_assert(offsetof(Hero, half_9bc) == 0x9bc);
static_assert(offsetof(Hero, half_9be) == 0x9be);
static_assert(offsetof(Hero, float_9c4) == 0x9c4);
static_assert(offsetof(Hero, float_9c8) == 0x9c8);
static_assert(offsetof(Hero, float_9cc) == 0x9cc);
static_assert(offsetof(Hero, carry_heading) == 0x9d0);
static_assert(offsetof(Hero, float_9d4) == 0x9d4);
static_assert(offsetof(Hero, carry_speed) == 0x9dc);
static_assert(offsetof(Hero, carry_pull) == 0x9e0);
static_assert(offsetof(Hero, float_9e4) == 0x9e4);
static_assert(offsetof(Hero, float_9e8) == 0x9e8);
static_assert(offsetof(Hero, vec_9f0) == 0x9f0);
static_assert(offsetof(Hero, vec_a00) == 0xa00);
static_assert(offsetof(Hero, vec_a10) == 0xa10);
static_assert(offsetof(Hero, vec_a20) == 0xa20);
static_assert(offsetof(Hero, word_a50) == 0xa50);
static_assert(offsetof(Hero, word_a54) == 0xa54);
static_assert(offsetof(Hero, word_a58) == 0xa58);
static_assert(offsetof(Hero, float_a5c) == 0xa5c);
static_assert(offsetof(Hero, word_a60) == 0xa60);
static_assert(offsetof(Hero, swing_hit) == 0xa64);
static_assert(offsetof(Hero, hop_heading) == 0xa68);
static_assert(offsetof(Hero, float_a6c) == 0xa6c);
static_assert(offsetof(Hero, float_a70) == 0xa70);
static_assert(offsetof(Hero, float_a74) == 0xa74);
static_assert(offsetof(Hero, float_a78) == 0xa78);
static_assert(offsetof(Hero, word_a7c) == 0xa7c);
static_assert(offsetof(Hero, word_a80) == 0xa80);
static_assert(offsetof(Hero, ridden_moby) == 0xa84);
static_assert(offsetof(Hero, rider_moby) == 0xa88);
static_assert(offsetof(Hero, extra_moby) == 0xa8c);
static_assert(offsetof(Hero, anim_speed) == 0xa90);
static_assert(offsetof(Hero, anim_rate) == 0xa94);
static_assert(offsetof(Hero, anim_flags) == 0xa98);
static_assert(offsetof(Hero, word_a9c) == 0xa9c);
static_assert(offsetof(Hero, scripted_rate_row) == 0xaa0);
static_assert(offsetof(Hero, scripted_rate_step) == 0xaa4);
static_assert(offsetof(Hero, anim_pos) == 0xaa8);
static_assert(offsetof(Hero, anim_window) == 0xaac);
static_assert(offsetof(Hero, word_ab0) == 0xab0);
static_assert(offsetof(Hero, anim_set) == 0xab4);
static_assert(offsetof(Hero, word_ab8) == 0xab8);
static_assert(offsetof(Hero, anim_layers) == 0xd00);
static_assert(offsetof(Hero, hand_layers) == 0xd08);
static_assert(offsetof(Hero, word_d10) == 0xd10);
static_assert(offsetof(Hero, word_d14) == 0xd14);
static_assert(offsetof(Hero, float_d20) == 0xd20);
static_assert(offsetof(Hero, event_active) == 0xff0);
static_assert(offsetof(Hero, event_time) == 0xff4);
static_assert(offsetof(Hero, event_range) == 0xff8);
static_assert(offsetof(Hero, half_ffc) == 0xffc);
static_assert(offsetof(Hero, half_ffe) == 0xffe);
static_assert(offsetof(Hero, float_1004) == 0x1004);
static_assert(offsetof(Hero, float_1008) == 0x1008);
static_assert(offsetof(Hero, word_1010) == 0x1010);
static_assert(offsetof(Hero, float_1014) == 0x1014);
static_assert(offsetof(Hero, float_1018) == 0x1018);
static_assert(offsetof(Hero, fidget_angles) == 0x1020);
static_assert(offsetof(Hero, fidget_timers) == 0x1060);
static_assert(offsetof(Hero, slots) == 0x1070);
static_assert(offsetof(Hero, float_12a0) == 0x12a0);
static_assert(offsetof(Hero, float_12a4) == 0x12a4);
static_assert(offsetof(Hero, word_12a8) == 0x12a8);
static_assert(offsetof(Hero, half_12ac) == 0x12ac);
static_assert(offsetof(Hero, half_12ae) == 0x12ae);
static_assert(offsetof(Hero, word_12b0) == 0x12b0);
static_assert(offsetof(Hero, word_12b8) == 0x12b8);
static_assert(offsetof(Hero, float_12bc) == 0x12bc);
static_assert(offsetof(Hero, half_12e0) == 0x12e0);
static_assert(offsetof(Hero, swinging) == 0x12e2);
static_assert(offsetof(Hero, byte_12e3) == 0x12e3);
static_assert(offsetof(Hero, byte_12e4) == 0x12e4);
static_assert(offsetof(Hero, byte_12e5) == 0x12e5);
static_assert(offsetof(Hero, lava) == 0x12e6);
static_assert(offsetof(Hero, byte_12e7) == 0x12e7);
static_assert(offsetof(Hero, byte_12e8) == 0x12e8);
static_assert(offsetof(Hero, byte_12e9) == 0x12e9);
static_assert(offsetof(Hero, byte_12ea) == 0x12ea);
static_assert(offsetof(Hero, quicksand) == 0x12eb);
static_assert(offsetof(Hero, byte_12ec) == 0x12ec);
static_assert(offsetof(Hero, byte_12ed) == 0x12ed);
static_assert(offsetof(Hero, byte_12ee) == 0x12ee);
static_assert(offsetof(Hero, ship_moby) == 0x15f0);
static_assert(offsetof(Hero, half_15f4) == 0x15f4);
static_assert(offsetof(Hero, ship_ammo) == 0x15f6);
static_assert(offsetof(Hero, ship_ammo_max) == 0x15f7);
static_assert(offsetof(Hero, byte_15f8) == 0x15f8);
static_assert(offsetof(Hero, byte_15f9) == 0x15f9);
static_assert(offsetof(Hero, byte_15fa) == 0x15fa);
static_assert(offsetof(Hero, byte_15fb) == 0x15fb);
static_assert(offsetof(Hero, ship_shield) == 0x15fc);
static_assert(offsetof(Hero, ship_shield_max) == 0x1600);
static_assert(offsetof(Hero, float_1604) == 0x1604);
static_assert(offsetof(Hero, float_1608) == 0x1608);
static_assert(offsetof(Hero, half_160c) == 0x160c);
static_assert(offsetof(Hero, byte_160e) == 0x160e);
static_assert(offsetof(Hero, byte_160f) == 0x160f);
static_assert(offsetof(Hero, word_1614) == 0x1614);
static_assert(offsetof(Hero, moby_2) == 0x1620);
static_assert(offsetof(Hero, word_1624) == 0x1624);
static_assert(offsetof(Hero, float_1628) == 0x1628);
static_assert(offsetof(Hero, float_162c) == 0x162c);
static_assert(offsetof(Hero, word_1630) == 0x1630);
static_assert(offsetof(Hero, camera_request) == 0x1634);
static_assert(offsetof(Hero, half_1636) == 0x1636);
static_assert(offsetof(Hero, walk_target) == 0x1640);
static_assert(offsetof(Hero, word_1650) == 0x1650);
static_assert(offsetof(Hero, bounces) == 0x1660);
static_assert(offsetof(Hero, word_17ac) == 0x17ac);
static_assert(offsetof(Hero, half_1990) == 0x1990);
static_assert(offsetof(Hero, float_1994) == 0x1994);
static_assert(offsetof(Hero, float_1998) == 0x1998);
static_assert(offsetof(Hero, float_199c) == 0x199c);
static_assert(offsetof(Hero, float_1a34) == 0x1a34);
static_assert(offsetof(Hero, half_1a40) == 0x1a40);
static_assert(offsetof(Hero, float_1a44) == 0x1a44);
static_assert(offsetof(Hero, float_1a48) == 0x1a48);
static_assert(offsetof(Hero, float_1ae4) == 0x1ae4);
static_assert(offsetof(Hero, half_1af0) == 0x1af0);
static_assert(offsetof(Hero, float_1af4) == 0x1af4);
static_assert(offsetof(Hero, float_1af8) == 0x1af8);
static_assert(offsetof(Hero, pos_ring) == 0x1b00);
static_assert(offsetof(Hero, cutscene_pos) == 0x1d00);
static_assert(offsetof(Hero, cutscene_rot) == 0x1d10);
static_assert(offsetof(Hero, stick_move) == 0x1d20);
static_assert(offsetof(Hero, vec_1d30) == 0x1d30);
static_assert(offsetof(Hero, float_1d48) == 0x1d48);
static_assert(offsetof(Hero, glow_points) == 0x1d50);
static_assert(offsetof(Hero, vec_1d80) == 0x1d80);
static_assert(offsetof(Hero, byte_1d91) == 0x1d91);
static_assert(offsetof(Hero, vec_1da0) == 0x1da0);
static_assert(offsetof(Hero, queue_vec) == 0x1dd0);
static_assert(offsetof(Hero, queue_word) == 0x1e50);
static_assert(offsetof(Hero, queue_a) == 0x1e70);
static_assert(offsetof(Hero, queue_b) == 0x1e90);
static_assert(offsetof(Hero, queue_count) == 0x1eb0);
static_assert(offsetof(Hero, queued_once) == 0x1eb2);
static_assert(offsetof(Hero, word_1ec0) == 0x1ec0);
static_assert(offsetof(Hero, float_1ec4) == 0x1ec4);
static_assert(offsetof(Hero, float_1ec8) == 0x1ec8);
static_assert(offsetof(Hero, float_1ecc) == 0x1ecc);
static_assert(offsetof(Hero, word_1ed0) == 0x1ed0);
static_assert(offsetof(Hero, word_1ed4) == 0x1ed4);
static_assert(offsetof(Hero, word_1ed8) == 0x1ed8);
static_assert(offsetof(Hero, float_1edc) == 0x1edc);
static_assert(offsetof(Hero, float_1ee0) == 0x1ee0);
static_assert(offsetof(Hero, float_1ee4) == 0x1ee4);
static_assert(offsetof(Hero, float_1ee8) == 0x1ee8);
static_assert(offsetof(Hero, float_1ef0) == 0x1ef0);
static_assert(offsetof(Hero, float_1efc) == 0x1efc);
static_assert(offsetof(Hero, float_1f00) == 0x1f00);
static_assert(offsetof(Hero, float_1f04) == 0x1f04);
static_assert(offsetof(Hero, word_1f08) == 0x1f08);
static_assert(offsetof(Hero, vec_1f10) == 0x1f10);
static_assert(offsetof(Hero, word_1f20) == 0x1f20);
static_assert(offsetof(Hero, word_1f24) == 0x1f24);
static_assert(offsetof(Hero, word_1f28) == 0x1f28);
static_assert(offsetof(Hero, float_1f2c) == 0x1f2c);
static_assert(offsetof(Hero, float_1f30) == 0x1f30);
static_assert(offsetof(Hero, float_1f34) == 0x1f34);
static_assert(offsetof(Hero, float_1f38) == 0x1f38);
static_assert(offsetof(Hero, byte_1f3c) == 0x1f3c);
static_assert(offsetof(Hero, byte_1f3d) == 0x1f3d);
static_assert(offsetof(Hero, byte_1f3e) == 0x1f3e);
static_assert(offsetof(Hero, byte_1f3f) == 0x1f3f);
static_assert(offsetof(Hero, word_1f40) == 0x1f40);
static_assert(offsetof(Hero, float_1f44) == 0x1f44);
static_assert(offsetof(Hero, float_1f48) == 0x1f48);
static_assert(offsetof(Hero, float_1f4c) == 0x1f4c);
static_assert(offsetof(Hero, word_1fe0) == 0x1fe0);
static_assert(offsetof(Hero, drone_turn) == 0x1ff4);
static_assert(offsetof(Hero, byte_1ff5) == 0x1ff5);
static_assert(offsetof(Hero, drone_count) == 0x1ff6);
static_assert(offsetof(Hero, drones_alive) == 0x1ff7);
static_assert(offsetof(Hero, swarm_spin) == 0x1ff8);
static_assert(offsetof(Hero, swarm_targets) == 0x1ffc);
static_assert(offsetof(Hero, swarm_drones) == 0x2020);
static_assert(offsetof(Hero, word_2040) == 0x2040);
static_assert(offsetof(Hero, float_2044) == 0x2044);
static_assert(offsetof(Hero, word_2048) == 0x2048);
static_assert(offsetof(Hero, suck_slots) == 0x2050);
static_assert(offsetof(Hero, word_2078) == 0x2078);
static_assert(offsetof(Hero, word_207c) == 0x207c);
static_assert(offsetof(Hero, moby) == 0x2080);
static_assert(offsetof(Hero, state) == 0x2084);
static_assert(offsetof(Hero, word_2088) == 0x2088);
static_assert(offsetof(Hero, substate) == 0x208c);
static_assert(offsetof(Hero, prev_state) == 0x2090);
static_assert(offsetof(Hero, word_2094) == 0x2094);
static_assert(offsetof(Hero, word_2098) == 0x2098);
static_assert(offsetof(Hero, word_209c) == 0x209c);
static_assert(offsetof(Hero, word_20a0) == 0x20a0);
static_assert(offsetof(Hero, form) == 0x20a4);
static_assert(offsetof(Hero, byte_20a5) == 0x20a5);
static_assert(offsetof(Hero, byte_20a6) == 0x20a6);
static_assert(offsetof(Hero, byte_20a7) == 0x20a7);
static_assert(offsetof(Hero, holds) == 0x20a8);
static_assert(offsetof(Hero, byte_20a9) == 0x20a9);
static_assert(offsetof(Hero, holds_2) == 0x20aa);
static_assert(offsetof(Hero, byte_20ab) == 0x20ab);
static_assert(offsetof(Hero, byte_20ac) == 0x20ac);
static_assert(offsetof(Hero, byte_20ad) == 0x20ad);
static_assert(offsetof(Hero, item_hidden) == 0x20ae);
static_assert(offsetof(Hero, byte_20af) == 0x20af);
static_assert(offsetof(Hero, byte_20b0) == 0x20b0);
static_assert(offsetof(Hero, respawn) == 0x20b1);
static_assert(offsetof(Hero, byte_20b2) == 0x20b2);
static_assert(offsetof(Hero, move_mode) == 0x20b3);
static_assert(offsetof(Hero, short_bursts) == 0x20b4);
static_assert(offsetof(Hero, byte_20b5) == 0x20b5);
static_assert(offsetof(Hero, slot_requests) == 0x20b8);
static_assert(offsetof(Hero, slot_kinds) == 0x20d4);
static_assert(offsetof(Hero, slot_words_20f0) == 0x20f0);
static_assert(offsetof(Hero, slot_words_210c) == 0x210c);
static_assert(offsetof(Hero, ring) == 0x2128);
static_assert(offsetof(Hero, ring_index) == 0x21a8);
static_assert(offsetof(Hero, ring_count) == 0x21ac);
static_assert(offsetof(Hero, word_21b0) == 0x21b0);
static_assert(offsetof(Hero, word_21b4) == 0x21b4);
static_assert(offsetof(Hero, word_21b8) == 0x21b8);
static_assert(offsetof(Hero, word_21bc) == 0x21bc);
static_assert(offsetof(Hero, word_21c0) == 0x21c0);
static_assert(offsetof(Hero, cheat_ring) == 0x21c4);
static_assert(offsetof(Hero, cheat_index) == 0x21d4);
static_assert(offsetof(Hero, delayed_sounds) == 0x21d8);
static_assert(offsetof(Hero, held_slots) == 0x2218);
static_assert(offsetof(Hero, held_owners) == 0x2238);
static_assert(offsetof(Hero, word_2270) == 0x2270);
static_assert(offsetof(Hero, look_target) == 0x2274);
static_assert(offsetof(Hero, attached_moby) == 0x2278);
static_assert(offsetof(Hero, word_227c) == 0x227c);
static_assert(offsetof(Hero, attacker) == 0x2280);
static_assert(offsetof(Hero, word_2284) == 0x2284);
static_assert(offsetof(Hero, float_2288) == 0x2288);
static_assert(offsetof(Hero, float_228c) == 0x228c);
static_assert(offsetof(Hero, float_2290) == 0x2290);
static_assert(offsetof(Hero, word_2294) == 0x2294);
static_assert(offsetof(Hero, word_2298) == 0x2298);
static_assert(offsetof(Hero, stick_tilt) == 0x229c);
static_assert(offsetof(Hero, word_22a0) == 0x22a0);
static_assert(offsetof(Hero, float_22a4) == 0x22a4);
static_assert(offsetof(Hero, health) == 0x22a8);
static_assert(offsetof(Hero, word_22ac) == 0x22ac);
static_assert(offsetof(Hero, half_22b0) == 0x22b0);
static_assert(offsetof(Hero, half_22b2) == 0x22b2);
static_assert(offsetof(Hero, word_22b4) == 0x22b4);
static_assert(offsetof(Hero, float_22b8) == 0x22b8);
static_assert(offsetof(Hero, word_22c0) == 0x22c0);
static_assert(offsetof(Hero, word_22c4) == 0x22c4);
static_assert(offsetof(Hero, leaning) == 0x22c8);
static_assert(offsetof(Hero, byte_22ca) == 0x22ca);
static_assert(offsetof(Hero, byte_22cb) == 0x22cb);
static_assert(offsetof(Hero, entry_state) == 0x22cc);
static_assert(offsetof(Hero, half_22ce) == 0x22ce);
static_assert(offsetof(Hero, half_22d2) == 0x22d2);
static_assert(offsetof(Hero, half_22d4) == 0x22d4);
static_assert(offsetof(Hero, half_22d6) == 0x22d6);
static_assert(offsetof(Hero, half_22d8) == 0x22d8);
static_assert(offsetof(Hero, half_22da) == 0x22da);
static_assert(offsetof(Hero, scale_index) == 0x22dc);
static_assert(offsetof(Hero, half_22de) == 0x22de);
static_assert(offsetof(Hero, half_22e0) == 0x22e0);
static_assert(offsetof(Hero, glow_colour) == 0x22e4);
static_assert(offsetof(Hero, glow_phase_0) == 0x22e8);
static_assert(offsetof(Hero, glow_phase_1) == 0x22ec);
static_assert(offsetof(Hero, glow_phase_2) == 0x22f0);
static_assert(offsetof(Hero, word_22f4) == 0x22f4);
static_assert(offsetof(Hero, tint) == 0x22f8);
static_assert(offsetof(Hero, half_22fc) == 0x22fc);
static_assert(offsetof(Hero, half_22fe) == 0x22fe);
static_assert(offsetof(Hero, word_2300) == 0x2300);

// The view's implementation: the block lives in EE memory at the original's address (RAC1_HERO=ee, the default), or
// its fields in a host object (native: hero_state.h), each access then through hero_state_at() and each EE address handed
// out through hero_state_lend().
// orig: (host) RAC1_HERO=native (hero_state.cpp)
extern bool g_hero_native;
// orig: (host) native: the host bytes of `n` bytes at `off` in the block: the object's, or the EE memory's for a word kept
// or lent there (hero_state.h)
uint8_t* hero_state_at(uint32_t off, uint32_t n);
// orig: (host) native: the EE address of `n` bytes at `off` in the block (0: the array that starts there), its words lent
// to EE memory until the game frame ends (hero_state.h)
uint32_t hero_state_lend(uint32_t off, uint32_t n);

namespace hero_detail {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
[[gnu::always_inline]] inline uint32_t ee_base() { return g_player_hero_at; }  // (player_parts.h: the block of the player in place)
#else
[[gnu::always_inline]] inline uint32_t ee_base() { return g::PLAYER; }
#endif
// The EE address of `n` bytes at `off` (native: lent first).
[[gnu::always_inline]] inline uint32_t ee_addr(uint32_t off, uint32_t n) {
    if (__builtin_expect(g_hero_native, false)) return hero_state_lend(off, n);
    return ee_base() + off;
}
// A read of the field at `off` as T, through the EE accessor the original uses for T (native: from hero_state_at's bytes).
template <typename T>
[[gnu::always_inline]] inline T load(uint32_t off) {
    if (__builtin_expect(g_hero_native, false)) {
        T v;
        std::memcpy(&v, hero_state_at(off, sizeof(T)), sizeof(T));
        return v;
    }
    const uint32_t a = ee_base() + off;
    if constexpr (std::is_same_v<T, float>) return lwc1(a);
    else if constexpr (std::is_same_v<T, int32_t>) return lw(a);
    else if constexpr (std::is_same_v<T, uint32_t>) return lwu(a);
    else if constexpr (std::is_same_v<T, int16_t>) return lh(a);
    else if constexpr (std::is_same_v<T, uint16_t>) return lhu(a);
    else if constexpr (std::is_same_v<T, uint8_t>) return lbu(a);
    else if constexpr (std::is_same_v<T, uint64_t>) return ld(a);
    else static_assert(sizeof(T) == 0, "no EE load for this type");
}
// A write of the field at `off` (T its type): a float through swc1, an integer through sw / sh / sb / sd by its size,
// the value given as those take it (native: its bytes as T into hero_state_at's).
template <typename T>
[[gnu::always_inline]] inline void store(uint32_t off, std::conditional_t<std::is_same_v<T, float>, float, std::conditional_t<sizeof(T) == 8, uint64_t, uint32_t>> v) {
    if (__builtin_expect(g_hero_native, false)) {
        const T t = static_cast<T>(v);
        std::memcpy(hero_state_at(off, sizeof(T)), &t, sizeof(T));
        return;
    }
    const uint32_t a = ee_base() + off;
    if constexpr (std::is_same_v<T, float>) swc1(a, v);
    else if constexpr (sizeof(T) == 4) sw(a, v);
    else if constexpr (sizeof(T) == 2) sh(a, v);
    else if constexpr (sizeof(T) == 1) sb(a, v);
    else sd(a, v);
}
// A read of T at EE `a` (an address that may lie anywhere) through the EE accessor the original uses for T.
template <typename T>
[[gnu::always_inline]] inline T load_ee(uint32_t a) {
    if constexpr (std::is_same_v<T, float>) return lwc1(a);
    else if constexpr (std::is_same_v<T, int32_t>) return lw(a);
    else if constexpr (std::is_same_v<T, uint32_t>) return lwu(a);
    else if constexpr (std::is_same_v<T, int16_t>) return lh(a);
    else if constexpr (std::is_same_v<T, uint16_t>) return lhu(a);
    else if constexpr (std::is_same_v<T, uint8_t>) return lbu(a);
    else static_assert(sizeof(T) == 0, "no EE load for this type");
}
}  // namespace hero_detail

// A scalar field of type T.
template <typename T>
class HeroScalar {
public:
    // what a store takes (as swc1 / sw / sh / sb / sd do)
    using Stored = std::conditional_t<std::is_same_v<T, float>, float, std::conditional_t<sizeof(T) == 8, uint64_t, uint32_t>>;
    [[gnu::always_inline]] constexpr explicit HeroScalar(uint32_t off) : off_(off) {}
    HeroScalar(const HeroScalar&) = delete;
    HeroScalar(HeroScalar&&) = delete;
    // the value, read now
    [[gnu::always_inline]] operator T() const { return hero_detail::load<T>(off_); }
    // the same bytes read as U (the original's other load of the field)
    template <typename U>
    [[gnu::always_inline]] U as() const {
        static_assert(sizeof(U) == sizeof(T));
        return hero_detail::load<U>(off_);
    }
    // the field written
    [[gnu::always_inline]] const HeroScalar& operator=(Stored v) const {
        hero_detail::store<T>(off_, v);
        return *this;
    }
    // another field's value written into this one (read first, then written)
    [[gnu::always_inline]] const HeroScalar& operator=(const HeroScalar& o) const { return *this = static_cast<Stored>(static_cast<T>(o)); }
    // v's bytes written as U (the original's other store of the field)
    template <typename U, typename V>
    [[gnu::always_inline]] void set_as(V v) const {
        static_assert(sizeof(U) == sizeof(T));
        hero_detail::store<U>(off_, v);
    }
    // the field's EE address, for a callee that takes one
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_addr(off_, sizeof(T)); }
    // the field's EE address as a key, without a lend, for a HUD element or a particle that keeps it and reads the field
    // back through HeroView::at; not a place to read or write (in native the EE bytes of an owned word are stale)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    [[gnu::always_inline]] uint32_t ee_key() const { return g::PLAYER + off_; }
#else
    [[gnu::always_inline]] uint32_t ee_key() const { return hero_detail::ee_base() + off_; }
#endif
    // the field as a host reference, for a callee that takes one: the EE memory's bytes through ee_ram_ptr (ee), the
    // object's (native)
    [[gnu::always_inline]] T& ref() const {
        if (__builtin_expect(g_hero_native, false)) return *reinterpret_cast<T*>(hero_state_at(off_, sizeof(T)));
#if defined(__WIIU__)
        // (a byte or a halfword at its swizzled place on a big-endian host, ee_ref; the same address elsewhere)
        if constexpr (sizeof(T) <= 4) return ee_ref<T>(hero_detail::ee_base() + off_);
        else return *static_cast<T*>(ee_ram_ptr(hero_detail::ee_base() + off_));
#else
        return *static_cast<T*>(ee_ram_ptr(hero_detail::ee_base() + off_));
#endif
    }
    // a 4-byte field as a float cell (ovl_common.h), for a callee that reads and writes it as an EE word: the field's EE
    // address (ee), the object's bytes (native)
    [[gnu::always_inline]] F32Cell cell() const {
        static_assert(sizeof(T) == 4);
        if (__builtin_expect(g_hero_native, false)) return F32Cell::host(hero_state_at(off_, 4));
        return F32Cell::ee(hero_detail::ee_base() + off_);
    }

private:
    uint32_t off_;
};

// A vector field: its lanes are float fields, ref() is the host reference V() gives.
class HeroVec4 {
public:
    [[gnu::always_inline]] constexpr explicit HeroVec4(uint32_t off) : x(off), y(off + 4), z(off + 8), w(off + 12), off_(off) {}
    HeroVec4(const HeroVec4&) = delete;
    HeroVec4(HeroVec4&&) = delete;
    HeroScalar<float> x, y, z, w;
    // lane i (0 .. 3, an index known at run time) as a float field
    [[gnu::always_inline]] HeroScalar<float> operator[](uint32_t i) const { return HeroScalar<float>(off_ + i * 4); }
    [[gnu::always_inline]] Vec4& ref() const {
        if (__builtin_expect(g_hero_native, false)) return *reinterpret_cast<Vec4*>(hero_state_at(off_, sizeof(Vec4)));
        return V(hero_detail::ee_base() + off_);
    }
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_addr(off_, 16); }
    // the field's 16 bytes read at once (lq_v in ee: lq_sq's 16-byte read), for a callee that takes the vector as a value
    [[gnu::always_inline]] Vec4 value() const {
        if (__builtin_expect(g_hero_native, false)) {
            Vec4 v;
            std::memcpy(&v, hero_state_at(off_, 16), 16);
            return v;
        }
        return lq_v(hero_detail::ee_base() + off_);
    }
    // the 16 bytes at EE `src & ~15` copied into the field (lq_sq in ee: the same 16-byte read and write)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const {
        if (__builtin_expect(g_hero_native, false)) {
            std::memcpy(hero_state_at(off_, 16), ee_ram_ptr(src & ~15u), 16);
            return;
        }
        lq_sq(hero_detail::ee_base() + off_, src);
    }
    // the field's 16 bytes copied to EE `dst & ~15` (lq_sq in ee)
    [[gnu::always_inline]] void copy_to_ee(uint32_t dst) const {
        if (__builtin_expect(g_hero_native, false)) {
            std::memcpy(ee_ram_ptr(dst & ~15u), hero_state_at(off_, 16), 16);
            return;
        }
        lq_sq(dst, hero_detail::ee_base() + off_);
    }
    // another vector field's 16 bytes copied into this one (lq_sq in ee)
    [[gnu::always_inline]] void copy_from(const HeroVec4& o) const {
        if (__builtin_expect(g_hero_native, false)) {
            uint8_t q[16];
            std::memcpy(q, hero_state_at(o.off_, 16), 16);
            std::memcpy(hero_state_at(off_, 16), q, 16);
            return;
        }
        lq_sq(hero_detail::ee_base() + off_, hero_detail::ee_base() + o.off_);
    }

private:
    uint32_t off_;
};

// A matrix field: its rows are vector fields, ref() is the host reference M() gives.
class HeroMat4 {
public:
    [[gnu::always_inline]] constexpr explicit HeroMat4(uint32_t off) : r0(off), r1(off + 16), r2(off + 32), r3(off + 48), off_(off) {}
    HeroMat4(const HeroMat4&) = delete;
    HeroMat4(HeroMat4&&) = delete;
    HeroVec4 r0, r1, r2, r3;
    [[gnu::always_inline]] Mat4& ref() const {
        if (__builtin_expect(g_hero_native, false)) return *reinterpret_cast<Mat4*>(hero_state_at(off_, sizeof(Mat4)));
        return M(hero_detail::ee_base() + off_);
    }
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_addr(off_, 64); }
    // the field's first `n` bytes (whole rows) copied to EE `dst` (mem_copy in ee: the same call on the same addresses)
    [[gnu::always_inline]] void copy_rows_to_ee(uint32_t dst, uint32_t n) const {
        if (__builtin_expect(g_hero_native, false)) {
            std::memcpy(ee_ram_ptr(dst), hero_state_at(off_, n), n);
            return;
        }
        mem_copy(dst, hero_detail::ee_base() + off_, static_cast<int32_t>(n));
    }

private:
    uint32_t off_;
};

// An array of fields E, `stride` bytes apart; [i] is element i (no bounds check, as the original's).
template <typename E, uint32_t kStride>
class HeroArray {
public:
    [[gnu::always_inline]] constexpr explicit HeroArray(uint32_t off) : off_(off) {}
    HeroArray(const HeroArray&) = delete;
    HeroArray(HeroArray&&) = delete;
    [[gnu::always_inline]] E operator[](uint32_t i) const { return E(off_ + i * kStride); }
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_addr(off_, 0); }

private:
    uint32_t off_;
};

// One slot's fields.
class HeroSlotView {
public:
    [[gnu::always_inline]] constexpr explicit HeroSlotView(uint32_t off)
        :
          pos(off + offsetof(HeroSlot, pos)),
          rot(off + offsetof(HeroSlot, rot)),
          moby(off + offsetof(HeroSlot, moby)),
          moby_2(off + offsetof(HeroSlot, moby_2)),
          word_2c(off + offsetof(HeroSlot, word_2c)),
          button(off + offsetof(HeroSlot, button)),
          delay(off + offsetof(HeroSlot, delay)),
          timer_38(off + offsetof(HeroSlot, timer_38)),
          byte_3a(off + offsetof(HeroSlot, byte_3a)),
          byte_3b(off + offsetof(HeroSlot, byte_3b)),
          byte_3c(off + offsetof(HeroSlot, byte_3c)),
          byte_3d(off + offsetof(HeroSlot, byte_3d)),
          word_40(off + offsetof(HeroSlot, word_40)),
          state(off + offsetof(HeroSlot, state)),
          item(off + offsetof(HeroSlot, item)),
          float_4c(off + offsetof(HeroSlot, float_4c)), off_(off) {}
    HeroSlotView(const HeroSlotView&) = delete;
    HeroSlotView(HeroSlotView&&) = delete;
    HeroVec4 pos;
    HeroVec4 rot;
    HeroScalar<uint32_t> moby;
    HeroScalar<uint32_t> moby_2;
    HeroScalar<uint32_t> word_2c;
    HeroScalar<uint32_t> button;
    HeroScalar<int32_t> delay;
    HeroScalar<int16_t> timer_38;
    HeroScalar<uint8_t> byte_3a;
    HeroScalar<uint8_t> byte_3b;
    HeroScalar<uint8_t> byte_3c;
    HeroScalar<uint8_t> byte_3d;
    HeroScalar<int32_t> word_40;
    HeroScalar<int32_t> state;
    HeroScalar<int32_t> item;
    HeroScalar<float> float_4c;
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_addr(off_, sizeof(HeroSlot)); }

private:
    uint32_t off_;
};

// The block's fields by name (Hero's), each reaching its bytes through the view's implementation.
struct HeroView {
    // the scalar field of type T at `off` (an offset of the layout: offsetof(Hero, ...)), for a walk over a list of fields
    template <typename T>
    [[gnu::always_inline]] static HeroScalar<T> field_at(uint32_t off) { return HeroScalar<T>(off); }
    // the value of type T at EE `a` (a key ee_key() gave, kept by a HUD element or a particle, or any other address): the
    // view's read of the field there when `a` lies in the block (native: the object's bytes), else EE memory (ee: the
    // original's load at `a` either way)
    template <typename T>
    [[gnu::always_inline]] static T at(uint32_t a) {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        const uint32_t off = a - g::PLAYER;
#else
        const uint32_t off = a - hero_detail::ee_base();
#endif
#if defined(__WIIU__)
        if (off <= sizeof(Hero) - sizeof(T)) return hero_detail::load<T>(off);
#else
        if (__builtin_expect(g_hero_native, false) && off <= sizeof(Hero) - sizeof(T)) return hero_detail::load<T>(off);
#endif
        return hero_detail::load_ee<T>(a);
    }
    static constexpr HeroMat4 matrix{offsetof(Hero, matrix)};
    static constexpr HeroMat4 move_matrix{offsetof(Hero, move_matrix)};
    static constexpr HeroVec4 pos{offsetof(Hero, pos)};
    static constexpr HeroVec4 rot{offsetof(Hero, rot)};
    static constexpr HeroScalar<float> rot_vel_x{offsetof(Hero, rot_vel_x)};
    static constexpr HeroScalar<float> rot_vel_y{offsetof(Hero, rot_vel_y)};
    static constexpr HeroVec4 vec_b0{offsetof(Hero, vec_b0)};
    static constexpr HeroVec4 camera_focus{offsetof(Hero, camera_focus)};
    static constexpr HeroVec4 centre{offsetof(Hero, centre)};
    static constexpr HeroVec4 move_vel{offsetof(Hero, move_vel)};
    static constexpr HeroVec4 vec_f0{offsetof(Hero, vec_f0)};
    static constexpr HeroVec4 vel{offsetof(Hero, vel)};
    static constexpr HeroVec4 vec_110{offsetof(Hero, vec_110)};
    static constexpr HeroVec4 vec_120{offsetof(Hero, vec_120)};
    static constexpr HeroVec4 move_vel_kept{offsetof(Hero, move_vel_kept)};
    static constexpr HeroVec4 vec_140{offsetof(Hero, vec_140)};
    static constexpr HeroVec4 push_vel{offsetof(Hero, push_vel)};
    static constexpr HeroScalar<float> float_160{offsetof(Hero, float_160)};
    static constexpr HeroScalar<float> float_164{offsetof(Hero, float_164)};
    static constexpr HeroScalar<float> float_168{offsetof(Hero, float_168)};
    static constexpr HeroScalar<float> float_16c{offsetof(Hero, float_16c)};
    static constexpr HeroVec4 move_dir{offsetof(Hero, move_dir)};
    static constexpr HeroScalar<float> target_yaw{offsetof(Hero, target_yaw)};
    static constexpr HeroScalar<float> yaw_vel{offsetof(Hero, yaw_vel)};
    static constexpr HeroScalar<float> turn_rate{offsetof(Hero, turn_rate)};
    static constexpr HeroScalar<float> target_speed{offsetof(Hero, target_speed)};
    static constexpr HeroScalar<float> speed{offsetof(Hero, speed)};
    static constexpr HeroScalar<int32_t> state_frames{offsetof(Hero, state_frames)};
    static constexpr HeroScalar<int32_t> word_19c{offsetof(Hero, word_19c)};
    static constexpr HeroScalar<int32_t> word_1a0{offsetof(Hero, word_1a0)};
    static constexpr HeroScalar<int32_t> anim_timer{offsetof(Hero, anim_timer)};
    static constexpr HeroScalar<uint32_t> word_1a8{offsetof(Hero, word_1a8)};
    static constexpr HeroScalar<int32_t> word_1ac{offsetof(Hero, word_1ac)};
    static constexpr HeroScalar<int16_t> half_1b0{offsetof(Hero, half_1b0)};
    static constexpr HeroScalar<int16_t> half_1b2{offsetof(Hero, half_1b2)};
    static constexpr HeroScalar<int32_t> word_1b4{offsetof(Hero, word_1b4)};
    static constexpr HeroScalar<int32_t> word_1b8{offsetof(Hero, word_1b8)};
    static constexpr HeroScalar<uint32_t> item_frames{offsetof(Hero, item_frames)};
    static constexpr HeroScalar<int32_t> word_1c0{offsetof(Hero, word_1c0)};
    static constexpr HeroScalar<int32_t> word_1c4{offsetof(Hero, word_1c4)};
    static constexpr HeroScalar<int16_t> half_1c8{offsetof(Hero, half_1c8)};
    static constexpr HeroScalar<int16_t> half_1ca{offsetof(Hero, half_1ca)};
    static constexpr HeroScalar<int32_t> word_1cc{offsetof(Hero, word_1cc)};
    static constexpr HeroScalar<int32_t> word_1d0{offsetof(Hero, word_1d0)};
    static constexpr HeroScalar<int32_t> word_1d4{offsetof(Hero, word_1d4)};
    static constexpr HeroScalar<int16_t> half_1d8{offsetof(Hero, half_1d8)};
    static constexpr HeroScalar<int16_t> half_1da{offsetof(Hero, half_1da)};
    static constexpr HeroScalar<int16_t> half_1dc{offsetof(Hero, half_1dc)};
    static constexpr HeroScalar<int16_t> half_1de{offsetof(Hero, half_1de)};
    static constexpr HeroScalar<int16_t> half_1e0{offsetof(Hero, half_1e0)};
    static constexpr HeroScalar<int16_t> half_1e2{offsetof(Hero, half_1e2)};
    static constexpr HeroScalar<int16_t> half_1e4{offsetof(Hero, half_1e4)};
    static constexpr HeroScalar<int16_t> half_1e6{offsetof(Hero, half_1e6)};
    static constexpr HeroScalar<int16_t> half_1e8{offsetof(Hero, half_1e8)};
    static constexpr HeroScalar<int16_t> push_timer{offsetof(Hero, push_timer)};
    static constexpr HeroScalar<int16_t> half_1ec{offsetof(Hero, half_1ec)};
    static constexpr HeroScalar<int16_t> half_1ee{offsetof(Hero, half_1ee)};
    static constexpr HeroScalar<int16_t> half_1f0{offsetof(Hero, half_1f0)};
    static constexpr HeroScalar<int16_t> half_1f2{offsetof(Hero, half_1f2)};
    static constexpr HeroScalar<int16_t> half_1f4{offsetof(Hero, half_1f4)};
    static constexpr HeroScalar<int16_t> half_1f6{offsetof(Hero, half_1f6)};
    static constexpr HeroScalar<int16_t> half_1f8{offsetof(Hero, half_1f8)};
    static constexpr HeroVec4 slope_normal{offsetof(Hero, slope_normal)};
    static constexpr HeroVec4 vec_210{offsetof(Hero, vec_210)};
    static constexpr HeroScalar<float> float_220{offsetof(Hero, float_220)};
    static constexpr HeroScalar<float> float_224{offsetof(Hero, float_224)};
    static constexpr HeroScalar<float> float_228{offsetof(Hero, float_228)};
    static constexpr HeroScalar<float> float_22c{offsetof(Hero, float_22c)};
    static constexpr HeroScalar<float> float_230{offsetof(Hero, float_230)};
    static constexpr HeroScalar<float> radius{offsetof(Hero, radius)};
    static constexpr HeroScalar<float> float_238{offsetof(Hero, float_238)};
    static constexpr HeroScalar<int32_t> word_23c{offsetof(Hero, word_23c)};
    static constexpr HeroScalar<int32_t> word_240{offsetof(Hero, word_240)};
    static constexpr HeroScalar<float> push_speed{offsetof(Hero, push_speed)};
    static constexpr HeroScalar<float> float_248{offsetof(Hero, float_248)};
    static constexpr HeroScalar<float> float_250{offsetof(Hero, float_250)};
    static constexpr HeroScalar<uint8_t> byte_254{offsetof(Hero, byte_254)};
    static constexpr HeroScalar<uint8_t> byte_255{offsetof(Hero, byte_255)};
    static constexpr HeroScalar<uint8_t> byte_257{offsetof(Hero, byte_257)};
    static constexpr HeroScalar<float> float_258{offsetof(Hero, float_258)};
    static constexpr HeroScalar<float> float_25c{offsetof(Hero, float_25c)};
    static constexpr HeroScalar<int32_t> word_260{offsetof(Hero, word_260)};
    static constexpr HeroVec4 ground_normal{offsetof(Hero, ground_normal)};
    static constexpr HeroVec4 vec_280{offsetof(Hero, vec_280)};
    static constexpr HeroVec4 up{offsetof(Hero, up)};
    static constexpr HeroVec4 ground_point{offsetof(Hero, ground_point)};
    static constexpr HeroVec4 vec_2b0{offsetof(Hero, vec_2b0)};
    static constexpr HeroArray<HeroScalar<float>, 4> floats_2c0{offsetof(Hero, floats_2c0)};
    static constexpr HeroArray<HeroScalar<float>, 4> floats_2c8{offsetof(Hero, floats_2c8)};
    static constexpr HeroArray<HeroScalar<float>, 4> floats_2d0{offsetof(Hero, floats_2d0)};
    static constexpr HeroScalar<float> ground_z{offsetof(Hero, ground_z)};
    static constexpr HeroScalar<float> float_2dc{offsetof(Hero, float_2dc)};
    static constexpr HeroScalar<float> float_2e0{offsetof(Hero, float_2e0)};
    static constexpr HeroScalar<float> move_pitch{offsetof(Hero, move_pitch)};
    static constexpr HeroScalar<float> float_2e8{offsetof(Hero, float_2e8)};
    static constexpr HeroScalar<float> float_2ec{offsetof(Hero, float_2ec)};
    static constexpr HeroScalar<float> water_z{offsetof(Hero, water_z)};
    static constexpr HeroScalar<float> float_2f4{offsetof(Hero, float_2f4)};
    static constexpr HeroScalar<int32_t> word_2f8{offsetof(Hero, word_2f8)};
    static constexpr HeroScalar<int32_t> word_2fc{offsetof(Hero, word_2fc)};
    static constexpr HeroScalar<int32_t> word_300{offsetof(Hero, word_300)};
    static constexpr HeroScalar<float> ground_z_vel{offsetof(Hero, ground_z_vel)};
    static constexpr HeroScalar<int16_t> half_308{offsetof(Hero, half_308)};
    static constexpr HeroScalar<int16_t> half_30a{offsetof(Hero, half_30a)};
    static constexpr HeroScalar<uint16_t> half_30c{offsetof(Hero, half_30c)};
    static constexpr HeroScalar<int16_t> half_30e{offsetof(Hero, half_30e)};
    static constexpr HeroVec4 vec_310{offsetof(Hero, vec_310)};
    static constexpr HeroVec4 vec_320{offsetof(Hero, vec_320)};
    static constexpr HeroVec4 vec_330{offsetof(Hero, vec_330)};
    static constexpr HeroVec4 carry_vel{offsetof(Hero, carry_vel)};
    static constexpr HeroScalar<int32_t> platform_moby{offsetof(Hero, platform_moby)};
    static constexpr HeroScalar<int32_t> platform_latch{offsetof(Hero, platform_latch)};
    static constexpr HeroScalar<float> float_3b0{offsetof(Hero, float_3b0)};
    static constexpr HeroScalar<float> float_3b4{offsetof(Hero, float_3b4)};
    static constexpr HeroScalar<int16_t> half_3b8{offsetof(Hero, half_3b8)};
    static constexpr HeroScalar<int16_t> half_3bc{offsetof(Hero, half_3bc)};
    static constexpr HeroScalar<int16_t> half_3be{offsetof(Hero, half_3be)};
    static constexpr HeroScalar<int32_t> word_3d0{offsetof(Hero, word_3d0)};
    static constexpr HeroScalar<int32_t> word_3d4{offsetof(Hero, word_3d4)};
    static constexpr HeroScalar<float> float_3d8{offsetof(Hero, float_3d8)};
    static constexpr HeroScalar<float> float_3dc{offsetof(Hero, float_3dc)};
    static constexpr HeroScalar<int32_t> word_3e0{offsetof(Hero, word_3e0)};
    static constexpr HeroScalar<int32_t> word_3e4{offsetof(Hero, word_3e4)};
    static constexpr HeroScalar<int32_t> word_3e8{offsetof(Hero, word_3e8)};
    static constexpr HeroScalar<int32_t> word_3ec{offsetof(Hero, word_3ec)};
    static constexpr HeroScalar<float> float_3f0{offsetof(Hero, float_3f0)};
    static constexpr HeroScalar<float> float_3f4{offsetof(Hero, float_3f4)};
    static constexpr HeroScalar<float> float_3f8{offsetof(Hero, float_3f8)};
    static constexpr HeroVec4 vec_400{offsetof(Hero, vec_400)};
    static constexpr HeroScalar<float> apex_z{offsetof(Hero, apex_z)};
    static constexpr HeroScalar<float> float_414{offsetof(Hero, float_414)};
    static constexpr HeroScalar<int32_t> word_418{offsetof(Hero, word_418)};
    static constexpr HeroScalar<int16_t> half_41c{offsetof(Hero, half_41c)};
    static constexpr HeroScalar<int16_t> half_41e{offsetof(Hero, half_41e)};
    static constexpr HeroScalar<int32_t> word_420{offsetof(Hero, word_420)};
    static constexpr HeroScalar<float> float_424{offsetof(Hero, float_424)};
    static constexpr HeroScalar<float> float_428{offsetof(Hero, float_428)};
    static constexpr HeroScalar<float> float_42c{offsetof(Hero, float_42c)};
    static constexpr HeroScalar<float> float_430{offsetof(Hero, float_430)};
    static constexpr HeroScalar<float> float_434{offsetof(Hero, float_434)};
    static constexpr HeroScalar<float> float_438{offsetof(Hero, float_438)};
    static constexpr HeroScalar<float> float_43c{offsetof(Hero, float_43c)};
    static constexpr HeroScalar<float> float_440{offsetof(Hero, float_440)};
    static constexpr HeroScalar<float> float_444{offsetof(Hero, float_444)};
    static constexpr HeroScalar<float> float_448{offsetof(Hero, float_448)};
    static constexpr HeroScalar<int32_t> word_44c{offsetof(Hero, word_44c)};
    static constexpr HeroScalar<int32_t> word_450{offsetof(Hero, word_450)};
    static constexpr HeroScalar<float> float_454{offsetof(Hero, float_454)};
    static constexpr HeroScalar<float> float_458{offsetof(Hero, float_458)};
    static constexpr HeroScalar<float> float_45c{offsetof(Hero, float_45c)};
    static constexpr HeroVec4 vec_460{offsetof(Hero, vec_460)};
    static constexpr HeroVec4 vec_470{offsetof(Hero, vec_470)};
    static constexpr HeroScalar<float> float_480{offsetof(Hero, float_480)};
    static constexpr HeroScalar<float> float_484{offsetof(Hero, float_484)};
    static constexpr HeroScalar<float> float_488{offsetof(Hero, float_488)};
    static constexpr HeroScalar<float> float_48c{offsetof(Hero, float_48c)};
    static constexpr HeroScalar<float> float_490{offsetof(Hero, float_490)};
    static constexpr HeroScalar<float> float_494{offsetof(Hero, float_494)};
    static constexpr HeroScalar<int16_t> half_498{offsetof(Hero, half_498)};
    static constexpr HeroScalar<int16_t> half_49a{offsetof(Hero, half_49a)};
    static constexpr HeroScalar<int16_t> half_49c{offsetof(Hero, half_49c)};
    static constexpr HeroScalar<int16_t> half_49e{offsetof(Hero, half_49e)};
    static constexpr HeroScalar<float> float_4a0{offsetof(Hero, float_4a0)};
    static constexpr HeroScalar<int16_t> half_4a4{offsetof(Hero, half_4a4)};
    static constexpr HeroScalar<int16_t> half_4a6{offsetof(Hero, half_4a6)};
    static constexpr HeroScalar<int16_t> half_4a8{offsetof(Hero, half_4a8)};
    static constexpr HeroScalar<int16_t> half_4aa{offsetof(Hero, half_4aa)};
    static constexpr HeroScalar<int16_t> half_4ac{offsetof(Hero, half_4ac)};
    static constexpr HeroScalar<uint8_t> byte_4ae{offsetof(Hero, byte_4ae)};
    static constexpr HeroScalar<uint8_t> byte_4af{offsetof(Hero, byte_4af)};
    static constexpr HeroScalar<float> comet_gravity{offsetof(Hero, comet_gravity)};
    static constexpr HeroScalar<float> comet_dive{offsetof(Hero, comet_dive)};
    static constexpr HeroScalar<int32_t> word_4bc{offsetof(Hero, word_4bc)};
    static constexpr HeroScalar<float> float_4c0{offsetof(Hero, float_4c0)};
    static constexpr HeroScalar<int32_t> word_4c4{offsetof(Hero, word_4c4)};
    static constexpr HeroVec4 vec_4d0{offsetof(Hero, vec_4d0)};
    static constexpr HeroScalar<float> float_4e0{offsetof(Hero, float_4e0)};
    static constexpr HeroScalar<float> float_4e4{offsetof(Hero, float_4e4)};
    static constexpr HeroScalar<int32_t> word_4e8{offsetof(Hero, word_4e8)};
    static constexpr HeroScalar<float> float_4ec{offsetof(Hero, float_4ec)};
    static constexpr HeroScalar<float> float_4f0{offsetof(Hero, float_4f0)};
    static constexpr HeroScalar<uint32_t> word_4f4{offsetof(Hero, word_4f4)};
    static constexpr HeroScalar<int32_t> word_4f8{offsetof(Hero, word_4f8)};
    static constexpr HeroVec4 vec_500{offsetof(Hero, vec_500)};
    static constexpr HeroVec4 vec_510{offsetof(Hero, vec_510)};
    static constexpr HeroVec4 vec_520{offsetof(Hero, vec_520)};
    static constexpr HeroVec4 vec_530{offsetof(Hero, vec_530)};
    static constexpr HeroVec4 vec_540{offsetof(Hero, vec_540)};
    static constexpr HeroScalar<float> float_550{offsetof(Hero, float_550)};
    static constexpr HeroScalar<float> float_554{offsetof(Hero, float_554)};
    static constexpr HeroScalar<int32_t> word_560{offsetof(Hero, word_560)};
    static constexpr HeroScalar<int32_t> word_564{offsetof(Hero, word_564)};
    static constexpr HeroScalar<float> float_568{offsetof(Hero, float_568)};
    static constexpr HeroScalar<int32_t> word_56c{offsetof(Hero, word_56c)};
    static constexpr HeroScalar<int32_t> word_570{offsetof(Hero, word_570)};
    static constexpr HeroScalar<float> rail_speed{offsetof(Hero, rail_speed)};
    static constexpr HeroScalar<int32_t> rail_step{offsetof(Hero, rail_step)};
    static constexpr HeroScalar<float> float_57c{offsetof(Hero, float_57c)};
    static constexpr HeroScalar<float> float_580{offsetof(Hero, float_580)};
    static constexpr HeroScalar<int32_t> word_584{offsetof(Hero, word_584)};
    static constexpr HeroScalar<float> float_588{offsetof(Hero, float_588)};
    static constexpr HeroScalar<uint32_t> rail_stance{offsetof(Hero, rail_stance)};
    static constexpr HeroScalar<int32_t> word_590{offsetof(Hero, word_590)};
    static constexpr HeroScalar<uint32_t> word_594{offsetof(Hero, word_594)};
    static constexpr HeroScalar<int32_t> word_598{offsetof(Hero, word_598)};
    static constexpr HeroScalar<float> float_59c{offsetof(Hero, float_59c)};
    static constexpr HeroScalar<int32_t> word_5a0{offsetof(Hero, word_5a0)};
    static constexpr HeroScalar<int32_t> word_5a4{offsetof(Hero, word_5a4)};
    static constexpr HeroScalar<int32_t> rail_lean{offsetof(Hero, rail_lean)};
    static constexpr HeroScalar<float> float_5ac{offsetof(Hero, float_5ac)};
    static constexpr HeroScalar<float> rail_base_speed{offsetof(Hero, rail_base_speed)};
    static constexpr HeroScalar<int32_t> word_5b4{offsetof(Hero, word_5b4)};
    static constexpr HeroScalar<int32_t> word_5b8{offsetof(Hero, word_5b8)};
    static constexpr HeroScalar<int16_t> half_5bc{offsetof(Hero, half_5bc)};
    static constexpr HeroScalar<int16_t> half_5be{offsetof(Hero, half_5be)};
    static constexpr HeroScalar<int32_t> word_5c0{offsetof(Hero, word_5c0)};
    static constexpr HeroScalar<int32_t> word_5c4{offsetof(Hero, word_5c4)};
    static constexpr HeroScalar<float> float_5c8{offsetof(Hero, float_5c8)};
    static constexpr HeroScalar<float> float_5cc{offsetof(Hero, float_5cc)};
    static constexpr HeroScalar<float> float_5d0{offsetof(Hero, float_5d0)};
    static constexpr HeroScalar<float> float_5d4{offsetof(Hero, float_5d4)};
    static constexpr HeroScalar<uint32_t> word_5d8{offsetof(Hero, word_5d8)};
    static constexpr HeroScalar<float> float_5dc{offsetof(Hero, float_5dc)};
    static constexpr HeroVec4 vec_5e0{offsetof(Hero, vec_5e0)};
    static constexpr HeroScalar<int32_t> word_5f0{offsetof(Hero, word_5f0)};
    static constexpr HeroScalar<int32_t> word_5f4{offsetof(Hero, word_5f4)};
    static constexpr HeroScalar<float> float_5f8{offsetof(Hero, float_5f8)};
    static constexpr HeroScalar<int32_t> word_5fc{offsetof(Hero, word_5fc)};
    static constexpr HeroScalar<int32_t> path_leave_frames{offsetof(Hero, path_leave_frames)};
    static constexpr HeroScalar<float> path_speed{offsetof(Hero, path_speed)};
    static constexpr HeroScalar<int32_t> word_60c{offsetof(Hero, word_60c)};
    static constexpr HeroScalar<float> path_yaw{offsetof(Hero, path_yaw)};
    static constexpr HeroScalar<float> path_pitch{offsetof(Hero, path_pitch)};
    static constexpr HeroScalar<float> path_spring_speed{offsetof(Hero, path_spring_speed)};
    static constexpr HeroMat4 mat_640{offsetof(Hero, mat_640)};
    static constexpr HeroVec4 vec_680{offsetof(Hero, vec_680)};
    static constexpr HeroScalar<float> float_690{offsetof(Hero, float_690)};
    static constexpr HeroScalar<float> float_694{offsetof(Hero, float_694)};
    static constexpr HeroScalar<int32_t> stroke_timer{offsetof(Hero, stroke_timer)};
    static constexpr HeroScalar<float> float_69c{offsetof(Hero, float_69c)};
    static constexpr HeroScalar<int32_t> word_6a0{offsetof(Hero, word_6a0)};
    static constexpr HeroScalar<uint32_t> word_6a4{offsetof(Hero, word_6a4)};
    static constexpr HeroScalar<float> float_6a8{offsetof(Hero, float_6a8)};
    static constexpr HeroScalar<float> float_6ac{offsetof(Hero, float_6ac)};
    static constexpr HeroScalar<float> float_6b0{offsetof(Hero, float_6b0)};
    static constexpr HeroScalar<float> float_6b4{offsetof(Hero, float_6b4)};
    static constexpr HeroArray<HeroScalar<float>, 4> floats_6d0{offsetof(Hero, floats_6d0)};
    static constexpr HeroArray<HeroScalar<int32_t>, 4> trick_flags{offsetof(Hero, trick_flags)};
    static constexpr HeroScalar<int32_t> combo_tricks{offsetof(Hero, combo_tricks)};
    static constexpr HeroScalar<float> float_6f4{offsetof(Hero, float_6f4)};
    static constexpr HeroScalar<int32_t> word_6f8{offsetof(Hero, word_6f8)};
    static constexpr HeroScalar<int32_t> word_6fc{offsetof(Hero, word_6fc)};
    static constexpr HeroArray<HeroScalar<int32_t>, 4> words_700{offsetof(Hero, words_700)};
    static constexpr HeroScalar<int32_t> trick_turns{offsetof(Hero, trick_turns)};
    static constexpr HeroScalar<uint32_t> word_710{offsetof(Hero, word_710)};
    static constexpr HeroScalar<int32_t> word_714{offsetof(Hero, word_714)};
    static constexpr HeroVec4 vec_720{offsetof(Hero, vec_720)};
    static constexpr HeroVec4 vec_740{offsetof(Hero, vec_740)};
    static constexpr HeroVec4 vec_750{offsetof(Hero, vec_750)};
    static constexpr HeroVec4 vec_760{offsetof(Hero, vec_760)};
    static constexpr HeroVec4 vec_770{offsetof(Hero, vec_770)};
    static constexpr HeroVec4 vec_780{offsetof(Hero, vec_780)};
    static constexpr HeroVec4 vec_790{offsetof(Hero, vec_790)};
    static constexpr HeroArray<HeroScalar<int16_t>, 2> halves_7a0{offsetof(Hero, halves_7a0)};
    static constexpr HeroArray<HeroScalar<int16_t>, 2> halves_7b0{offsetof(Hero, halves_7b0)};
    static constexpr HeroArray<HeroScalar<int16_t>, 2> racer_places{offsetof(Hero, racer_places)};
    static constexpr HeroArray<HeroScalar<float>, 4> floats_7d0{offsetof(Hero, floats_7d0)};
    static constexpr HeroScalar<float> float_854{offsetof(Hero, float_854)};
    static constexpr HeroScalar<float> float_858{offsetof(Hero, float_858)};
    static constexpr HeroScalar<float> float_85c{offsetof(Hero, float_85c)};
    static constexpr HeroScalar<float> float_860{offsetof(Hero, float_860)};
    static constexpr HeroScalar<int32_t> race_boost{offsetof(Hero, race_boost)};
    static constexpr HeroScalar<float> float_868{offsetof(Hero, float_868)};
    static constexpr HeroScalar<uint32_t> board_moby{offsetof(Hero, board_moby)};
    static constexpr HeroScalar<int32_t> word_870{offsetof(Hero, word_870)};
    static constexpr HeroScalar<float> float_874{offsetof(Hero, float_874)};
    static constexpr HeroScalar<float> float_878{offsetof(Hero, float_878)};
    static constexpr HeroScalar<float> float_87c{offsetof(Hero, float_87c)};
    static constexpr HeroScalar<uint32_t> word_880{offsetof(Hero, word_880)};
    static constexpr HeroScalar<int16_t> half_884{offsetof(Hero, half_884)};
    static constexpr HeroScalar<int16_t> half_886{offsetof(Hero, half_886)};
    static constexpr HeroScalar<int16_t> half_888{offsetof(Hero, half_888)};
    static constexpr HeroScalar<int16_t> half_88a{offsetof(Hero, half_88a)};
    static constexpr HeroScalar<uint8_t> byte_88c{offsetof(Hero, byte_88c)};
    static constexpr HeroScalar<uint8_t> byte_88d{offsetof(Hero, byte_88d)};
    static constexpr HeroScalar<uint8_t> board_orbit{offsetof(Hero, board_orbit)};
    static constexpr HeroScalar<uint8_t> byte_88f{offsetof(Hero, byte_88f)};
    static constexpr HeroScalar<int32_t> word_890{offsetof(Hero, word_890)};
    static constexpr HeroScalar<uint32_t> race_frames{offsetof(Hero, race_frames)};
    static constexpr HeroScalar<int16_t> half_898{offsetof(Hero, half_898)};
    static constexpr HeroScalar<int16_t> lap{offsetof(Hero, lap)};
    static constexpr HeroScalar<int16_t> half_89c{offsetof(Hero, half_89c)};
    static constexpr HeroScalar<int16_t> half_89e{offsetof(Hero, half_89e)};
    static constexpr HeroScalar<float> float_8a0{offsetof(Hero, float_8a0)};
    static constexpr HeroScalar<float> float_8a4{offsetof(Hero, float_8a4)};
    static constexpr HeroScalar<int32_t> race_score{offsetof(Hero, race_score)};
    static constexpr HeroScalar<int16_t> half_8ac{offsetof(Hero, half_8ac)};
    static constexpr HeroScalar<uint8_t> byte_8ae{offsetof(Hero, byte_8ae)};
    static constexpr HeroScalar<uint8_t> byte_8af{offsetof(Hero, byte_8af)};
    static constexpr HeroScalar<int16_t> half_8b0{offsetof(Hero, half_8b0)};
    static constexpr HeroScalar<int16_t> half_8b2{offsetof(Hero, half_8b2)};
    static constexpr HeroScalar<uint32_t> word_8b4{offsetof(Hero, word_8b4)};
    static constexpr HeroScalar<float> float_8b8{offsetof(Hero, float_8b8)};
    static constexpr HeroScalar<int16_t> half_8bc{offsetof(Hero, half_8bc)};
    static constexpr HeroScalar<int16_t> half_8be{offsetof(Hero, half_8be)};
    static constexpr HeroScalar<int32_t> race_place{offsetof(Hero, race_place)};
    static constexpr HeroScalar<int32_t> boost_frames{offsetof(Hero, boost_frames)};
    static constexpr HeroScalar<int16_t> half_8c8{offsetof(Hero, half_8c8)};
    static constexpr HeroScalar<uint16_t> half_8ca{offsetof(Hero, half_8ca)};
    static constexpr HeroScalar<int16_t> half_8cc{offsetof(Hero, half_8cc)};
    static constexpr HeroScalar<uint8_t> race_bolt{offsetof(Hero, race_bolt)};
    static constexpr HeroScalar<uint8_t> byte_8cf{offsetof(Hero, byte_8cf)};
    static constexpr HeroScalar<int32_t> word_8e0{offsetof(Hero, word_8e0)};
    static constexpr HeroScalar<float> float_8e4{offsetof(Hero, float_8e4)};
    static constexpr HeroScalar<float> float_8e8{offsetof(Hero, float_8e8)};
    static constexpr HeroScalar<float> float_8ec{offsetof(Hero, float_8ec)};
    static constexpr HeroScalar<int32_t> word_8f0{offsetof(Hero, word_8f0)};
    static constexpr HeroScalar<int32_t> word_8f4{offsetof(Hero, word_8f4)};
    static constexpr HeroScalar<int16_t> half_8f8{offsetof(Hero, half_8f8)};
    static constexpr HeroScalar<float> sink_speed{offsetof(Hero, sink_speed)};
    static constexpr HeroScalar<int16_t> half_900{offsetof(Hero, half_900)};
    static constexpr HeroScalar<int16_t> half_902{offsetof(Hero, half_902)};
    static constexpr HeroScalar<uint16_t> half_904{offsetof(Hero, half_904)};
    static constexpr HeroScalar<uint16_t> half_906{offsetof(Hero, half_906)};
    static constexpr HeroScalar<uint16_t> half_908{offsetof(Hero, half_908)};
    static constexpr HeroScalar<int16_t> half_90a{offsetof(Hero, half_90a)};
    static constexpr HeroScalar<uint16_t> half_90c{offsetof(Hero, half_90c)};
    static constexpr HeroScalar<int16_t> half_90e{offsetof(Hero, half_90e)};
    static constexpr HeroScalar<int32_t> word_910{offsetof(Hero, word_910)};
    static constexpr HeroScalar<int32_t> word_914{offsetof(Hero, word_914)};
    static constexpr HeroVec4 stick_vec{offsetof(Hero, stick_vec)};
    static constexpr HeroScalar<float> stick_r{offsetof(Hero, stick_r)};
    static constexpr HeroScalar<float> stick_b{offsetof(Hero, stick_b)};
    static constexpr HeroScalar<float> stick_a{offsetof(Hero, stick_a)};
    static constexpr HeroScalar<float> float_940{offsetof(Hero, float_940)};
    static constexpr HeroScalar<float> float_944{offsetof(Hero, float_944)};
    static constexpr HeroScalar<float> tilt_0{offsetof(Hero, tilt_0)};
    static constexpr HeroScalar<float> tilt_1{offsetof(Hero, tilt_1)};
    static constexpr HeroScalar<float> tilt_target_0{offsetof(Hero, tilt_target_0)};
    static constexpr HeroScalar<float> tilt_target_1{offsetof(Hero, tilt_target_1)};
    static constexpr HeroScalar<float> reel_speed{offsetof(Hero, reel_speed)};
    static constexpr HeroScalar<uint32_t> riding_moby{offsetof(Hero, riding_moby)};
    static constexpr HeroScalar<int32_t> hook_clear{offsetof(Hero, hook_clear)};
    static constexpr HeroScalar<float> reel_frames{offsetof(Hero, reel_frames)};
    static constexpr HeroScalar<float> float_970{offsetof(Hero, float_970)};
    static constexpr HeroScalar<int32_t> word_974{offsetof(Hero, word_974)};
    static constexpr HeroScalar<int32_t> word_978{offsetof(Hero, word_978)};
    static constexpr HeroScalar<float> rope_len{offsetof(Hero, rope_len)};
    static constexpr HeroScalar<float> rope_len_target{offsetof(Hero, rope_len_target)};
    static constexpr HeroScalar<float> hook_score{offsetof(Hero, hook_score)};
    static constexpr HeroScalar<int32_t> word_988{offsetof(Hero, word_988)};
    static constexpr HeroScalar<uint32_t> word_990{offsetof(Hero, word_990)};
    static constexpr HeroScalar<uint32_t> riding_moby_2{offsetof(Hero, riding_moby_2)};
    static constexpr HeroScalar<float> target_score{offsetof(Hero, target_score)};
    static constexpr HeroScalar<int16_t> half_99c{offsetof(Hero, half_99c)};
    static constexpr HeroScalar<int16_t> target_clear{offsetof(Hero, target_clear)};
    static constexpr HeroScalar<float> swing_rope_rest{offsetof(Hero, swing_rope_rest)};
    static constexpr HeroScalar<float> swing_rope_len{offsetof(Hero, swing_rope_len)};
    static constexpr HeroScalar<float> float_9a8{offsetof(Hero, float_9a8)};
    static constexpr HeroScalar<float> float_9ac{offsetof(Hero, float_9ac)};
    static constexpr HeroScalar<float> float_9b0{offsetof(Hero, float_9b0)};
    static constexpr HeroScalar<float> swing_push{offsetof(Hero, swing_push)};
    static constexpr HeroScalar<float> float_9b8{offsetof(Hero, float_9b8)};
    static constexpr HeroScalar<int16_t> half_9bc{offsetof(Hero, half_9bc)};
    static constexpr HeroScalar<int16_t> half_9be{offsetof(Hero, half_9be)};
    static constexpr HeroScalar<float> float_9c4{offsetof(Hero, float_9c4)};
    static constexpr HeroScalar<float> float_9c8{offsetof(Hero, float_9c8)};
    static constexpr HeroScalar<float> float_9cc{offsetof(Hero, float_9cc)};
    static constexpr HeroScalar<float> carry_heading{offsetof(Hero, carry_heading)};
    static constexpr HeroScalar<float> float_9d4{offsetof(Hero, float_9d4)};
    static constexpr HeroScalar<float> carry_speed{offsetof(Hero, carry_speed)};
    static constexpr HeroScalar<float> carry_pull{offsetof(Hero, carry_pull)};
    static constexpr HeroScalar<float> float_9e4{offsetof(Hero, float_9e4)};
    static constexpr HeroScalar<float> float_9e8{offsetof(Hero, float_9e8)};
    static constexpr HeroVec4 vec_9f0{offsetof(Hero, vec_9f0)};
    static constexpr HeroVec4 vec_a00{offsetof(Hero, vec_a00)};
    static constexpr HeroVec4 vec_a10{offsetof(Hero, vec_a10)};
    static constexpr HeroVec4 vec_a20{offsetof(Hero, vec_a20)};
    static constexpr HeroScalar<uint32_t> word_a50{offsetof(Hero, word_a50)};
    static constexpr HeroScalar<int32_t> word_a54{offsetof(Hero, word_a54)};
    static constexpr HeroScalar<int32_t> word_a58{offsetof(Hero, word_a58)};
    static constexpr HeroScalar<float> float_a5c{offsetof(Hero, float_a5c)};
    static constexpr HeroScalar<int32_t> word_a60{offsetof(Hero, word_a60)};
    static constexpr HeroScalar<int32_t> swing_hit{offsetof(Hero, swing_hit)};
    static constexpr HeroScalar<float> hop_heading{offsetof(Hero, hop_heading)};
    static constexpr HeroScalar<float> float_a6c{offsetof(Hero, float_a6c)};
    static constexpr HeroScalar<float> float_a70{offsetof(Hero, float_a70)};
    static constexpr HeroScalar<float> float_a74{offsetof(Hero, float_a74)};
    static constexpr HeroScalar<float> float_a78{offsetof(Hero, float_a78)};
    static constexpr HeroScalar<int32_t> word_a7c{offsetof(Hero, word_a7c)};
    static constexpr HeroScalar<int32_t> word_a80{offsetof(Hero, word_a80)};
    static constexpr HeroScalar<uint32_t> ridden_moby{offsetof(Hero, ridden_moby)};
    static constexpr HeroScalar<uint32_t> rider_moby{offsetof(Hero, rider_moby)};
    static constexpr HeroScalar<uint32_t> extra_moby{offsetof(Hero, extra_moby)};
    static constexpr HeroScalar<float> anim_speed{offsetof(Hero, anim_speed)};
    static constexpr HeroScalar<float> anim_rate{offsetof(Hero, anim_rate)};
    static constexpr HeroScalar<int32_t> anim_flags{offsetof(Hero, anim_flags)};
    static constexpr HeroScalar<int32_t> word_a9c{offsetof(Hero, word_a9c)};
    static constexpr HeroScalar<uint32_t> scripted_rate_row{offsetof(Hero, scripted_rate_row)};
    static constexpr HeroScalar<uint32_t> scripted_rate_step{offsetof(Hero, scripted_rate_step)};
    static constexpr HeroScalar<float> anim_pos{offsetof(Hero, anim_pos)};
    static constexpr HeroScalar<float> anim_window{offsetof(Hero, anim_window)};
    static constexpr HeroScalar<int32_t> word_ab0{offsetof(Hero, word_ab0)};
    static constexpr HeroScalar<int32_t> anim_set{offsetof(Hero, anim_set)};
    static constexpr HeroScalar<int32_t> word_ab8{offsetof(Hero, word_ab8)};
    static constexpr HeroArray<HeroScalar<uint32_t>, 4> anim_layers{offsetof(Hero, anim_layers)};
    static constexpr HeroArray<HeroScalar<uint32_t>, 4> hand_layers{offsetof(Hero, hand_layers)};
    static constexpr HeroScalar<uint32_t> word_d10{offsetof(Hero, word_d10)};
    static constexpr HeroScalar<int32_t> word_d14{offsetof(Hero, word_d14)};
    static constexpr HeroScalar<float> float_d20{offsetof(Hero, float_d20)};
    static constexpr HeroScalar<int32_t> event_active{offsetof(Hero, event_active)};
    static constexpr HeroScalar<int32_t> event_time{offsetof(Hero, event_time)};
    static constexpr HeroScalar<int32_t> event_range{offsetof(Hero, event_range)};
    static constexpr HeroScalar<int16_t> half_ffc{offsetof(Hero, half_ffc)};
    static constexpr HeroScalar<int16_t> half_ffe{offsetof(Hero, half_ffe)};
    static constexpr HeroScalar<float> float_1004{offsetof(Hero, float_1004)};
    static constexpr HeroScalar<float> float_1008{offsetof(Hero, float_1008)};
    static constexpr HeroScalar<int32_t> word_1010{offsetof(Hero, word_1010)};
    static constexpr HeroScalar<float> float_1014{offsetof(Hero, float_1014)};
    static constexpr HeroScalar<float> float_1018{offsetof(Hero, float_1018)};
    static constexpr HeroArray<HeroVec4, 16> fidget_angles{offsetof(Hero, fidget_angles)};
    static constexpr HeroArray<HeroScalar<int32_t>, 4> fidget_timers{offsetof(Hero, fidget_timers)};
    static constexpr HeroArray<HeroSlotView, sizeof(HeroSlot)> slots{offsetof(Hero, slots)};
    static constexpr HeroScalar<float> float_12a0{offsetof(Hero, float_12a0)};
    static constexpr HeroScalar<float> float_12a4{offsetof(Hero, float_12a4)};
    static constexpr HeroScalar<int32_t> word_12a8{offsetof(Hero, word_12a8)};
    static constexpr HeroScalar<int16_t> half_12ac{offsetof(Hero, half_12ac)};
    static constexpr HeroScalar<uint16_t> half_12ae{offsetof(Hero, half_12ae)};
    static constexpr HeroScalar<uint32_t> word_12b0{offsetof(Hero, word_12b0)};
    static constexpr HeroScalar<uint32_t> word_12b8{offsetof(Hero, word_12b8)};
    static constexpr HeroScalar<float> float_12bc{offsetof(Hero, float_12bc)};
    static constexpr HeroScalar<int16_t> half_12e0{offsetof(Hero, half_12e0)};
    static constexpr HeroScalar<uint8_t> swinging{offsetof(Hero, swinging)};
    static constexpr HeroScalar<uint8_t> byte_12e3{offsetof(Hero, byte_12e3)};
    static constexpr HeroScalar<uint8_t> byte_12e4{offsetof(Hero, byte_12e4)};
    static constexpr HeroScalar<uint8_t> byte_12e5{offsetof(Hero, byte_12e5)};
    static constexpr HeroScalar<uint8_t> lava{offsetof(Hero, lava)};
    static constexpr HeroScalar<uint8_t> byte_12e7{offsetof(Hero, byte_12e7)};
    static constexpr HeroScalar<uint8_t> byte_12e8{offsetof(Hero, byte_12e8)};
    static constexpr HeroScalar<uint8_t> byte_12e9{offsetof(Hero, byte_12e9)};
    static constexpr HeroScalar<uint8_t> byte_12ea{offsetof(Hero, byte_12ea)};
    static constexpr HeroScalar<uint8_t> quicksand{offsetof(Hero, quicksand)};
    static constexpr HeroScalar<uint8_t> byte_12ec{offsetof(Hero, byte_12ec)};
    static constexpr HeroScalar<uint8_t> byte_12ed{offsetof(Hero, byte_12ed)};
    static constexpr HeroScalar<uint8_t> byte_12ee{offsetof(Hero, byte_12ee)};
    static constexpr HeroScalar<uint32_t> ship_moby{offsetof(Hero, ship_moby)};
    static constexpr HeroScalar<int16_t> half_15f4{offsetof(Hero, half_15f4)};
    static constexpr HeroScalar<uint8_t> ship_ammo{offsetof(Hero, ship_ammo)};
    static constexpr HeroScalar<uint8_t> ship_ammo_max{offsetof(Hero, ship_ammo_max)};
    static constexpr HeroScalar<uint8_t> byte_15f8{offsetof(Hero, byte_15f8)};
    static constexpr HeroScalar<uint8_t> byte_15f9{offsetof(Hero, byte_15f9)};
    static constexpr HeroScalar<uint8_t> byte_15fa{offsetof(Hero, byte_15fa)};
    static constexpr HeroScalar<uint8_t> byte_15fb{offsetof(Hero, byte_15fb)};
    static constexpr HeroScalar<float> ship_shield{offsetof(Hero, ship_shield)};
    static constexpr HeroScalar<float> ship_shield_max{offsetof(Hero, ship_shield_max)};
    static constexpr HeroScalar<float> float_1604{offsetof(Hero, float_1604)};
    static constexpr HeroScalar<float> float_1608{offsetof(Hero, float_1608)};
    static constexpr HeroScalar<int16_t> half_160c{offsetof(Hero, half_160c)};
    static constexpr HeroScalar<uint8_t> byte_160e{offsetof(Hero, byte_160e)};
    static constexpr HeroScalar<uint8_t> byte_160f{offsetof(Hero, byte_160f)};
    static constexpr HeroScalar<uint32_t> word_1614{offsetof(Hero, word_1614)};
    static constexpr HeroScalar<uint32_t> moby_2{offsetof(Hero, moby_2)};
    static constexpr HeroScalar<uint32_t> word_1624{offsetof(Hero, word_1624)};
    static constexpr HeroScalar<float> float_1628{offsetof(Hero, float_1628)};
    static constexpr HeroScalar<float> float_162c{offsetof(Hero, float_162c)};
    static constexpr HeroScalar<int32_t> word_1630{offsetof(Hero, word_1630)};
    static constexpr HeroScalar<int16_t> camera_request{offsetof(Hero, camera_request)};
    static constexpr HeroScalar<int16_t> half_1636{offsetof(Hero, half_1636)};
    static constexpr HeroVec4 walk_target{offsetof(Hero, walk_target)};
    static constexpr HeroScalar<int32_t> word_1650{offsetof(Hero, word_1650)};
    static constexpr HeroScalar<int32_t> bounces{offsetof(Hero, bounces)};
    static constexpr HeroScalar<int32_t> word_17ac{offsetof(Hero, word_17ac)};
    static constexpr HeroScalar<int16_t> half_1990{offsetof(Hero, half_1990)};
    static constexpr HeroScalar<float> float_1994{offsetof(Hero, float_1994)};
    static constexpr HeroScalar<float> float_1998{offsetof(Hero, float_1998)};
    static constexpr HeroScalar<float> float_199c{offsetof(Hero, float_199c)};
    static constexpr HeroScalar<float> float_1a34{offsetof(Hero, float_1a34)};
    static constexpr HeroScalar<int16_t> half_1a40{offsetof(Hero, half_1a40)};
    static constexpr HeroScalar<float> float_1a44{offsetof(Hero, float_1a44)};
    static constexpr HeroScalar<float> float_1a48{offsetof(Hero, float_1a48)};
    static constexpr HeroScalar<float> float_1ae4{offsetof(Hero, float_1ae4)};
    static constexpr HeroScalar<int16_t> half_1af0{offsetof(Hero, half_1af0)};
    static constexpr HeroScalar<float> float_1af4{offsetof(Hero, float_1af4)};
    static constexpr HeroScalar<float> float_1af8{offsetof(Hero, float_1af8)};
    static constexpr HeroArray<HeroVec4, 16> pos_ring{offsetof(Hero, pos_ring)};
    static constexpr HeroVec4 cutscene_pos{offsetof(Hero, cutscene_pos)};
    static constexpr HeroVec4 cutscene_rot{offsetof(Hero, cutscene_rot)};
    static constexpr HeroVec4 stick_move{offsetof(Hero, stick_move)};
    static constexpr HeroVec4 vec_1d30{offsetof(Hero, vec_1d30)};
    static constexpr HeroScalar<float> float_1d48{offsetof(Hero, float_1d48)};
    static constexpr HeroArray<HeroVec4, 16> glow_points{offsetof(Hero, glow_points)};
    static constexpr HeroVec4 vec_1d80{offsetof(Hero, vec_1d80)};
    static constexpr HeroScalar<uint8_t> byte_1d91{offsetof(Hero, byte_1d91)};
    static constexpr HeroVec4 vec_1da0{offsetof(Hero, vec_1da0)};
    static constexpr HeroArray<HeroVec4, 16> queue_vec{offsetof(Hero, queue_vec)};
    static constexpr HeroArray<HeroScalar<uint32_t>, 4> queue_word{offsetof(Hero, queue_word)};
    static constexpr HeroArray<HeroScalar<float>, 4> queue_a{offsetof(Hero, queue_a)};
    static constexpr HeroArray<HeroScalar<float>, 4> queue_b{offsetof(Hero, queue_b)};
    static constexpr HeroScalar<int16_t> queue_count{offsetof(Hero, queue_count)};
    static constexpr HeroScalar<int16_t> queued_once{offsetof(Hero, queued_once)};
    static constexpr HeroScalar<int32_t> word_1ec0{offsetof(Hero, word_1ec0)};
    static constexpr HeroScalar<float> float_1ec4{offsetof(Hero, float_1ec4)};
    static constexpr HeroScalar<float> float_1ec8{offsetof(Hero, float_1ec8)};
    static constexpr HeroScalar<float> float_1ecc{offsetof(Hero, float_1ecc)};
    static constexpr HeroScalar<uint32_t> word_1ed0{offsetof(Hero, word_1ed0)};
    static constexpr HeroScalar<uint32_t> word_1ed4{offsetof(Hero, word_1ed4)};
    static constexpr HeroScalar<uint32_t> word_1ed8{offsetof(Hero, word_1ed8)};
    static constexpr HeroScalar<float> float_1edc{offsetof(Hero, float_1edc)};
    static constexpr HeroScalar<float> float_1ee0{offsetof(Hero, float_1ee0)};
    static constexpr HeroScalar<float> float_1ee4{offsetof(Hero, float_1ee4)};
    static constexpr HeroScalar<float> float_1ee8{offsetof(Hero, float_1ee8)};
    static constexpr HeroScalar<float> float_1ef0{offsetof(Hero, float_1ef0)};
    static constexpr HeroScalar<float> float_1efc{offsetof(Hero, float_1efc)};
    static constexpr HeroScalar<float> float_1f00{offsetof(Hero, float_1f00)};
    static constexpr HeroScalar<float> float_1f04{offsetof(Hero, float_1f04)};
    static constexpr HeroScalar<uint32_t> word_1f08{offsetof(Hero, word_1f08)};
    static constexpr HeroVec4 vec_1f10{offsetof(Hero, vec_1f10)};
    static constexpr HeroScalar<uint32_t> word_1f20{offsetof(Hero, word_1f20)};
    static constexpr HeroScalar<uint32_t> word_1f24{offsetof(Hero, word_1f24)};
    static constexpr HeroScalar<uint32_t> word_1f28{offsetof(Hero, word_1f28)};
    static constexpr HeroScalar<float> float_1f2c{offsetof(Hero, float_1f2c)};
    static constexpr HeroScalar<float> float_1f30{offsetof(Hero, float_1f30)};
    static constexpr HeroScalar<float> float_1f34{offsetof(Hero, float_1f34)};
    static constexpr HeroScalar<float> float_1f38{offsetof(Hero, float_1f38)};
    static constexpr HeroScalar<uint8_t> byte_1f3c{offsetof(Hero, byte_1f3c)};
    static constexpr HeroScalar<uint8_t> byte_1f3d{offsetof(Hero, byte_1f3d)};
    static constexpr HeroScalar<uint8_t> byte_1f3e{offsetof(Hero, byte_1f3e)};
    static constexpr HeroScalar<uint8_t> byte_1f3f{offsetof(Hero, byte_1f3f)};
    static constexpr HeroScalar<uint32_t> word_1f40{offsetof(Hero, word_1f40)};
    static constexpr HeroScalar<float> float_1f44{offsetof(Hero, float_1f44)};
    static constexpr HeroScalar<float> float_1f48{offsetof(Hero, float_1f48)};
    static constexpr HeroScalar<float> float_1f4c{offsetof(Hero, float_1f4c)};
    static constexpr HeroScalar<int32_t> word_1fe0{offsetof(Hero, word_1fe0)};
    static constexpr HeroScalar<uint8_t> drone_turn{offsetof(Hero, drone_turn)};
    static constexpr HeroScalar<uint8_t> byte_1ff5{offsetof(Hero, byte_1ff5)};
    static constexpr HeroScalar<uint8_t> drone_count{offsetof(Hero, drone_count)};
    static constexpr HeroScalar<uint8_t> drones_alive{offsetof(Hero, drones_alive)};
    static constexpr HeroScalar<float> swarm_spin{offsetof(Hero, swarm_spin)};
    static constexpr HeroArray<HeroScalar<uint32_t>, 4> swarm_targets{offsetof(Hero, swarm_targets)};
    static constexpr HeroArray<HeroScalar<uint32_t>, 4> swarm_drones{offsetof(Hero, swarm_drones)};
    static constexpr HeroScalar<int32_t> word_2040{offsetof(Hero, word_2040)};
    static constexpr HeroScalar<float> float_2044{offsetof(Hero, float_2044)};
    static constexpr HeroScalar<int32_t> word_2048{offsetof(Hero, word_2048)};
    static constexpr HeroArray<HeroScalar<uint32_t>, 4> suck_slots{offsetof(Hero, suck_slots)};
    static constexpr HeroScalar<int32_t> word_2078{offsetof(Hero, word_2078)};
    static constexpr HeroScalar<uint32_t> word_207c{offsetof(Hero, word_207c)};
    static constexpr HeroScalar<uint32_t> moby{offsetof(Hero, moby)};
    static constexpr HeroScalar<int32_t> state{offsetof(Hero, state)};
    static constexpr HeroScalar<int32_t> word_2088{offsetof(Hero, word_2088)};
    static constexpr HeroScalar<int32_t> substate{offsetof(Hero, substate)};
    static constexpr HeroScalar<int32_t> prev_state{offsetof(Hero, prev_state)};
    static constexpr HeroScalar<int32_t> word_2094{offsetof(Hero, word_2094)};
    static constexpr HeroScalar<int32_t> word_2098{offsetof(Hero, word_2098)};
    static constexpr HeroScalar<int32_t> word_209c{offsetof(Hero, word_209c)};
    static constexpr HeroScalar<int32_t> word_20a0{offsetof(Hero, word_20a0)};
    static constexpr HeroScalar<uint8_t> form{offsetof(Hero, form)};
    static constexpr HeroScalar<uint8_t> byte_20a5{offsetof(Hero, byte_20a5)};
    static constexpr HeroScalar<uint8_t> byte_20a6{offsetof(Hero, byte_20a6)};
    static constexpr HeroScalar<uint8_t> byte_20a7{offsetof(Hero, byte_20a7)};
    static constexpr HeroScalar<uint8_t> holds{offsetof(Hero, holds)};
    static constexpr HeroScalar<uint8_t> byte_20a9{offsetof(Hero, byte_20a9)};
    static constexpr HeroScalar<uint8_t> holds_2{offsetof(Hero, holds_2)};
    static constexpr HeroScalar<uint8_t> byte_20ab{offsetof(Hero, byte_20ab)};
    static constexpr HeroScalar<uint8_t> byte_20ac{offsetof(Hero, byte_20ac)};
    static constexpr HeroScalar<uint8_t> byte_20ad{offsetof(Hero, byte_20ad)};
    static constexpr HeroScalar<uint8_t> item_hidden{offsetof(Hero, item_hidden)};
    static constexpr HeroScalar<uint8_t> byte_20af{offsetof(Hero, byte_20af)};
    static constexpr HeroScalar<uint8_t> byte_20b0{offsetof(Hero, byte_20b0)};
    static constexpr HeroScalar<uint8_t> respawn{offsetof(Hero, respawn)};
    static constexpr HeroScalar<uint8_t> byte_20b2{offsetof(Hero, byte_20b2)};
    static constexpr HeroScalar<uint8_t> move_mode{offsetof(Hero, move_mode)};
    static constexpr HeroScalar<uint8_t> short_bursts{offsetof(Hero, short_bursts)};
    static constexpr HeroScalar<uint8_t> byte_20b5{offsetof(Hero, byte_20b5)};
    static constexpr HeroArray<HeroScalar<int32_t>, 4> slot_requests{offsetof(Hero, slot_requests)};
    static constexpr HeroArray<HeroScalar<int32_t>, 4> slot_kinds{offsetof(Hero, slot_kinds)};
    static constexpr HeroArray<HeroScalar<int32_t>, 4> slot_words_20f0{offsetof(Hero, slot_words_20f0)};
    static constexpr HeroArray<HeroScalar<int32_t>, 4> slot_words_210c{offsetof(Hero, slot_words_210c)};
    static constexpr HeroArray<HeroScalar<float>, 4> ring{offsetof(Hero, ring)};
    static constexpr HeroScalar<int32_t> ring_index{offsetof(Hero, ring_index)};
    static constexpr HeroScalar<int32_t> ring_count{offsetof(Hero, ring_count)};
    static constexpr HeroScalar<int32_t> word_21b0{offsetof(Hero, word_21b0)};
    static constexpr HeroScalar<int32_t> word_21b4{offsetof(Hero, word_21b4)};
    static constexpr HeroScalar<int32_t> word_21b8{offsetof(Hero, word_21b8)};
    static constexpr HeroScalar<int32_t> word_21bc{offsetof(Hero, word_21bc)};
    static constexpr HeroScalar<int32_t> word_21c0{offsetof(Hero, word_21c0)};
    static constexpr HeroArray<HeroScalar<uint8_t>, 1> cheat_ring{offsetof(Hero, cheat_ring)};
    static constexpr HeroScalar<int32_t> cheat_index{offsetof(Hero, cheat_index)};
    static constexpr HeroArray<HeroScalar<int16_t>, 2> delayed_sounds{offsetof(Hero, delayed_sounds)};
    static constexpr HeroArray<HeroScalar<int32_t>, 4> held_slots{offsetof(Hero, held_slots)};
    static constexpr HeroArray<HeroScalar<uint32_t>, 4> held_owners{offsetof(Hero, held_owners)};
    static constexpr HeroScalar<int32_t> word_2270{offsetof(Hero, word_2270)};
    static constexpr HeroScalar<uint32_t> look_target{offsetof(Hero, look_target)};
    static constexpr HeroScalar<uint32_t> attached_moby{offsetof(Hero, attached_moby)};
    static constexpr HeroScalar<uint32_t> word_227c{offsetof(Hero, word_227c)};
    static constexpr HeroScalar<uint32_t> attacker{offsetof(Hero, attacker)};
    static constexpr HeroScalar<int32_t> word_2284{offsetof(Hero, word_2284)};
    static constexpr HeroScalar<float> float_2288{offsetof(Hero, float_2288)};
    static constexpr HeroScalar<float> float_228c{offsetof(Hero, float_228c)};
    static constexpr HeroScalar<float> float_2290{offsetof(Hero, float_2290)};
    static constexpr HeroScalar<uint32_t> word_2294{offsetof(Hero, word_2294)};
    static constexpr HeroScalar<int32_t> word_2298{offsetof(Hero, word_2298)};
    static constexpr HeroScalar<float> stick_tilt{offsetof(Hero, stick_tilt)};
    static constexpr HeroScalar<int32_t> word_22a0{offsetof(Hero, word_22a0)};
    static constexpr HeroScalar<float> float_22a4{offsetof(Hero, float_22a4)};
    static constexpr HeroScalar<int32_t> health{offsetof(Hero, health)};
    static constexpr HeroScalar<uint32_t> word_22ac{offsetof(Hero, word_22ac)};
    static constexpr HeroScalar<int16_t> half_22b0{offsetof(Hero, half_22b0)};
    static constexpr HeroScalar<int16_t> half_22b2{offsetof(Hero, half_22b2)};
    static constexpr HeroScalar<int32_t> word_22b4{offsetof(Hero, word_22b4)};
    static constexpr HeroScalar<float> float_22b8{offsetof(Hero, float_22b8)};
    static constexpr HeroScalar<uint32_t> word_22c0{offsetof(Hero, word_22c0)};
    static constexpr HeroScalar<int32_t> word_22c4{offsetof(Hero, word_22c4)};
    static constexpr HeroScalar<int16_t> leaning{offsetof(Hero, leaning)};
    static constexpr HeroScalar<uint8_t> byte_22ca{offsetof(Hero, byte_22ca)};
    static constexpr HeroScalar<uint8_t> byte_22cb{offsetof(Hero, byte_22cb)};
    static constexpr HeroScalar<int16_t> entry_state{offsetof(Hero, entry_state)};
    static constexpr HeroScalar<int16_t> half_22ce{offsetof(Hero, half_22ce)};
    static constexpr HeroScalar<int16_t> half_22d2{offsetof(Hero, half_22d2)};
    static constexpr HeroScalar<int16_t> half_22d4{offsetof(Hero, half_22d4)};
    static constexpr HeroScalar<int16_t> half_22d6{offsetof(Hero, half_22d6)};
    static constexpr HeroScalar<int16_t> half_22d8{offsetof(Hero, half_22d8)};
    static constexpr HeroScalar<int16_t> half_22da{offsetof(Hero, half_22da)};
    static constexpr HeroScalar<int16_t> scale_index{offsetof(Hero, scale_index)};
    static constexpr HeroScalar<int16_t> half_22de{offsetof(Hero, half_22de)};
    static constexpr HeroScalar<int16_t> half_22e0{offsetof(Hero, half_22e0)};
    static constexpr HeroScalar<int32_t> glow_colour{offsetof(Hero, glow_colour)};
    static constexpr HeroScalar<float> glow_phase_0{offsetof(Hero, glow_phase_0)};
    static constexpr HeroScalar<float> glow_phase_1{offsetof(Hero, glow_phase_1)};
    static constexpr HeroScalar<float> glow_phase_2{offsetof(Hero, glow_phase_2)};
    static constexpr HeroScalar<int32_t> word_22f4{offsetof(Hero, word_22f4)};
    static constexpr HeroScalar<uint32_t> tint{offsetof(Hero, tint)};
    static constexpr HeroScalar<int16_t> half_22fc{offsetof(Hero, half_22fc)};
    static constexpr HeroScalar<int16_t> half_22fe{offsetof(Hero, half_22fe)};
    static constexpr HeroScalar<uint32_t> word_2300{offsetof(Hero, word_2300)};
};

// The hero's block.
[[gnu::always_inline]] inline HeroView hero_view() { return {}; }

}  // namespace rac1

#endif  // RAC1_GAME_HERO_HERO_H
