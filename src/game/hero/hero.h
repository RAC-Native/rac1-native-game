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
//   hero_view().pos.x                 a vector's lane, a float field
//   hero_view().pos.ref()             a vector's (matrix's) host reference into the block (V() / M())
//   hero_view().speed.ee_addr()       the field's EE address, for a callee that takes one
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

#include <cstddef>
#include <cstdint>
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
    uint8_t pad_30[0x4];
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
    uint8_t pad_00c0[0x10];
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
    uint8_t pad_019c[0x14];
    int16_t half_1b0;            // +0x01b0 role unknown
    uint8_t pad_01b2[0x2];
    int32_t word_1b4;            // +0x01b4 role unknown
    uint8_t pad_01b8[0x8];
    int32_t word_1c0;            // +0x01c0 role unknown
    uint8_t pad_01c4[0x4];
    int16_t half_1c8;            // +0x01c8 role unknown
    int16_t half_1ca;            // +0x01ca role unknown
    int32_t word_1cc;            // +0x01cc role unknown
    uint8_t pad_01d0[0xa];
    int16_t half_1da;            // +0x01da role unknown
    int16_t half_1dc;            // +0x01dc role unknown
    uint8_t pad_01de[0x6];
    int16_t half_1e4;            // +0x01e4 role unknown
    uint8_t pad_01e6[0x8];
    int16_t half_1ee;            // +0x01ee role unknown
    int16_t half_1f0;            // +0x01f0 role unknown
    uint8_t pad_01f2[0x2];
    int16_t half_1f4;            // +0x01f4 role unknown
    uint8_t pad_01f6[0x2];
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
    uint8_t pad_0244[0x4];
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
    uint8_t pad_0310[0xa0];
    float float_3b0;             // +0x03b0 role unknown
    float float_3b4;             // +0x03b4 role unknown
    uint8_t pad_03b8[0x6];
    int16_t half_3be;            // +0x03be role unknown
    uint8_t pad_03c0[0x10];
    int32_t word_3d0;            // +0x03d0 role unknown
    int32_t word_3d4;            // +0x03d4 role unknown
    uint8_t pad_03d8[0xc];
    int32_t word_3e4;            // +0x03e4 role unknown
    int32_t word_3e8;            // +0x03e8 role unknown
    int32_t word_3ec;            // +0x03ec role unknown
    float float_3f0;             // +0x03f0 role unknown
    float float_3f4;             // +0x03f4 role unknown
    uint8_t pad_03f8[0x8];
    Vec4 vec_400;                // +0x0400 role unknown
    uint8_t pad_0410[0x4];
    float float_414;             // +0x0414 role unknown
    int32_t word_418;            // +0x0418 role unknown
    int16_t half_41c;            // +0x041c role unknown
    int16_t half_41e;            // +0x041e role unknown
    int32_t word_420;            // +0x0420 role unknown
    uint8_t pad_0424[0x4];
    float float_428;             // +0x0428 role unknown
    float float_42c;             // +0x042c role unknown
    float float_430;             // +0x0430 role unknown
    float float_434;             // +0x0434 role unknown
    float float_438;             // +0x0438 role unknown
    float float_43c;             // +0x043c role unknown
    uint8_t pad_0440[0xc];
    int32_t word_44c;            // +0x044c role unknown
    int32_t word_450;            // +0x0450 role unknown
    float float_454;             // +0x0454 role unknown
    float float_458;             // +0x0458 role unknown
    float float_45c;             // +0x045c role unknown
    Vec4 vec_460;                // +0x0460 role unknown
    Vec4 vec_470;                // +0x0470 role unknown
    uint8_t pad_0480[0x8];
    float float_488;             // +0x0488 role unknown
    float float_48c;             // +0x048c role unknown
    uint8_t pad_0490[0x8];
    int16_t half_498;            // +0x0498 role unknown
    uint8_t pad_049a[0x2];
    int16_t half_49c;            // +0x049c role unknown
    int16_t half_49e;            // +0x049e role unknown
    float float_4a0;             // +0x04a0 role unknown
    int16_t half_4a4;            // +0x04a4 role unknown
    uint8_t pad_04a6[0x2];
    int16_t half_4a8;            // +0x04a8 role unknown
    uint8_t pad_04aa[0x26];
    Vec4 vec_4d0;                // +0x04d0 role unknown
    float float_4e0;             // +0x04e0 role unknown
    float float_4e4;             // +0x04e4 role unknown
    int32_t word_4e8;            // +0x04e8 role unknown
    uint8_t pad_04ec[0x8];
    uint32_t word_4f4;           // +0x04f4 role unknown
    int32_t word_4f8;            // +0x04f8 role unknown
    uint8_t pad_04fc[0x4];
    Vec4 vec_500;                // +0x0500 role unknown
    uint8_t pad_0510[0x50];
    int32_t word_560;            // +0x0560 role unknown
    int32_t word_564;            // +0x0564 role unknown
    float float_568;             // +0x0568 role unknown
    int32_t word_56c;            // +0x056c role unknown
    int32_t word_570;            // +0x0570 role unknown
    uint8_t pad_0574[0x8];
    float float_57c;             // +0x057c role unknown
    float float_580;             // +0x0580 role unknown
    int32_t word_584;            // +0x0584 role unknown
    uint8_t pad_0588[0x3c];
    int32_t word_5c4;            // +0x05c4 role unknown
    uint8_t pad_05c8[0x8];
    float float_5d0;             // +0x05d0 role unknown
    uint8_t pad_05d4[0x4];
    uint32_t word_5d8;           // +0x05d8 role unknown
    uint8_t pad_05dc[0x4];
    Vec4 vec_5e0;                // +0x05e0 role unknown
    int32_t word_5f0;            // +0x05f0 role unknown
    int32_t word_5f4;            // +0x05f4 role unknown
    float float_5f8;             // +0x05f8 role unknown
    int32_t word_5fc;            // +0x05fc role unknown
    uint8_t pad_0600[0xc];
    int32_t word_60c;            // +0x060c role unknown
    uint8_t pad_0610[0x30];
    Mat4 mat_640;                // +0x0640 role unknown
    Vec4 vec_680;                // +0x0680 role unknown
    uint8_t pad_0690[0x18];
    float float_6a8;             // +0x06a8 role unknown
    float float_6ac;             // +0x06ac role unknown
    float float_6b0;             // +0x06b0 role unknown
    float float_6b4;             // +0x06b4 role unknown
    uint8_t pad_06b8[0x1b4];
    uint32_t board_moby;         // +0x086c his board, the moby attached to his hand
    uint8_t pad_0870[0x4c];
    int16_t half_8bc;            // +0x08bc role unknown
    uint8_t pad_08be[0x10];
    uint8_t race_bolt;           // +0x08ce the race's bolt (carried or not)
    uint8_t pad_08cf[0x35];
    uint16_t half_904;           // +0x0904 role unknown
    uint16_t half_906;           // +0x0906 role unknown
    uint16_t half_908;           // +0x0908 role unknown
    uint8_t pad_090a[0x16];
    Vec4 stick_vec;              // +0x0920 the stick as a vector (stick_r, stick_a, stick_b as spherical angles)
    float stick_r;               // +0x0930 the stick's length
    float stick_b;               // +0x0934 the stick's second angle
    float stick_a;               // +0x0938 the stick's first angle
    uint8_t pad_093c[0x4];
    float float_940;             // +0x0940 role unknown
    float float_944;             // +0x0944 role unknown
    uint8_t pad_0948[0x1c];
    uint32_t riding_moby;        // +0x0964 the moby of his riding states (a moby link)
    uint8_t pad_0968[0x2c];
    uint32_t riding_moby_2;      // +0x0994 the second moby of his riding states (a moby link)
    uint8_t pad_0998[0xbc];
    int32_t word_a54;            // +0x0a54 role unknown
    int32_t word_a58;            // +0x0a58 role unknown
    float float_a5c;             // +0x0a5c role unknown
    int32_t word_a60;            // +0x0a60 role unknown
    int32_t swing_hit;           // +0x0a64 the hit sound played once per swing
    uint8_t pad_0a68[0xc];
    float float_a74;             // +0x0a74 role unknown
    float float_a78;             // +0x0a78 role unknown
    uint8_t pad_0a7c[0x4];
    int32_t word_a80;            // +0x0a80 role unknown
    uint8_t pad_0a84[0x4];
    uint32_t rider_moby;         // +0x0a88 the rider moby attached to him
    uint8_t pad_0a8c[0x4];
    float anim_speed;            // +0x0a90 his animation's speed
    float anim_rate;             // +0x0a94 his animation's rate
    int32_t anim_flags;          // +0x0a98 his animation's flags (bit 1: the looping table wraps)
    int32_t word_a9c;            // +0x0a9c role unknown
    uint8_t pad_0aa0[0x8];
    float anim_pos;              // +0x0aa8 the position in the looping table
    float anim_window;           // +0x0aac the looping table's window
    uint8_t pad_0ab0[0x250];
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
    uint8_t pad_12b0[0x30];
    int16_t half_12e0;           // +0x12e0 role unknown
    uint8_t swinging;            // +0x12e2 he swings
    uint8_t pad_12e3[0x1];
    uint8_t byte_12e4;           // +0x12e4 role unknown
    uint8_t pad_12e5[0x2];
    uint8_t byte_12e7;           // +0x12e7 role unknown
    uint8_t pad_12e8[0x5];
    uint8_t byte_12ed;           // +0x12ed role unknown
    uint8_t pad_12ee[0x302];
    uint32_t ship_moby;          // +0x15f0 the ship he flies (a moby link)
    uint8_t pad_15f4[0x2c];
    uint32_t moby_2;             // +0x1620 a second moby (a moby link)
    uint8_t pad_1624[0x4];
    float float_1628;            // +0x1628 role unknown
    uint8_t pad_162c[0x4d4];
    Vec4 pos_ring[32];           // +0x1b00 a ring of 32 of his positions (index +0x21b0, count +0x21b4), stepped back through by the collision resolve
    uint8_t pad_1d00[0x20];
    Vec4 stick_move;             // +0x1d20 the move vector from the stick
    uint8_t pad_1d30[0x50];
    Vec4 vec_1d80;               // +0x1d80 role unknown
    uint8_t pad_1d90[0x40];
    Vec4 queue_vec[8];           // +0x1dd0 the queue's vectors
    uint32_t queue_word[8];      // +0x1e50 the queue's words
    float queue_a[8];            // +0x1e70 the queue's first floats
    float queue_b[8];            // +0x1e90 the queue's second floats
    int16_t queue_count;         // +0x1eb0 the queue's count
    int16_t queued_once;         // +0x1eb2 the hero moby queued once
    uint8_t pad_1eb4[0x141];
    uint8_t byte_1ff5;           // +0x1ff5 role unknown
    uint8_t pad_1ff6[0x4a];
    int32_t word_2040;           // +0x2040 role unknown
    float float_2044;            // +0x2044 role unknown
    int32_t word_2048;           // +0x2048 role unknown
    uint8_t pad_204c[0x34];
    uint32_t moby;               // +0x2080 his moby (a moby link)
    int32_t state;               // +0x2084 his state
    int32_t word_2088;           // +0x2088 role unknown
    int32_t substate;            // +0x208c his sub-state
    uint8_t pad_2090[0x4];
    int32_t word_2094;           // +0x2094 role unknown
    uint8_t pad_2098[0x8];
    int32_t word_20a0;           // +0x20a0 role unknown
    uint8_t form;                // +0x20a4 his form (1: Clank)
    uint8_t byte_20a5;           // +0x20a5 role unknown
    uint8_t byte_20a6;           // +0x20a6 role unknown
    uint8_t byte_20a7;           // +0x20a7 role unknown
    uint8_t holds;               // +0x20a8 he holds a moby
    uint8_t pad_20a9[0x1];
    uint8_t holds_2;             // +0x20aa he holds a moby (the second flag)
    uint8_t byte_20ab;           // +0x20ab role unknown
    uint8_t byte_20ac;           // +0x20ac role unknown
    uint8_t pad_20ad[0x2];
    uint8_t byte_20af;           // +0x20af role unknown
    uint8_t pad_20b0[0x3];
    uint8_t move_mode;           // +0x20b3 his move mode
    uint8_t pad_20b4[0x4];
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
    uint8_t pad_2258[0x1c];
    uint32_t look_target;        // +0x2274 the look target of his head
    uint8_t pad_2278[0x1c];
    uint32_t word_2294;          // +0x2294 role unknown
    int32_t word_2298;           // +0x2298 role unknown
    float stick_tilt;            // +0x229c the stick's tilt
    int32_t word_22a0;           // +0x22a0 role unknown
    float float_22a4;            // +0x22a4 role unknown
    int32_t health;              // +0x22a8 his health
    uint8_t pad_22ac[0x8];
    int32_t word_22b4;           // +0x22b4 role unknown
    uint8_t pad_22b8[0x10];
    int16_t leaning;             // +0x22c8 he leans against a wall
    uint8_t pad_22ca[0x1];
    uint8_t byte_22cb;           // +0x22cb role unknown
    uint8_t pad_22cc[0x2];
    int16_t half_22ce;           // +0x22ce role unknown
    uint8_t pad_22d0[0x8];
    int16_t half_22d8;           // +0x22d8 role unknown
    int16_t half_22da;           // +0x22da role unknown
    int16_t scale_index;         // +0x22dc the scale curve's index
    int16_t half_22de;           // +0x22de role unknown
    uint8_t pad_22e0[0x14];
    int32_t word_22f4;           // +0x22f4 role unknown
    uint32_t tint;               // +0x22f8 his tint
    uint8_t pad_22fc[0x14];
};
static_assert(sizeof(Hero) == 0x2310);
static_assert(offsetof(Hero, matrix) == 0x0);
static_assert(offsetof(Hero, move_matrix) == 0x40);
static_assert(offsetof(Hero, pos) == 0x80);
static_assert(offsetof(Hero, rot) == 0x90);
static_assert(offsetof(Hero, rot_vel_x) == 0xa0);
static_assert(offsetof(Hero, rot_vel_y) == 0xa4);
static_assert(offsetof(Hero, vec_b0) == 0xb0);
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
static_assert(offsetof(Hero, half_1b0) == 0x1b0);
static_assert(offsetof(Hero, word_1b4) == 0x1b4);
static_assert(offsetof(Hero, word_1c0) == 0x1c0);
static_assert(offsetof(Hero, half_1c8) == 0x1c8);
static_assert(offsetof(Hero, half_1ca) == 0x1ca);
static_assert(offsetof(Hero, word_1cc) == 0x1cc);
static_assert(offsetof(Hero, half_1da) == 0x1da);
static_assert(offsetof(Hero, half_1dc) == 0x1dc);
static_assert(offsetof(Hero, half_1e4) == 0x1e4);
static_assert(offsetof(Hero, half_1ee) == 0x1ee);
static_assert(offsetof(Hero, half_1f0) == 0x1f0);
static_assert(offsetof(Hero, half_1f4) == 0x1f4);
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
static_assert(offsetof(Hero, float_3b0) == 0x3b0);
static_assert(offsetof(Hero, float_3b4) == 0x3b4);
static_assert(offsetof(Hero, half_3be) == 0x3be);
static_assert(offsetof(Hero, word_3d0) == 0x3d0);
static_assert(offsetof(Hero, word_3d4) == 0x3d4);
static_assert(offsetof(Hero, word_3e4) == 0x3e4);
static_assert(offsetof(Hero, word_3e8) == 0x3e8);
static_assert(offsetof(Hero, word_3ec) == 0x3ec);
static_assert(offsetof(Hero, float_3f0) == 0x3f0);
static_assert(offsetof(Hero, float_3f4) == 0x3f4);
static_assert(offsetof(Hero, vec_400) == 0x400);
static_assert(offsetof(Hero, float_414) == 0x414);
static_assert(offsetof(Hero, word_418) == 0x418);
static_assert(offsetof(Hero, half_41c) == 0x41c);
static_assert(offsetof(Hero, half_41e) == 0x41e);
static_assert(offsetof(Hero, word_420) == 0x420);
static_assert(offsetof(Hero, float_428) == 0x428);
static_assert(offsetof(Hero, float_42c) == 0x42c);
static_assert(offsetof(Hero, float_430) == 0x430);
static_assert(offsetof(Hero, float_434) == 0x434);
static_assert(offsetof(Hero, float_438) == 0x438);
static_assert(offsetof(Hero, float_43c) == 0x43c);
static_assert(offsetof(Hero, word_44c) == 0x44c);
static_assert(offsetof(Hero, word_450) == 0x450);
static_assert(offsetof(Hero, float_454) == 0x454);
static_assert(offsetof(Hero, float_458) == 0x458);
static_assert(offsetof(Hero, float_45c) == 0x45c);
static_assert(offsetof(Hero, vec_460) == 0x460);
static_assert(offsetof(Hero, vec_470) == 0x470);
static_assert(offsetof(Hero, float_488) == 0x488);
static_assert(offsetof(Hero, float_48c) == 0x48c);
static_assert(offsetof(Hero, half_498) == 0x498);
static_assert(offsetof(Hero, half_49c) == 0x49c);
static_assert(offsetof(Hero, half_49e) == 0x49e);
static_assert(offsetof(Hero, float_4a0) == 0x4a0);
static_assert(offsetof(Hero, half_4a4) == 0x4a4);
static_assert(offsetof(Hero, half_4a8) == 0x4a8);
static_assert(offsetof(Hero, vec_4d0) == 0x4d0);
static_assert(offsetof(Hero, float_4e0) == 0x4e0);
static_assert(offsetof(Hero, float_4e4) == 0x4e4);
static_assert(offsetof(Hero, word_4e8) == 0x4e8);
static_assert(offsetof(Hero, word_4f4) == 0x4f4);
static_assert(offsetof(Hero, word_4f8) == 0x4f8);
static_assert(offsetof(Hero, vec_500) == 0x500);
static_assert(offsetof(Hero, word_560) == 0x560);
static_assert(offsetof(Hero, word_564) == 0x564);
static_assert(offsetof(Hero, float_568) == 0x568);
static_assert(offsetof(Hero, word_56c) == 0x56c);
static_assert(offsetof(Hero, word_570) == 0x570);
static_assert(offsetof(Hero, float_57c) == 0x57c);
static_assert(offsetof(Hero, float_580) == 0x580);
static_assert(offsetof(Hero, word_584) == 0x584);
static_assert(offsetof(Hero, word_5c4) == 0x5c4);
static_assert(offsetof(Hero, float_5d0) == 0x5d0);
static_assert(offsetof(Hero, word_5d8) == 0x5d8);
static_assert(offsetof(Hero, vec_5e0) == 0x5e0);
static_assert(offsetof(Hero, word_5f0) == 0x5f0);
static_assert(offsetof(Hero, word_5f4) == 0x5f4);
static_assert(offsetof(Hero, float_5f8) == 0x5f8);
static_assert(offsetof(Hero, word_5fc) == 0x5fc);
static_assert(offsetof(Hero, word_60c) == 0x60c);
static_assert(offsetof(Hero, mat_640) == 0x640);
static_assert(offsetof(Hero, vec_680) == 0x680);
static_assert(offsetof(Hero, float_6a8) == 0x6a8);
static_assert(offsetof(Hero, float_6ac) == 0x6ac);
static_assert(offsetof(Hero, float_6b0) == 0x6b0);
static_assert(offsetof(Hero, float_6b4) == 0x6b4);
static_assert(offsetof(Hero, board_moby) == 0x86c);
static_assert(offsetof(Hero, half_8bc) == 0x8bc);
static_assert(offsetof(Hero, race_bolt) == 0x8ce);
static_assert(offsetof(Hero, half_904) == 0x904);
static_assert(offsetof(Hero, half_906) == 0x906);
static_assert(offsetof(Hero, half_908) == 0x908);
static_assert(offsetof(Hero, stick_vec) == 0x920);
static_assert(offsetof(Hero, stick_r) == 0x930);
static_assert(offsetof(Hero, stick_b) == 0x934);
static_assert(offsetof(Hero, stick_a) == 0x938);
static_assert(offsetof(Hero, float_940) == 0x940);
static_assert(offsetof(Hero, float_944) == 0x944);
static_assert(offsetof(Hero, riding_moby) == 0x964);
static_assert(offsetof(Hero, riding_moby_2) == 0x994);
static_assert(offsetof(Hero, word_a54) == 0xa54);
static_assert(offsetof(Hero, word_a58) == 0xa58);
static_assert(offsetof(Hero, float_a5c) == 0xa5c);
static_assert(offsetof(Hero, word_a60) == 0xa60);
static_assert(offsetof(Hero, swing_hit) == 0xa64);
static_assert(offsetof(Hero, float_a74) == 0xa74);
static_assert(offsetof(Hero, float_a78) == 0xa78);
static_assert(offsetof(Hero, word_a80) == 0xa80);
static_assert(offsetof(Hero, rider_moby) == 0xa88);
static_assert(offsetof(Hero, anim_speed) == 0xa90);
static_assert(offsetof(Hero, anim_rate) == 0xa94);
static_assert(offsetof(Hero, anim_flags) == 0xa98);
static_assert(offsetof(Hero, word_a9c) == 0xa9c);
static_assert(offsetof(Hero, anim_pos) == 0xaa8);
static_assert(offsetof(Hero, anim_window) == 0xaac);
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
static_assert(offsetof(Hero, half_12e0) == 0x12e0);
static_assert(offsetof(Hero, swinging) == 0x12e2);
static_assert(offsetof(Hero, byte_12e4) == 0x12e4);
static_assert(offsetof(Hero, byte_12e7) == 0x12e7);
static_assert(offsetof(Hero, byte_12ed) == 0x12ed);
static_assert(offsetof(Hero, ship_moby) == 0x15f0);
static_assert(offsetof(Hero, moby_2) == 0x1620);
static_assert(offsetof(Hero, float_1628) == 0x1628);
static_assert(offsetof(Hero, pos_ring) == 0x1b00);
static_assert(offsetof(Hero, stick_move) == 0x1d20);
static_assert(offsetof(Hero, vec_1d80) == 0x1d80);
static_assert(offsetof(Hero, queue_vec) == 0x1dd0);
static_assert(offsetof(Hero, queue_word) == 0x1e50);
static_assert(offsetof(Hero, queue_a) == 0x1e70);
static_assert(offsetof(Hero, queue_b) == 0x1e90);
static_assert(offsetof(Hero, queue_count) == 0x1eb0);
static_assert(offsetof(Hero, queued_once) == 0x1eb2);
static_assert(offsetof(Hero, byte_1ff5) == 0x1ff5);
static_assert(offsetof(Hero, word_2040) == 0x2040);
static_assert(offsetof(Hero, float_2044) == 0x2044);
static_assert(offsetof(Hero, word_2048) == 0x2048);
static_assert(offsetof(Hero, moby) == 0x2080);
static_assert(offsetof(Hero, state) == 0x2084);
static_assert(offsetof(Hero, word_2088) == 0x2088);
static_assert(offsetof(Hero, substate) == 0x208c);
static_assert(offsetof(Hero, word_2094) == 0x2094);
static_assert(offsetof(Hero, word_20a0) == 0x20a0);
static_assert(offsetof(Hero, form) == 0x20a4);
static_assert(offsetof(Hero, byte_20a5) == 0x20a5);
static_assert(offsetof(Hero, byte_20a6) == 0x20a6);
static_assert(offsetof(Hero, byte_20a7) == 0x20a7);
static_assert(offsetof(Hero, holds) == 0x20a8);
static_assert(offsetof(Hero, holds_2) == 0x20aa);
static_assert(offsetof(Hero, byte_20ab) == 0x20ab);
static_assert(offsetof(Hero, byte_20ac) == 0x20ac);
static_assert(offsetof(Hero, byte_20af) == 0x20af);
static_assert(offsetof(Hero, move_mode) == 0x20b3);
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
static_assert(offsetof(Hero, look_target) == 0x2274);
static_assert(offsetof(Hero, word_2294) == 0x2294);
static_assert(offsetof(Hero, word_2298) == 0x2298);
static_assert(offsetof(Hero, stick_tilt) == 0x229c);
static_assert(offsetof(Hero, word_22a0) == 0x22a0);
static_assert(offsetof(Hero, float_22a4) == 0x22a4);
static_assert(offsetof(Hero, health) == 0x22a8);
static_assert(offsetof(Hero, word_22b4) == 0x22b4);
static_assert(offsetof(Hero, leaning) == 0x22c8);
static_assert(offsetof(Hero, byte_22cb) == 0x22cb);
static_assert(offsetof(Hero, half_22ce) == 0x22ce);
static_assert(offsetof(Hero, half_22d8) == 0x22d8);
static_assert(offsetof(Hero, half_22da) == 0x22da);
static_assert(offsetof(Hero, scale_index) == 0x22dc);
static_assert(offsetof(Hero, half_22de) == 0x22de);
static_assert(offsetof(Hero, word_22f4) == 0x22f4);
static_assert(offsetof(Hero, tint) == 0x22f8);

// The view's implementation: the block lives in EE memory at the original's address.
namespace hero_detail {
[[gnu::always_inline]] inline uint32_t ee_base() { return g::PLAYER; }
// A read of the field at `off` as T, through the EE accessor the original uses for T.
template <typename T>
[[gnu::always_inline]] inline T load(uint32_t off) {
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
// the value given as those take it.
template <typename T>
[[gnu::always_inline]] inline void store(uint32_t off, std::conditional_t<std::is_same_v<T, float>, float, std::conditional_t<sizeof(T) == 8, uint64_t, uint32_t>> v) {
    const uint32_t a = ee_base() + off;
    if constexpr (std::is_same_v<T, float>) swc1(a, v);
    else if constexpr (sizeof(T) == 4) sw(a, v);
    else if constexpr (sizeof(T) == 2) sh(a, v);
    else if constexpr (sizeof(T) == 1) sb(a, v);
    else sd(a, v);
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
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_base() + off_; }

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
    [[gnu::always_inline]] Vec4& ref() const { return V(hero_detail::ee_base() + off_); }
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_base() + off_; }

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
    [[gnu::always_inline]] Mat4& ref() const { return M(hero_detail::ee_base() + off_); }
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_base() + off_; }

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
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_base() + off_; }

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
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_base() + off_; }

private:
    uint32_t off_;
};

// The block's fields by name (Hero's), each reaching its bytes through the view's implementation.
struct HeroView {
    static constexpr HeroMat4 matrix{offsetof(Hero, matrix)};
    static constexpr HeroMat4 move_matrix{offsetof(Hero, move_matrix)};
    static constexpr HeroVec4 pos{offsetof(Hero, pos)};
    static constexpr HeroVec4 rot{offsetof(Hero, rot)};
    static constexpr HeroScalar<float> rot_vel_x{offsetof(Hero, rot_vel_x)};
    static constexpr HeroScalar<float> rot_vel_y{offsetof(Hero, rot_vel_y)};
    static constexpr HeroVec4 vec_b0{offsetof(Hero, vec_b0)};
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
    static constexpr HeroScalar<int16_t> half_1b0{offsetof(Hero, half_1b0)};
    static constexpr HeroScalar<int32_t> word_1b4{offsetof(Hero, word_1b4)};
    static constexpr HeroScalar<int32_t> word_1c0{offsetof(Hero, word_1c0)};
    static constexpr HeroScalar<int16_t> half_1c8{offsetof(Hero, half_1c8)};
    static constexpr HeroScalar<int16_t> half_1ca{offsetof(Hero, half_1ca)};
    static constexpr HeroScalar<int32_t> word_1cc{offsetof(Hero, word_1cc)};
    static constexpr HeroScalar<int16_t> half_1da{offsetof(Hero, half_1da)};
    static constexpr HeroScalar<int16_t> half_1dc{offsetof(Hero, half_1dc)};
    static constexpr HeroScalar<int16_t> half_1e4{offsetof(Hero, half_1e4)};
    static constexpr HeroScalar<int16_t> half_1ee{offsetof(Hero, half_1ee)};
    static constexpr HeroScalar<int16_t> half_1f0{offsetof(Hero, half_1f0)};
    static constexpr HeroScalar<int16_t> half_1f4{offsetof(Hero, half_1f4)};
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
    static constexpr HeroScalar<float> float_3b0{offsetof(Hero, float_3b0)};
    static constexpr HeroScalar<float> float_3b4{offsetof(Hero, float_3b4)};
    static constexpr HeroScalar<int16_t> half_3be{offsetof(Hero, half_3be)};
    static constexpr HeroScalar<int32_t> word_3d0{offsetof(Hero, word_3d0)};
    static constexpr HeroScalar<int32_t> word_3d4{offsetof(Hero, word_3d4)};
    static constexpr HeroScalar<int32_t> word_3e4{offsetof(Hero, word_3e4)};
    static constexpr HeroScalar<int32_t> word_3e8{offsetof(Hero, word_3e8)};
    static constexpr HeroScalar<int32_t> word_3ec{offsetof(Hero, word_3ec)};
    static constexpr HeroScalar<float> float_3f0{offsetof(Hero, float_3f0)};
    static constexpr HeroScalar<float> float_3f4{offsetof(Hero, float_3f4)};
    static constexpr HeroVec4 vec_400{offsetof(Hero, vec_400)};
    static constexpr HeroScalar<float> float_414{offsetof(Hero, float_414)};
    static constexpr HeroScalar<int32_t> word_418{offsetof(Hero, word_418)};
    static constexpr HeroScalar<int16_t> half_41c{offsetof(Hero, half_41c)};
    static constexpr HeroScalar<int16_t> half_41e{offsetof(Hero, half_41e)};
    static constexpr HeroScalar<int32_t> word_420{offsetof(Hero, word_420)};
    static constexpr HeroScalar<float> float_428{offsetof(Hero, float_428)};
    static constexpr HeroScalar<float> float_42c{offsetof(Hero, float_42c)};
    static constexpr HeroScalar<float> float_430{offsetof(Hero, float_430)};
    static constexpr HeroScalar<float> float_434{offsetof(Hero, float_434)};
    static constexpr HeroScalar<float> float_438{offsetof(Hero, float_438)};
    static constexpr HeroScalar<float> float_43c{offsetof(Hero, float_43c)};
    static constexpr HeroScalar<int32_t> word_44c{offsetof(Hero, word_44c)};
    static constexpr HeroScalar<int32_t> word_450{offsetof(Hero, word_450)};
    static constexpr HeroScalar<float> float_454{offsetof(Hero, float_454)};
    static constexpr HeroScalar<float> float_458{offsetof(Hero, float_458)};
    static constexpr HeroScalar<float> float_45c{offsetof(Hero, float_45c)};
    static constexpr HeroVec4 vec_460{offsetof(Hero, vec_460)};
    static constexpr HeroVec4 vec_470{offsetof(Hero, vec_470)};
    static constexpr HeroScalar<float> float_488{offsetof(Hero, float_488)};
    static constexpr HeroScalar<float> float_48c{offsetof(Hero, float_48c)};
    static constexpr HeroScalar<int16_t> half_498{offsetof(Hero, half_498)};
    static constexpr HeroScalar<int16_t> half_49c{offsetof(Hero, half_49c)};
    static constexpr HeroScalar<int16_t> half_49e{offsetof(Hero, half_49e)};
    static constexpr HeroScalar<float> float_4a0{offsetof(Hero, float_4a0)};
    static constexpr HeroScalar<int16_t> half_4a4{offsetof(Hero, half_4a4)};
    static constexpr HeroScalar<int16_t> half_4a8{offsetof(Hero, half_4a8)};
    static constexpr HeroVec4 vec_4d0{offsetof(Hero, vec_4d0)};
    static constexpr HeroScalar<float> float_4e0{offsetof(Hero, float_4e0)};
    static constexpr HeroScalar<float> float_4e4{offsetof(Hero, float_4e4)};
    static constexpr HeroScalar<int32_t> word_4e8{offsetof(Hero, word_4e8)};
    static constexpr HeroScalar<uint32_t> word_4f4{offsetof(Hero, word_4f4)};
    static constexpr HeroScalar<int32_t> word_4f8{offsetof(Hero, word_4f8)};
    static constexpr HeroVec4 vec_500{offsetof(Hero, vec_500)};
    static constexpr HeroScalar<int32_t> word_560{offsetof(Hero, word_560)};
    static constexpr HeroScalar<int32_t> word_564{offsetof(Hero, word_564)};
    static constexpr HeroScalar<float> float_568{offsetof(Hero, float_568)};
    static constexpr HeroScalar<int32_t> word_56c{offsetof(Hero, word_56c)};
    static constexpr HeroScalar<int32_t> word_570{offsetof(Hero, word_570)};
    static constexpr HeroScalar<float> float_57c{offsetof(Hero, float_57c)};
    static constexpr HeroScalar<float> float_580{offsetof(Hero, float_580)};
    static constexpr HeroScalar<int32_t> word_584{offsetof(Hero, word_584)};
    static constexpr HeroScalar<int32_t> word_5c4{offsetof(Hero, word_5c4)};
    static constexpr HeroScalar<float> float_5d0{offsetof(Hero, float_5d0)};
    static constexpr HeroScalar<uint32_t> word_5d8{offsetof(Hero, word_5d8)};
    static constexpr HeroVec4 vec_5e0{offsetof(Hero, vec_5e0)};
    static constexpr HeroScalar<int32_t> word_5f0{offsetof(Hero, word_5f0)};
    static constexpr HeroScalar<int32_t> word_5f4{offsetof(Hero, word_5f4)};
    static constexpr HeroScalar<float> float_5f8{offsetof(Hero, float_5f8)};
    static constexpr HeroScalar<int32_t> word_5fc{offsetof(Hero, word_5fc)};
    static constexpr HeroScalar<int32_t> word_60c{offsetof(Hero, word_60c)};
    static constexpr HeroMat4 mat_640{offsetof(Hero, mat_640)};
    static constexpr HeroVec4 vec_680{offsetof(Hero, vec_680)};
    static constexpr HeroScalar<float> float_6a8{offsetof(Hero, float_6a8)};
    static constexpr HeroScalar<float> float_6ac{offsetof(Hero, float_6ac)};
    static constexpr HeroScalar<float> float_6b0{offsetof(Hero, float_6b0)};
    static constexpr HeroScalar<float> float_6b4{offsetof(Hero, float_6b4)};
    static constexpr HeroScalar<uint32_t> board_moby{offsetof(Hero, board_moby)};
    static constexpr HeroScalar<int16_t> half_8bc{offsetof(Hero, half_8bc)};
    static constexpr HeroScalar<uint8_t> race_bolt{offsetof(Hero, race_bolt)};
    static constexpr HeroScalar<uint16_t> half_904{offsetof(Hero, half_904)};
    static constexpr HeroScalar<uint16_t> half_906{offsetof(Hero, half_906)};
    static constexpr HeroScalar<uint16_t> half_908{offsetof(Hero, half_908)};
    static constexpr HeroVec4 stick_vec{offsetof(Hero, stick_vec)};
    static constexpr HeroScalar<float> stick_r{offsetof(Hero, stick_r)};
    static constexpr HeroScalar<float> stick_b{offsetof(Hero, stick_b)};
    static constexpr HeroScalar<float> stick_a{offsetof(Hero, stick_a)};
    static constexpr HeroScalar<float> float_940{offsetof(Hero, float_940)};
    static constexpr HeroScalar<float> float_944{offsetof(Hero, float_944)};
    static constexpr HeroScalar<uint32_t> riding_moby{offsetof(Hero, riding_moby)};
    static constexpr HeroScalar<uint32_t> riding_moby_2{offsetof(Hero, riding_moby_2)};
    static constexpr HeroScalar<int32_t> word_a54{offsetof(Hero, word_a54)};
    static constexpr HeroScalar<int32_t> word_a58{offsetof(Hero, word_a58)};
    static constexpr HeroScalar<float> float_a5c{offsetof(Hero, float_a5c)};
    static constexpr HeroScalar<int32_t> word_a60{offsetof(Hero, word_a60)};
    static constexpr HeroScalar<int32_t> swing_hit{offsetof(Hero, swing_hit)};
    static constexpr HeroScalar<float> float_a74{offsetof(Hero, float_a74)};
    static constexpr HeroScalar<float> float_a78{offsetof(Hero, float_a78)};
    static constexpr HeroScalar<int32_t> word_a80{offsetof(Hero, word_a80)};
    static constexpr HeroScalar<uint32_t> rider_moby{offsetof(Hero, rider_moby)};
    static constexpr HeroScalar<float> anim_speed{offsetof(Hero, anim_speed)};
    static constexpr HeroScalar<float> anim_rate{offsetof(Hero, anim_rate)};
    static constexpr HeroScalar<int32_t> anim_flags{offsetof(Hero, anim_flags)};
    static constexpr HeroScalar<int32_t> word_a9c{offsetof(Hero, word_a9c)};
    static constexpr HeroScalar<float> anim_pos{offsetof(Hero, anim_pos)};
    static constexpr HeroScalar<float> anim_window{offsetof(Hero, anim_window)};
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
    static constexpr HeroScalar<int16_t> half_12e0{offsetof(Hero, half_12e0)};
    static constexpr HeroScalar<uint8_t> swinging{offsetof(Hero, swinging)};
    static constexpr HeroScalar<uint8_t> byte_12e4{offsetof(Hero, byte_12e4)};
    static constexpr HeroScalar<uint8_t> byte_12e7{offsetof(Hero, byte_12e7)};
    static constexpr HeroScalar<uint8_t> byte_12ed{offsetof(Hero, byte_12ed)};
    static constexpr HeroScalar<uint32_t> ship_moby{offsetof(Hero, ship_moby)};
    static constexpr HeroScalar<uint32_t> moby_2{offsetof(Hero, moby_2)};
    static constexpr HeroScalar<float> float_1628{offsetof(Hero, float_1628)};
    static constexpr HeroArray<HeroVec4, 16> pos_ring{offsetof(Hero, pos_ring)};
    static constexpr HeroVec4 stick_move{offsetof(Hero, stick_move)};
    static constexpr HeroVec4 vec_1d80{offsetof(Hero, vec_1d80)};
    static constexpr HeroArray<HeroVec4, 16> queue_vec{offsetof(Hero, queue_vec)};
    static constexpr HeroArray<HeroScalar<uint32_t>, 4> queue_word{offsetof(Hero, queue_word)};
    static constexpr HeroArray<HeroScalar<float>, 4> queue_a{offsetof(Hero, queue_a)};
    static constexpr HeroArray<HeroScalar<float>, 4> queue_b{offsetof(Hero, queue_b)};
    static constexpr HeroScalar<int16_t> queue_count{offsetof(Hero, queue_count)};
    static constexpr HeroScalar<int16_t> queued_once{offsetof(Hero, queued_once)};
    static constexpr HeroScalar<uint8_t> byte_1ff5{offsetof(Hero, byte_1ff5)};
    static constexpr HeroScalar<int32_t> word_2040{offsetof(Hero, word_2040)};
    static constexpr HeroScalar<float> float_2044{offsetof(Hero, float_2044)};
    static constexpr HeroScalar<int32_t> word_2048{offsetof(Hero, word_2048)};
    static constexpr HeroScalar<uint32_t> moby{offsetof(Hero, moby)};
    static constexpr HeroScalar<int32_t> state{offsetof(Hero, state)};
    static constexpr HeroScalar<int32_t> word_2088{offsetof(Hero, word_2088)};
    static constexpr HeroScalar<int32_t> substate{offsetof(Hero, substate)};
    static constexpr HeroScalar<int32_t> word_2094{offsetof(Hero, word_2094)};
    static constexpr HeroScalar<int32_t> word_20a0{offsetof(Hero, word_20a0)};
    static constexpr HeroScalar<uint8_t> form{offsetof(Hero, form)};
    static constexpr HeroScalar<uint8_t> byte_20a5{offsetof(Hero, byte_20a5)};
    static constexpr HeroScalar<uint8_t> byte_20a6{offsetof(Hero, byte_20a6)};
    static constexpr HeroScalar<uint8_t> byte_20a7{offsetof(Hero, byte_20a7)};
    static constexpr HeroScalar<uint8_t> holds{offsetof(Hero, holds)};
    static constexpr HeroScalar<uint8_t> holds_2{offsetof(Hero, holds_2)};
    static constexpr HeroScalar<uint8_t> byte_20ab{offsetof(Hero, byte_20ab)};
    static constexpr HeroScalar<uint8_t> byte_20ac{offsetof(Hero, byte_20ac)};
    static constexpr HeroScalar<uint8_t> byte_20af{offsetof(Hero, byte_20af)};
    static constexpr HeroScalar<uint8_t> move_mode{offsetof(Hero, move_mode)};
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
    static constexpr HeroScalar<uint32_t> look_target{offsetof(Hero, look_target)};
    static constexpr HeroScalar<uint32_t> word_2294{offsetof(Hero, word_2294)};
    static constexpr HeroScalar<int32_t> word_2298{offsetof(Hero, word_2298)};
    static constexpr HeroScalar<float> stick_tilt{offsetof(Hero, stick_tilt)};
    static constexpr HeroScalar<int32_t> word_22a0{offsetof(Hero, word_22a0)};
    static constexpr HeroScalar<float> float_22a4{offsetof(Hero, float_22a4)};
    static constexpr HeroScalar<int32_t> health{offsetof(Hero, health)};
    static constexpr HeroScalar<int32_t> word_22b4{offsetof(Hero, word_22b4)};
    static constexpr HeroScalar<int16_t> leaning{offsetof(Hero, leaning)};
    static constexpr HeroScalar<uint8_t> byte_22cb{offsetof(Hero, byte_22cb)};
    static constexpr HeroScalar<int16_t> half_22ce{offsetof(Hero, half_22ce)};
    static constexpr HeroScalar<int16_t> half_22d8{offsetof(Hero, half_22d8)};
    static constexpr HeroScalar<int16_t> half_22da{offsetof(Hero, half_22da)};
    static constexpr HeroScalar<int16_t> scale_index{offsetof(Hero, scale_index)};
    static constexpr HeroScalar<int16_t> half_22de{offsetof(Hero, half_22de)};
    static constexpr HeroScalar<int32_t> word_22f4{offsetof(Hero, word_22f4)};
    static constexpr HeroScalar<uint32_t> tint{offsetof(Hero, tint)};
};

// The hero's block.
[[gnu::always_inline]] inline HeroView hero_view() { return {}; }

}  // namespace rac1

#endif  // RAC1_GAME_HERO_HERO_H
