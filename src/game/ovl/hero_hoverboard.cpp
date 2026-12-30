// Hoverboard race controller (states 0x6b..0x6f, Zoomerator item 0x24, Rilgar L5 & Kalebo III L16)
// and Kalebo III's slide/board state 0x3e.
#include <game/ovl/player_parts.h>
#include <game/ovl/race_hooks.h>
#include <game/camera/cameras.h>
#include <game/hero/hero.h>
#include <game/hero/hero_state.h>
#include <game/hero/inventory.h>
#include <game/level/level_data.h>
#include <game/level/level_read.h>
#include <game/ovl/hero_hoverboard.h>

#include <game/collision/collision.h>
#include <game/enhance/level_mod_hero.h>
#include <game/math/vecmath.h>
#include <game/ovl/arrival.h>
#include <game/ovl/hero_l1.h>
#include <game/ovl/memory_card.h>
#include <game/ovl/novalis_mobys2.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/variants_l5.h>
#include <game/ovl/variants_l16.h>
#include <game/sound/sound_slots.h>

namespace rac1 {

namespace {

#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
constexpr PlayerHero P{};
#else
constexpr uint32_t P = g::PLAYER;
#endif

template <uint32_t A>
inline uint32_t hb_addr() {
    return on_rilgar() ? L5_ADDR(A) : L16_ADDR(A);
}
#define HB_ADDR(a) hb_addr<(a)>()
// the level whose race the board runs (its own tables: lvd::of_level)
inline int board_level() { return on_rilgar() ? 5 : 16; }

inline int32_t tick_i16(uint32_t addr) {
    int16_t v = lh(addr);
    const int32_t r = timer_tick_i16(v);
    sh(addr, static_cast<uint32_t>(v));
    return r;
}

inline int32_t tick_i32(uint32_t addr) {
    int32_t v = lw(addr);
    const int32_t r = timer_tick_i32(v);
    sw(addr, static_cast<uint32_t>(v));
    return r;
}

// Smooth stick input (-PAD+0x1070, PAD+0x1074) into (state+8, state+4), clamped to [-1, 1].
// orig: L5:0x00237488 / L16:0x00206f80
void board_stick_smooth(float out[2], uint32_t state, float rate) {
    const float sx = -hero_view().stick_move.x;
    const float sy = hero_view().stick_move.y;
    approach_f(state + 0x8, sx, rate);
    if (1.0f < lwc1(state + 0x8)) swc1(state + 0x8, 1.0f);
    if (lwc1(state + 0x8) < -1.0f) swc1(state + 0x8, -1.0f);
    out[0] = lwc1(state + 0x8);
    approach_f(state + 0x4, sy, rate);
    if (1.0f < lwc1(state + 0x4)) swc1(state + 0x4, 1.0f);
    if (lwc1(state + 0x4) < -1.0f) swc1(state + 0x4, -1.0f);
    out[1] = lwc1(state + 0x4);
}

// Compute respawn position and yaw on the hoverboard race track.
// orig: L5:0x00254358 / L16:0x00225ac0
void board_respawn_point(uint32_t pos_out, uint32_t rot_out) {
    const uint32_t bm = hero_view().board_moby;
    if (bm == 0) {
        V(pos_out) = hero_view().pos.ref();
        V(rot_out) = hero_view().rot.ref();
        return;
    }
    if (level_mod_board_back(pos_out, rot_out)) return;  // enhancement: the board outside a race
    const uint32_t pv = lwu(bm + 0x78);
    const uint32_t path = lvd::of_level(board_level()).path(lw(pv + 0x24));
    int32_t best = 0;
    float best_d = u2f(0x4b18967fu);
    int32_t cnt = lvd::path_n(path);
    if (cnt > 0) {
        for (int32_t i = 0; i < cnt; i += 2) {
            const uint32_t p = path + static_cast<uint32_t>(i) * 0x10;
            const float to_pt = atan2_f(lvd::path_f32(p + 0x10) - hero_view().pos.x, lvd::path_f32(p + 0x14) - hero_view().pos.y);
            const int32_t n = lvd::path_n(path);
            const int32_t next_i = ee_rem(i + n + 2, n);
            const uint32_t pn = path + static_cast<uint32_t>(next_i) * 0x10;
            const float seg_dir = atan2_f(lvd::path_f32(pn + 0x10) - lvd::path_f32(p + 0x10), lvd::path_f32(pn + 0x14) - lvd::path_f32(p + 0x14));
            if (u2f(0x3fc90fdbu) < angle_dist(to_pt, seg_dir)) {
                if (lw(0x0015ed84u) == 0x10) {
                    const uint32_t alt = hero_view().word_8b4;
                    if (alt != 0) {
                        const float z0 = lwc1(alt + static_cast<uint32_t>(hero_view().half_8c8 << 4) + 0x18);
                        const float z1 = lwc1(alt + static_cast<uint32_t>(hero_view().half_898 << 4) + 0x18);
                        const float zref = z0 < z1 ? z1 : z0;
                        if (4.0f < abs_f(zref - lvd::path_f32(p + 0x18))) {
                            cnt = lvd::path_n(path);
                            continue;
                        }
                    }
                }
                const float d = vec2_distance(hero_view().pos.ref(), lvd::path_row(p + 0x10));
                if (d < best_d) {
                    best_d = d;
                    best = i;
                }
            }
            cnt = lvd::path_n(path);
        }
    }
    const uint32_t p0 = path + static_cast<uint32_t>(best) * 0x10;
    V(pos_out) = lvd::path_row(p0 + 0x10);
    Vec4 probe = V(pos_out);
    probe.z = probe.z + 2.0f;
    swc1(pos_out + 0x8, floor_probe_v(0.5f, probe, 0));
    vec_clear(V(rot_out));
    const uint32_t p1 = path + static_cast<uint32_t>(best + 1) * 0x10;
    swc1(rot_out + 0x8, atan2_f(lvd::path_f32(p1 + 0x10) - lvd::path_f32(p0 + 0x10), lvd::path_f32(p1 + 0x14) - lvd::path_f32(p0 + 0x14)));
}

void board_place_at_respawn() {
    const uint32_t sp = ee_stack_alloc(0x20);
    board_respawn_point(sp, sp + 0x10);
    hero_view().float_874 = lwc1(sp + 0x18);
    hero_place(sp, sp + 0x10, 0x6b, 1);
    ee_stack_free(0x20);
}

// Airborne hoverboard animation selector (Zoomerator variant vs plain).
// orig: L5:0x002551b8 / L16:0x00226920
uint32_t board_air_anim() {
    return hero_view().race_bolt != 0 ? 0x7fu : 0x55u;
}

// Grounded hoverboard animation selector (boost vs cruise, Zoomerator vs plain).
// orig: L5:0x002551d0 / L16:0x00226938
uint32_t board_ground_anim() {
    if (hero_view().half_884 != 0) return hero_view().race_bolt != 0 ? 0x7eu : 0x68u;
    return hero_view().race_bolt != 0 ? 0x7du : 0x52u;
}

// Reset the hoverboard race countdown / HUD state.
// orig: L5:0x00264298 / L16:0x002369a8
void board_race_hud_reset() {
    const uint32_t h = lwu(HB_ADDR(0x0015f980u));
    if (h != 0xffffffffu) {
        sub_002359f8(h, 0);
        sw(HB_ADDR(0x0015f980u), 0xffffffffu);
    }
    const uint32_t seq = lwu(HB_ADDR(0x0015f978u)) + 1u;
    sw(HB_ADDR(0x0015f97cu), 0);
    sw(HB_ADDR(0x0015f978u), seq);
}

// Per-frame race progress: lap/waypoint tracking, wrong-way respawn, AI racer rankings, finish.
// orig: L5:0x00254608 / L16:0x00225d70
void board_race_progress() {
    if (g_race_hooks && g_race_hooks->finished()) return;
    hero_view().race_frames = hero_view().race_frames + 1u;
    const uint32_t bm = hero_view().board_moby;
    if (bm == 0) return;
    const uint32_t pv = lwu(bm + 0x78);
    const int32_t track_idx = lw(pv + 0x20);
    if (track_idx == -1) return;
    const uint32_t path = lvd::of_level(board_level()).path(track_idx);
    const uint32_t planet0 = level_mod_board_planet(lwu(0x0015ed84u));
    hero_view().word_8b4 = path;
    if (planet0 == 0x10u) {
        Vec4 sc0{u2f(0x43230000u), u2f(0x42ee0000u), u2f(0x42a00000u), 0.0f};
        if (vec3_distance(hero_view().pos.ref(), sc0) < 11.0f) {
            const uint16_t wp = hero_view().half_898.as<uint16_t>();
            if (static_cast<uint32_t>(wp) - 3u >= 68u) {
                if (static_cast<int16_t>(wp) >= 3) hero_view().lap = hero_view().lap.as<uint16_t>() + 1u;
                hero_view().half_898 = 0xd;
            }
        }
        Vec4 sc1{u2f(0x435f0000u), u2f(0x438c8000u), u2f(0x42ba0000u), 0.0f};
        if (vec3_distance(hero_view().pos.ref(), sc1) < 7.0f && hero_view().half_898 < 59) {
            hero_view().half_898 = 0x3b;
        }
    }

    const int32_t path_len = lvd::path_n(path);
    const int32_t cur_wp = hero_view().half_898;
    const int32_t next_wp = ee_rem(cur_wp + path_len + 1, path_len);
    const uint32_t p_cur = path + static_cast<uint32_t>(cur_wp) * 0x10;
    const uint32_t p_next = path + static_cast<uint32_t>(next_wp) * 0x10;
    const float wp_dir = atan2_f(lvd::path_f32(p_next + 0x10) - lvd::path_f32(p_cur + 0x10), lvd::path_f32(p_next + 0x14) - lvd::path_f32(p_cur + 0x14));
    const float hero_dir = atan2_f(hero_view().pos.x - lvd::path_f32(p_cur + 0x10), hero_view().pos.y - lvd::path_f32(p_cur + 0x14));
    if (angle_dist(wp_dir, hero_dir) < u2f(0x3fc90fdbu)) {
        hero_view().half_898 = static_cast<uint32_t>(next_wp);
        if (next_wp == 0) hero_view().lap = hero_view().lap.as<uint16_t>() + 1u;
    }

    int32_t low_z = 0;
    if (level_mod_board_planet(lwu(0x0015ed84u)) == 0x10u) {
        const uint32_t pw = path + static_cast<uint32_t>(hero_view().half_898) * 0x10;
        if (hero_view().pos.z < lvd::path_f32(pw + 0x18) - 2.0f) {
            low_z = 1;
            if (static_cast<int32_t>(hero_view().byte_8ae) < frame_scale_i(0x46)) {
                hero_view().byte_8ae = static_cast<uint32_t>(frame_scale_i(0x46));
            }
        }
    }

    const int32_t path_len2 = lvd::path_n(path);
    const int32_t ref_wp = hero_view().half_8c8;
    const int32_t ref_next = ee_rem(ref_wp + path_len2 + 1, path_len2);
    const uint32_t pr0 = path + static_cast<uint32_t>(ref_wp) * 0x10;
    const uint32_t pr1 = path + static_cast<uint32_t>(ref_next) * 0x10;
    const float ref_dir = atan2_f(lvd::path_f32(pr1 + 0x10) - lvd::path_f32(pr0 + 0x10), lvd::path_f32(pr1 + 0x14) - lvd::path_f32(pr0 + 0x14));
    bool wrong_way = low_z != 0;
    if (!wrong_way) {
        if (u2f(0x3fc90fdbu) < angle_dist(hero_view().rot.z, ref_dir) && hero_view().byte_88d == 0) {
            wrong_way = true;
        } else if (hero_view().byte_8af == 0) {
            hero_view().byte_8ae = 0;
        }
    }
    if (wrong_way) {
        const uint8_t cnt = static_cast<uint8_t>(hero_view().byte_8ae + 1u);
        hero_view().byte_8ae = cnt;
        if (frame_scale_i(0xb4) < static_cast<int32_t>(cnt)) {
            if (lw(HB_ADDR(0x0015f680u)) == 0) {
                sw(HB_ADDR(0x0015f680u), 1);
                sw(HB_ADDR(0x0015f684u), 0);
                swc1(HB_ADDR(0x0015f67cu), lwc1(0x0015ed60u) * u2f(0x3da3d70au));
            }
            hero_view().byte_8af = 1;
            if (lw(HB_ADDR(0x0015f684u)) == 1) {
                hero_view().byte_8af = 0;
                const uint32_t sp = ee_stack_alloc(0x20);
                board_respawn_point(sp, sp + 0x10);
                hero_view().byte_8ae = 0;
                hero_view().float_874 = lwc1(sp + 0x18);
                hero_place(sp, sp + 0x10, 0x6b, 1);
                ee_stack_free(0x20);
                const uint32_t alt = hero_view().word_8b4;
                if (alt != 0) {
                    const int32_t idx = path_nearest_l1(hero_view().pos.ee_addr(), alt, 0.0f);  // (Rilgar's 0x2a0260, Kalebo III's 0x271250)
                    if (idx < hero_view().half_898) hero_view().half_898 = static_cast<uint32_t>(idx);
                }
            }
        }
    }

    if (lw(pv + 0x40) > 0) {
        for (int32_t i = 0; i < lw(pv + 0x40); ++i) {
            const int32_t n = lvd::path_n(path);
            const int32_t rw = hero_view().halves_7b0[static_cast<uint32_t>(i)];
            const int32_t rn = ee_rem(rw + n + 1, n);
            const uint32_t r0 = path + static_cast<uint32_t>(rw) * 0x10;
            const uint32_t r1 = path + static_cast<uint32_t>(rn) * 0x10;
            const float rdir = atan2_f(lvd::path_f32(r1 + 0x10) - lvd::path_f32(r0 + 0x10), lvd::path_f32(r1 + 0x14) - lvd::path_f32(r0 + 0x14));
            const uint32_t moby_list = lwu(HB_ADDR(0x0015ffd8u));
            const uint32_t rm = moby_list + (lwu(pv + 0x2c + static_cast<uint32_t>(i) * 4u) << 8);
            const Vec4 rpos = V(rm + 0x10);
            const float mdir = atan2_f(rpos.x - lvd::path_f32(r0 + 0x10), rpos.y - lvd::path_f32(r0 + 0x14));
            if (angle_dist(rdir, mdir) < u2f(0x3fc90fdbu)) {
                hero_view().halves_7b0[static_cast<uint32_t>(i)] = static_cast<uint32_t>(rn);
                if (rn == 0) hero_view().halves_7a0[static_cast<uint32_t>(i)] = hero_view().halves_7a0[static_cast<uint32_t>(i)].as<uint16_t>() + 1u;
            }
        }
    }

    hero_view().race_place = 1;
    if (lw(pv + 0x40) > 0) {
        const int32_t my_lap = hero_view().lap;
        for (int32_t i = 0; i < lw(pv + 0x40); ++i) {
            const int32_t rlap = hero_view().halves_7a0[static_cast<uint32_t>(i)];
            const int32_t rwp = hero_view().halves_7b0[static_cast<uint32_t>(i)];
            if (my_lap < rlap || (rlap == my_lap && !(rwp < hero_view().half_898))) {
                hero_view().race_place = hero_view().race_place.as<uint32_t>() + 1u;
            }
        }
    }

    if (lw(pv + 0x40) > 0) {
        int32_t n_racers = lw(pv + 0x40);
        for (int32_t i = 0; i < n_racers; ++i) {
            hero_view().racer_places[static_cast<uint32_t>(i)] = 1;
            const int32_t my_lap = hero_view().lap;
            const int32_t ilap = hero_view().halves_7a0[static_cast<uint32_t>(i)];
            if (ilap < my_lap || (ilap == my_lap && hero_view().halves_7b0[static_cast<uint32_t>(i)] < hero_view().half_898)) {
                hero_view().racer_places[static_cast<uint32_t>(i)] = 2;
            }
            n_racers = lw(pv + 0x40);
            if (n_racers > 0) {
                for (int32_t j = 0; j < n_racers; ++j) {
                    const int32_t cur_ilap = hero_view().halves_7a0[static_cast<uint32_t>(i)];
                    const int32_t jlap = hero_view().halves_7a0[static_cast<uint32_t>(j)];
                    if (cur_ilap < jlap ||
                        (cur_ilap == jlap && hero_view().halves_7b0[static_cast<uint32_t>(i)] < hero_view().halves_7b0[static_cast<uint32_t>(j)])) {
                        hero_view().racer_places[static_cast<uint32_t>(i)] = hero_view().racer_places[static_cast<uint32_t>(i)].as<uint16_t>() + 1u;
                    }
                    n_racers = lw(pv + 0x40);
                }
            }
        }
    }

    if (g_race_hooks) g_race_hooks->rank();
    if (hero_view().lap < 3) return;
    if (lbu(0x0013d388u) != 0) sw(HB_ADDR(0x0015f6a8u), 1);

    const uint32_t planet1 = level_mod_board_planet(lwu(0x0015ed84u));
    if (planet1 == 5u) {
        sw(0x0015ee38u, lwu(0x0015ee38u) + 1u);
    } else if (planet1 == 0x10u) {
        sw(0x0015ee3cu, lwu(0x0015ee3cu) + 1u);
    }

    const uint32_t planet2 = level_mod_board_planet(lwu(0x0015ed84u));
    if (planet2 == 5u) {
        const int32_t par = frame_scale_i(lw(0x0015ed80u) == 0 ? 0x1644 : 0x1680);
        if (!(par < hero_view().race_frames.as<int32_t>()) && lbu(0x0013d411u) == 0) {
            sb(0x0013d411u, 1);
            sound_play_indexed(1, 0, 0);
            sub_00263d40(TXT(0x53d6), -1);
        }
        const int32_t prize = lw(pv + 0x28);
        if (prize == -1) return;
        const bool won = lbu(0x0013d388u) == 0 && hero_view().race_place == 1;
        if (!g_race_hooks || !g_race_hooks->result(won)) {
            if (won) {
                sb(lwu(HB_ADDR(0x0015ffd8u)) + (static_cast<uint32_t>(prize) << 8) + 0xbc, 1);
            } else {
                hero_view().word_890 = lwu(HB_ADDR(0x0015ffd8u)) + (lwu(pv + 0x28) << 8);
                screen_open(0, 0);
            }
        }
        const int32_t best_t = lw(0x0015ee58u);
        if (best_t == 0) {
            sw(0x0015ee58u, hero_view().race_frames);
            sw(0x0015ed98u, lwu(0x0015ed98u) + 0x3e8u);
        } else if (hero_view().race_frames.as<int32_t>() < best_t) {
            sw(0x0015ee58u, hero_view().race_frames);
            sw(0x0015ed98u, lwu(0x0015ed98u) + 0x3e8u);
        }
        if (lw(0x0015ee68u) < hero_view().race_score) {
            sw(0x0015ee68u, hero_view().race_score.as<uint32_t>());
            sw(0x0015ed98u, lwu(0x0015ed98u) + 0x3e8u);
        }
        sb(lwu(HB_ADDR(0x0015ffd8u)) + (lwu(pv + 0x28) << 8) + 0x30, 0xff);
        const uint32_t ch = hero_view().word_880;
        if (ch != 0xffffffffu) {
            sub_002359f8(ch, 0);
            hero_view().word_880 = 0xffffffffu;
        }
        hud_weapon_element_release();
    } else if (planet2 == 0x10u) {
        const int32_t prize = lw(pv + 0x28);
        if (prize == -1) return;
        const bool won = inventory_view().owned[0x1f] == 0 && hero_view().race_place == 1;
        if (!g_race_hooks || !g_race_hooks->result(won)) {
            if (won) {
                sb(lwu(HB_ADDR(0x0015ffd8u)) + (static_cast<uint32_t>(prize) << 8) + 0xbc, 1);
            } else {
                hero_view().word_890 = lwu(HB_ADDR(0x0015ffd8u)) + (lwu(pv + 0x28) << 8);
                screen_open(0, 0);
            }
        }
        const int32_t best_t = lw(0x0015ee5cu);
        if (best_t == 0) {
            sw(0x0015ee5cu, hero_view().race_frames);
            sw(0x0015ed98u, lwu(0x0015ed98u) + 0x3e8u);
        } else if (hero_view().race_frames.as<int32_t>() < best_t) {
            sw(0x0015ee5cu, hero_view().race_frames);
            sw(0x0015ed98u, lwu(0x0015ed98u) + 0x3e8u);
        }
        if (lw(0x0015ee6cu) < hero_view().race_score) {
            sw(0x0015ee6cu, hero_view().race_score.as<uint32_t>());
            sw(0x0015ed98u, lwu(0x0015ed98u) + 0x3e8u);
        }
        sb(lwu(HB_ADDR(0x0015ffd8u)) + (lwu(pv + 0x28) << 8) + 0x30, 0xff);
        const uint32_t ch = hero_view().word_880;
        if (ch != 0xffffffffu) {
            sub_002359f8(ch, 0);
            hero_view().word_880 = 0xffffffffu;
        }
        hud_weapon_element_release();
    }
}

// Trick animations and air/landing transitions on the hoverboard.
// orig: L5:0x00253850 / L16:0x00224fb8
void board_tricks_anim_update() {
    hero_view().half_888 = static_cast<uint32_t>(float_to_int(hero_fall_time(60.0f, hero_view().float_860, -1.0f)));
    if (hero_view().byte_88d != 0) {
        const uint32_t btn = lwu(0x0013cae0u);
        if ((btn & 0xfu) != 0) {
            hero_view().byte_88f = 0;
            if ((btn & 0x8u) != 0) {
                hero_view().byte_88f = 1;
            } else if ((btn & 0x1u) != 0) {
                hero_view().byte_88f = 2;
            } else if ((btn & 0x2u) != 0) {
                hero_view().byte_88f = 3;
            }
            const uint32_t hm = hero_view().moby;
            const uint32_t trick = hero_view().byte_88f;
            const uint32_t anim = trick + 0x69u;
            if (lbu(hm + 0x53) != anim) {
                hero_anim_set(anim, 2, static_cast<float>(frame_scale_i(5)));
                const uint32_t pair = HB_ADDR(0x00179bc0u) + (hero_view().byte_88f << 3);
                sub_002325e0(lw(pair), lw(pair + 4));
            } else {
                if (static_cast<float>(hero_view().word_ab0) - 2.0f < hero_view().anim_pos) {
                    hero_view().trick_flags[trick] = 1;
                    hero_view().word_6f8 = hero_view().word_6f8.as<uint32_t>() + 1u;
                }
            }
        }
    }

    if (hero_view().half_30e == 0 || (lwu(0x0013cae0u) & 0xfu) == 0) {
        const uint32_t hm = hero_view().moby;
        if (static_cast<uint32_t>(lbu(hm + 0x53)) - 0x69u < 4u && hero_view().word_a9c == 0) {
            const int32_t cur_f = lbu(hm + 0x51);
            if (hero_view().word_ab0 < cur_f && cur_f < hero_view().anim_set) {
                int32_t ft = hero_view().half_888;
                if (frame_scale_i(0x1e) < ft) {
                    hero_anim_set(board_air_anim(), 9, static_cast<float>(frame_scale_i(0x11)));
                } else {
                    ft = hero_view().half_888;
                    if (ft < frame_scale_i(0xa)) ft = frame_scale_i(0xa);
                    hero_anim_set(board_air_anim(), 0xd, static_cast<float>(ft));
                }
            }
        }
    }

    if (hero_view().half_8bc != 0) {
        const uint32_t cur = lbu(hero_view().moby + 0x53);
        if (cur == 0x52 || cur == 0x7d || cur == 0x68 || cur == 0x7e) {
            hero_anim_set(board_air_anim(), 0xb, static_cast<float>(frame_scale_i(0xa)));
        }
    }

    if ((hero_view().anim_flags.as<uint32_t>() & 2u) != 0 && hero_view().half_30c.as<int16_t>() != 0) {
        hero_anim_set(board_air_anim(), 9, static_cast<float>(frame_scale_i(7)));
    }
}

// Boost rings (0x473), boost gates (0x474), and Zoomerator pickups (0x1d6) along the track.
// orig: L5:0x00253b48 / L16:0x002252b0
void board_track_pickups_update() {
    const uint32_t bm = hero_view().board_moby;
    if (bm == 0) return;
    const uint32_t pv = lwu(bm + 0x78);

    const int32_t g0 = lw(pv + 0x44);
    if (g0 != -1) {
        uint32_t m = 0;
        group_first_r(m, g0, 0, 0);
        while (m != 0) {
            if (lh(m + 0xa6) == 0x473) {
                if (countdown_u8(m + 0xbc) != 0) {
                    Vec4 d;
                    vec3_sub(d, V(m + 0x10), hero_view().centre.ref());
                    Mat4 inv;
                    mat4_identity(inv);
                    mat3_transpose(inv, M(m + 0xc0));
                    mat4_transform(d, d, inv);
                    if (abs_f(d.x) < 0.5f && abs_f(d.y) < u2f(0x4039999au) && abs_f(d.z) < u2f(0x4039999au)) {
                        hero_view().boost_frames = hero_view().boost_frames.as<uint32_t>() + lwu(lwu(m + 0x78));
                        sb(m + 0xbc, static_cast<uint32_t>(frame_scale_i(0x3c)));
                        const uint32_t snd_m = hero_view().board_moby;
                        if (snd_m != 0) moby_sound_start(1, 0, snd_m);
                    }
                }
            }
            group_next_r(m, m, 0, 0);
        }
    }

    const int32_t period = frame_scale_i(0x32);
    const float pf = int_to_float(period);
    const int32_t rem = ee_rem(lw(HB_ADDR(0x0015f5ccu)), period);
    const float phase = fpu_div(static_cast<float>(rem), pf);
    const float s = sin_vu((phase + phase) * u2f(0x40490fdbu) + u2f(0xc0490fdbu));
    const uint32_t r_col = static_cast<uint32_t>(float_to_int(s * 48.0f)) + 0x68u;
    uint32_t g_col = static_cast<uint32_t>(float_to_int(s * 64.0f)) + 0xd0u;
    const uint32_t b_col = static_cast<uint32_t>(float_to_int(s * 24.0f)) + 0x3cu;
    if (!(static_cast<int32_t>(g_col) < 256)) g_col = 0xffu;

    const int32_t g1 = lw(pv + 0x48);
    if (g1 != -1 && hero_view().half_8bc == 0) {
        uint32_t m = 0;
        group_first_r(m, g1, 0, 0);
        if (m != 0) {
            const uint32_t rgba = 0x80000000u | (b_col << 16) | (g_col << 8) | r_col;
            while (m != 0) {
                if (lh(m + 0xa6) == 0x474) {
                    sh(m + 0x34, lhu(m + 0x34) | 0x10u);
                    sw(m + 0x90, rgba);
                    if (countdown_u8(m + 0xbc) != 0) {
                        Vec4 d;
                        vec3_sub(d, V(m + 0x10), hero_view().pos.ref());
                        Mat4 inv;
                        mat4_identity(inv);
                        mat3_transpose(inv, M(m + 0xc0));
                        mat4_transform(d, d, inv);
                        if (abs_f(d.x) < u2f(0x40333333u) && abs_f(d.y) < 1.25f && abs_f(d.z) < 1.5f) {
                            hero_view().boost_frames = hero_view().boost_frames.as<uint32_t>() + lwu(lwu(m + 0x78));
                            sb(m + 0xbc, static_cast<uint32_t>(frame_scale_i(0x3c)));
                            const uint32_t snd_m = hero_view().board_moby;
                            if (snd_m != 0) moby_sound_start(1, 0, snd_m);
                        }
                    }
                }
                group_next_r(m, m, 0, 0);
            }
        }
    }

    const int32_t g2 = lw(pv + 0x4c);
    if (g2 != -1) {
        uint32_t m = 0;
        group_first_r(m, g2, 0, 0);
        while (m != 0) {
            if (lh(m + 0xa6) == 0x1d6 && countdown_u8(m + 0xbc) != 0) {
                if (vec3_distance(hero_view().centre.ref(), V(m + 0x10)) < 1.5f) {
                    sb(m + 0xbc, static_cast<uint32_t>(frame_scale_i(0x12c)));
                    if (hero_view().slots[0].item != 0x24) {
                        hero_view().slot_requests[0] = 0x24;
                        hero_view().byte_20ac = 0;
                        hero_slot_update(0);
                        hero_view().byte_20ac = 1;
                    }
                    const uint32_t charges = hero_view().race_bolt + 1u;
                    hero_view().race_bolt = (charges & 0xffu) < 4u ? charges : 3u;
                    hero_view().slot_requests[0] = 0x24;
                    inventory_view().ammo[36] = inventory_view().ammo[36].as<uint32_t>() + 1u;
                }
            }
            group_next_r(m, m, 0, 0);
        }
    }
}

// Trick spin / combo score tally while airborne.
// orig: L5:0x00254058 / L16:0x002257c0
void board_trick_score_update() {
    if (lbu(0x0013d388u) == 0) return;
    if (hero_view().race_score != 0) {
        hero_stat_use(0x00141938u);
    }
    const float thresh = u2f(0x40543b67u);
    const float two_pi = u2f(0x40c90fdbu);
    for (uint32_t i = 0; i < 3; ++i) {
        if (thresh < abs_f(hero_view().floats_6d0[i])) {
            float a = hero_view().floats_6d0[i];
            const uint32_t c = hero_view().words_700[i].as<uint32_t>();
            a = 0.0f < a ? a - two_pi : a + two_pi;
            hero_view().floats_6d0[i] = a;
            hero_view().words_700[i] = c + 1u;
        }
    }
    hero_view().trick_turns = 0;
    for (uint32_t i = 0; i < 3; ++i) {
        const int32_t c = hero_view().words_700[i];
        if (hero_view().trick_turns < c) hero_view().trick_turns = static_cast<uint32_t>(c);
    }
    const int32_t max_spins = hero_view().trick_turns;
    hero_view().word_710 = 0;
    if (max_spins > 0) {
        uint32_t sum = 0, step = 0x64;
        for (int32_t k = max_spins; k != 0; --k, step += 0x32) sum += step;
        hero_view().word_710 = sum;
    }
    hero_view().combo_tricks = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        if (hero_view().trick_flags[i] != 0) hero_view().combo_tricks = hero_view().combo_tricks.as<uint32_t>() + 1u;
    }
    const uint32_t mult_tbl = on_rilgar() ? L5_ADDR(0x002169f8u) : L16_ADDR(0x001e65b8u);
    hero_view().float_6f4 = lwc1(mult_tbl + (hero_view().combo_tricks.as<uint32_t>() << 2));
    const int32_t denom = float_to_int(frame_scale_f(1.0f) * 60.0f);
    const int32_t q = ee_div(hero_view().word_6f8 * 0x64, denom);
    const int32_t base = float_to_int(static_cast<float>(q)) + hero_view().combo_tricks * 0x19;
    hero_view().word_6fc = static_cast<uint32_t>(base);
    const int32_t bonus = float_to_int(static_cast<float>(base) * hero_view().float_6f4);
    hero_view().word_6fc = static_cast<uint32_t>(bonus);
    hero_view().word_714 = hero_view().word_710 + static_cast<uint32_t>(bonus);
}

// Crash / fall / landing checks for states 0x6b and 0x6c; returns 1 when it changed state.
// orig: L5:0x00255208 / L16:0x00226970
int32_t board_crash_and_land_check() {
    if (lwc1(0x0015ed6cu) * 12.0f < hero_view().float_164) {
        Vec4 top;
        sub_00233660_v(top, 0.0f, 0.0f, 0.75f);
        Vec4 fwd = hero_view().move_vel.ref();
        vec3_set_length(fwd, fwd, u2f(0x3f0ccccdu));
        vec3_add(fwd, fwd, hero_view().move_vel.ref());
        fwd.z = 0.0f;
        Vec4 end;
        vec3_add(end, top, fwd);
        if (segment_collide_v(top, end, 2, 0, nullptr) != 0 &&
            static_cast<int32_t>(coll_hit_moby()) == 0 && coll_hit_flags_signed() != 0 &&
            u2f(0x3f9c61aau) < atan2_f(coll_hit_normal().z, vec2_length(coll_hit_normal()))) {
            const float wall_yaw = angle_add(atan2_f(coll_hit_normal().x, coll_hit_normal().y), u2f(0x40490fdbu));
            hero_view().float_8a4 = wall_yaw;
            if (angle_dist(atan2_f(hero_view().move_vel.x, hero_view().move_vel.y), hero_view().float_8a4) < u2f(0x3f490fdbu)) {
                hero_set_state(hero_view().float_2dc < 1.0f ? 0x6fu : 0x6du, 1);
                return 1;
            }
        }
    }

    if (hero_view().byte_257 != 0) {
        const float actual = vec2_length(hero_view().vel.ref());
        if (actual < vec2_length(hero_view().move_vel.ref()) * 0.25f) {
            hero_set_state(0x6d, 1);
            return 1;
        }
    }

    if (level_mod_board_free()) {  // enhancement: the board outside a race
        if (level_mod_board_fell(hero_view().pos.z)) {
            hero_set_state(0x6e, 1);
            return 1;
        }
        if (hero_view().byte_12ea != 0 && hero_view().float_2dc < u2f(0x3dcccccdu)) {
            hero_set_state(0x6d, 1);
            return 1;
        }
    } else {
        const uint32_t pl = level_mod_board_planet(lwu(0x0015ed84u));
        if (pl == 5u && hero_view().pos.z < u2f(0x4275999au)) {
            hero_view().float_8a0 = u2f(0x4275999au);
            hero_set_state(0x6e, 1);
            return 1;
        }
        if (pl == 0x10u) {
            if (hero_view().pos.z < u2f(0x42980000u)) {
                hero_view().float_8a0 = u2f(0x42980000u);
                hero_set_state(0x6e, 1);
                return 1;
            }
            if (hero_view().byte_12ea != 0 && hero_view().float_2dc < u2f(0x3dcccccdu)) {
                hero_set_state(0x6d, 1);
                return 1;
            }
        }
    }

    if (hero_view().half_30c.as<int16_t>() == 0) {
        const uint32_t alt = hero_view().word_8b4;
        if (alt != 0) {
            const int32_t idx = path_nearest_l1(hero_view().pos.ee_addr(), alt, 0.0f);  // (Rilgar's 0x2a0260, Kalebo III's 0x271250)
            const int32_t prev = step_index(hero_view().word_8b4, idx, -1, 1);
            const uint32_t raw_pl = lwu(0x0015ed84u);
            hero_view().half_8c8 = static_cast<uint32_t>(idx);
            if (raw_pl == 5u) {
                const uint32_t path = hero_view().word_8b4;
                const float z_prev = lvd::path_f32(path + (static_cast<uint32_t>(prev) << 4) + 0x18);
                const float z_idx = lvd::path_f32(path + (static_cast<uint32_t>(idx) << 4) + 0x18);
                const float z_lo = z_idx < z_prev ? z_idx : z_prev;
                const float xy_d = vec2_distance(hero_view().pos.ref(), lvd::path_row(path + (static_cast<uint32_t>(idx) << 4) + 0x10));
                if (0.5f < z_lo - hero_view().pos.z && 4.0f < xy_d) {
                    hero_set_state(0x6d, 1);
                    return 1;
                }
            }
        }

        if (hero_view().half_30c.as<int16_t>() == 0 && hero_view().half_8bc != 0 && hero_view().half_89c == 0) {
            const uint32_t hm = hero_view().moby;
            const uint32_t cur = lbu(hm + 0x53);
            if ((cur == 0x55 || cur == 0x7f) && lbu(hm + 0x51) < 13u) {
                hero_anim_set(board_air_anim(), 0xe, static_cast<float>(frame_scale_i(7)));
            }
        }
    }

    int32_t landed = static_cast<uint32_t>(hero_view().half_30c.as<int16_t>()) < 1u ? 1 : 0;
    if (hero_view().byte_257 != 0 && abs_f(hero_view().vec_210.z - hero_view().ground_z) < u2f(0x3d4ccccdu)) {
        landed = 1;
    }
    if (!landed) return 0;
    if (hero_view().half_89c == 0) return 0;
    if (!(hero_view().move_vel.z < 0.0f)) return 0;

    const float max_tilt = u2f(0x3f860a92u);
    if (max_tilt < abs_f(hero_view().rot.y) || max_tilt < abs_f(hero_view().rot.x) ||
        u2f(0x3fb2b8c2u) < angle_dist(hero_view().rot.z, hero_view().float_874)) {
        hero_set_state(0x6d, 1);
        return 1;
    }

    const uint32_t hm0 = hero_view().moby;
    if (static_cast<uint32_t>(lbu(hm0 + 0x53)) - 0x69u < 4u) {
        const float min_f = static_cast<float>(lw(HB_ADDR(0x0015f698u) + (hero_view().byte_88f << 2)));
        if (hero_view().anim_pos < min_f) {
            hero_set_state(0x6d, 1);
            return 1;
        }
    }

    if (lbu(0x0013d388u) != 0) {
        if (lw(0x0015ed84u) == 5 && hero_view().combo_tricks == 4 && !(hero_view().trick_turns < 4) && lbu(0x0013d40fu) == 0) {
            sb(0x0013d40fu, 1);
            sound_play_indexed(1, 0, 0);
            sub_00263d40(TXT(0x53d6), -1);
        }
        hero_view().word_714 = 0;
    }

    if (hero_view().state == 0x6c) {
        hero_set_state(0x6b, 0);
        const uint32_t cur = lbu(hero_view().moby + 0x53);
        if (cur != 0x55 && cur != 0x7f) {
            hero_anim_set(board_air_anim(), 0xe, static_cast<float>(frame_scale_i(7)));
        }
        return 1;
    }

    const uint32_t cur = lbu(hero_view().moby + 0x53);
    if (cur != 0x55 && cur != 0x7f) {
        hero_anim_set(board_air_anim(), 0xe, static_cast<float>(frame_scale_i(7)));
    }
    return 0;
}

// Spawn a Zoomerator projectile moby (class 0x5c3).
// orig: L5:0x002d4168 / L16:0x002a7400
uint32_t spawn_zoomerator_projectile(uint32_t owner, const Vec4& pos, uint32_t target, float yaw, float pitch) {
    const uint32_t m = moby_spawn(0x5c3);
    if (m != 0) {
        const uint32_t pv = lwu(m + 0x78);
        sb(m + 0x30, 0xff);
        sh(m + 0x32, 0xff);
        sb(m + 0x31, 1);
        swc1(m + 0x48, yaw);
        swc1(m + 0x44, pitch);
        sb(m + 0x20, 0);
        sw(pv, owner);
        V(m + 0x10) = pos;
        sw(pv + 0x8, target);
        sw(pv + 0x14, 0);
        sw(pv + 0x18, 0);
        sh(pv + 0x6, 0);
        swc1(pv + 0x10, (lwc1(0x0015ed6cu) * 30.0f) * u2f(0x3f333333u));
        swc1(m + 0x2c, lwc1(m + 0x2c) * u2f(0x40133333u));
        sh(pv + 0x4, static_cast<uint32_t>(frame_scale_i(0x12c)));
    }
    return m;
}

// Kalebo state 0x3e velocity helper.
// orig: L16:0x0020f8b0
void kalebo_3e_velocity() {
    hero_view().vec_770.ref() = hero_view().vel.ref();
    Vec4 dir;
    vec3_set_length(dir, hero_view().matrix.r0.ref(), hero_view().speed);
    vec3_add(hero_view().vec_770.ref(), hero_view().vec_770.ref(), dir);
    hero_view().move_vel.ref() = hero_view().vec_770.ref();
    vec3_clamp_length_v(hero_view().move_vel.ref(), hero_view().float_85c + hero_view().float_868);
}

}  // namespace

void hero_hoverboard_moby_sync() {
    player_parts_need(kPartPose);
    if (static_cast<uint32_t>(hero_view().substate - 0x15) >= 2u) return;
    const uint32_t m = hero_view().board_moby;
    if (m == 0) return;
    V(m + 0x10) = hero_view().pos.ref();
    Vec4 off{};
    off.z = u2f(0x3e570a3du);
    const uint32_t hm = hero_view().moby;
    mat3_transform(off, off, M(hm + 0xc0));
    Mat4 rot;
    euler_to_mat4_vu(rot, V(HB_ADDR(0x0017ab20u)));
    mat4_transform(off, off, rot);
    vec3_add(V(m + 0x10), V(m + 0x10), off);
    Mat4 base, prod;
    mat3_copy_affine(base, M(hm + 0xc0));
    mat4_mul(prod, base, rot);
    mat3_copy(M(m + 0xc0), prod);
}

void hero_hoverboard_pair_table() {
    const uint32_t m = hero_view().board_moby;
    if (m != 0 && static_cast<uint32_t>(hero_view().substate - 0x15) < 2u) {
        hero_view().attached_moby = m;
        hero_view().word_227c = HB_ADDR(0x0017c068u);
    }
}

// Zoomerator (item 0x24) in hero_item_use.
// orig: L5:0x0025265c / L16:0x00223dc4
void hero_item_use_zoomerator(uint32_t mask) {
    if (hero_view().race_bolt != 0 && lhu(0x00141d80u) == 0 && lhu(0x00141920u) == 0) {
        const uint16_t raw = static_cast<uint16_t>(hero_view().half_8ca + 1u);
        hero_view().half_8ca = raw;
        const int32_t cur = static_cast<int16_t>(raw);
        const int32_t lim = float_to_int(static_cast<float>(frame_scale_i(0x14)) * 60.0f);
        if (lim < cur) sub_00203908(0x3e81, 0x83);
    }
    const uint32_t slot_moby = hero_view().slots[0].moby;
    if (slot_moby == 0) return;
    if (countdown_u8(hero_view().byte_8cf.ee_addr()) == 2) {
        const uint32_t c = hero_view().race_bolt;
        if (c == 0) return;
        hero_view().race_bolt = c - 1u;
    }
    if (hero_view().race_bolt == 0 || hero_view().byte_8cf != 0) return;
    if (pad_button_history(mask, frame_scale_i(7), nullptr) == 0) return;

    uint32_t target = 0;
    const uint32_t bm = hero_view().board_moby;
    if (bm != 0) {
        const uint32_t pv = lwu(bm + 0x78);
        float best_score = u2f(0x4b18967fu);
        for (int32_t i = 0; i < 5; ++i) {
            const int32_t idx = lw(pv + 0x2c + static_cast<uint32_t>(i) * 4u);
            if (idx == -1) continue;
            const uint32_t m = lwu(HB_ADDR(0x0015ffd8u)) + (static_cast<uint32_t>(idx) << 8);
            const float yaw_to = atan2_f(lwc1(m + 0x10) - hero_view().pos.x, lwc1(m + 0x14) - hero_view().pos.y);
            const float dyaw = angle_dist(hero_view().rot.z, yaw_to);
            if (u2f(0x3f490fdbu) < dyaw) continue;
            const float dxy = vec2_distance(hero_view().pos.ref(), V(m + 0x10));
            const float dpitch = angle_dist(atan2_f(dxy, lwc1(m + 0x18) - hero_view().pos.z), 0.0f);
            if (u2f(0x3f490fdbu) < dpitch) continue;
            const float d2 = vec2_distance(V(m + 0x10), hero_view().pos.ref());
            const float yterm = d2 * dyaw;
            const float pterm = d2 * dpitch;
            const float score = (d2 + (yterm + yterm)) + (pterm + pterm);
            if (target == 0 || score < best_score) {
                target = m;
                best_score = score;
            }
        }
    }

    sb(slot_moby + 0xbc, static_cast<uint32_t>(frame_scale_i(7)));
    hero_view().byte_8cf = static_cast<uint32_t>(frame_scale_i(0x32));
    hero_stat_use(0x00141920u);
    moby_sound_start(0, 0, slot_moby);
    Vec4 fire_pos;
    moby_chain_point_v(slot_moby, 0, fire_pos);
    spawn_zoomerator_projectile(slot_moby, fire_pos, target, hero_view().rot.z, hero_view().rot.y);
}

// Kalebo state 0x3e set_state.
// orig: L16:0x0021f060
void hero_state_3e_set(int32_t mode) {
    hero_view().substate = 0x15;
    hero_view().word_2284 = 8;
    hero_view().byte_20a7 = 1;
    hero_view().vec_770.ref() = hero_view().matrix.r0.ref();
    hero_view().float_860 = lwc1(0x0015ed70u) * 18.0f;
    if (mode != 0) {
        hero_anim_set(0x52, 0, static_cast<float>(frame_scale_i(5)));
    }
}

// Kalebo state 0x3e state_update.
// orig: L16:0x00216204
void hero_state_3e_update() {
    player_parts_need(kPartPose);
    Vec4 dir;
    vec3_set_length(dir, hero_view().vel.ref(), 1.0f);
    const float dot_n = vec3_dot(hero_view().up.ref(), dir);
    const int32_t steep = dot_n < u2f(0xbf4ccccdu) ? 1 : 0;
    const int32_t half_steep = dot_n < -0.5f ? 1 : 0;

    const float proj = vec3_dot(hero_view().ground_normal.ref(), hero_view().vec_770.ref());
    Vec4 along;
    vec3_set_length(along, hero_view().ground_normal.ref(), proj);
    vec3_sub(hero_view().vec_770.ref(), hero_view().vec_770.ref(), along);
    vec3_set_length(hero_view().vec_770.ref(), hero_view().vec_770.ref(), 1.0f);

    if (hero_view().half_30e == 0) {
        if (hero_view().board_orbit != 0) {
            hero_view().half_886 = static_cast<uint32_t>(frame_scale_i(0xf));
            hero_view().vec_750.ref() = hero_view().vel.ref();
        }
        hero_view().board_orbit = 0;
        if (hero_view().half_30e == 0) {
            hero_view().vec_760.ref() = hero_view().pos.ref();
            const float accel = lwc1(0x0015ed70u) * 10.0f;
            hero_view().target_speed = hero_view().float_85c + hero_view().float_868;
            sub_00212088(accel, accel);
            kalebo_3e_velocity();
        }
    }
    if (hero_view().half_30e != 0) {
        if (hero_view().board_orbit == 0) {
            sub_002120d8(u2f(0x47c34f80u));
        } else {
            hero_view().move_vel.ref() = hero_view().vel.ref();
            Vec4 corr;
            vec3_sub(corr, hero_view().vec_760.ref(), hero_view().pos.ref());
            sub_002338d0_v(corr, corr);
            const float max_corr = lwc1(0x0015ed6cu) * u2f(0x3ecccccdu);
            if (max_corr < vec3_length(corr)) {
                vec3_set_length(corr, corr, max_corr);
                vec3_add(hero_view().pos.ref(), hero_view().pos.ref(), corr);
            }
        }
    }

    if (hero_view().half_30e != 0 && hero_view().half_88a == 0 && vec3_dot(hero_view().up.ref(), hero_view().vel.ref()) < 0.0f) {
        if (steep != 0 || (half_steep != 0 && hero_view().byte_88c != 0)) {
            hero_view().board_orbit = 1;
            hero_view().move_vel.ref() = hero_view().up.ref();
            vec3_scale(hero_view().move_vel.ref(), hero_view().move_vel.ref(), -hero_view().float_85c);
            const float k = lwc1(0x0015ed6cu);
            float push = k * 1.5f;
            if (hero_view().byte_88c != 0) push = push + k * 3.0f;
            Vec4 lift;
            vec3_set_length(lift, hero_view().up.ref(), -push);
            vec3_add(hero_view().move_vel.ref(), hero_view().move_vel.ref(), lift);
            hero_view().vel.ref() = hero_view().move_vel.ref();
        }
        hero_view().byte_88c = 0;
        hero_view().float_854 = -vec3_dot(hero_view().up.ref(), hero_view().vel.ref());
    }

    const uint16_t air = hero_view().half_30e.as<uint16_t>();
    hero_view().half_88a = air;
    if (static_cast<int16_t>(air) == 0) {
        fx_params_set_0(u2f(0x3c03126fu), u2f(0x3dcccccdu));
        const float tilt = hero_view().yaw_vel * -12.0f;
        const uint32_t fx = L16_ADDR(0x0017aae0u);
        swc1(fx + 0x60, u2f(0x3f0efa35u) < tilt ? u2f(0x3f0efa35u) : tilt);
        if (tilt < u2f(0xbf0efa35u)) swc1(fx + 0x60, u2f(0xbf0efa35u));
    }
    if (hero_view().half_30e != 0) {
        if (hero_view().board_orbit == 0) {
            fx_params_set_0(u2f(0x3c75c28fu), u2f(0x3da3d70au));
            Vec4 loc;
            mat4_transform(loc, hero_view().vel.ref(), hero_view().move_matrix.ref());
            const float pitch = -atan2_f(vec2_length(loc), loc.z);
            const uint32_t fx = L16_ADDR(0x0017aae0u);
            swc1(fx + 0x64, u2f(0x3f1c61aau) < pitch ? u2f(0x3f1c61aau) : pitch);
            if (lwc1(fx + 0x64) < u2f(0xbf1c61aau)) swc1(fx + 0x64, u2f(0xbf1c61aau));
        }
    }

    if (hero_view().half_30e == 0) {
        hero_view().vec_740.ref() = hero_view().ground_normal.ref();
        if (hero_view().half_30e == 0 && pad_button_history(0x40, frame_scale_i(9), nullptr) != 0) {
            if (steep != 0 || half_steep != 0) {
                hero_view().byte_88c = 1;
            } else {
                const float nd = -vec3_dot(hero_view().up.ref(), hero_view().vel.ref());
                float hop = lwc1(0x0015ed6cu) * 5.0f;
                if (0.0f < nd) hop = hop + nd;
                hero_view().float_854 = hop;
                sub_002338d0_v(hero_view().move_vel.ref(), hero_view().move_vel.ref());
                sub_00233810_v(hero_view().move_vel.ref(), hero_view().move_vel.ref(), hero_view().float_854);
                hero_view().half_30e = 1;
            }
        }
    }

    float st[2];
    board_stick_smooth(st, P + 0x8d0, lwc1(0x0015ed64u) * u2f(0x3dcccccdu));
    if (hero_view().board_orbit != 0) {
        sub_00211cf8(0.0f, 0.0f, st[0] * (lwc1(0x0015ed6cu) * u2f(0x40c90fdbu)));
    } else if (tick_i16(hero_view().half_886.ee_addr()) == 0) {
        hero_view().move_dir.ref() = hero_view().vec_750.ref();
        const float dt2 = lwc1(0x0015ed64u);
        sub_00211e30(0, dt2 * u2f(0x3d23d70au), dt2 * u2f(0x3e99999au), lwc1(0x0015ed6cu) * u2f(0x40df66f3u));
    } else if (u2f(0x3e4ccccdu) < hero_view().stick_tilt) {
        const float vmax = (lwc1(0x0015ed6cu) * u2f(0x3fb2b8c2u)) * hero_view().stick_tilt;
        hero_view().target_yaw = atan2_f(-st[1], -st[0]);
        hero_stick_move(0, 1.0f);
        const float dt2 = lwc1(0x0015ed64u);
        sub_00211e30(0, dt2 * u2f(0x3b83126fu), dt2 * u2f(0x3e4ccccdu), vmax);
    } else {
        hero_view().yaw_vel.set_as<uint32_t>(0);
    }

    const int32_t air2 = hero_view().half_30e;
    if (air2 == 0) {
        const float target_spd = lwc1(0x0015ed6cu) * 20.0f;
        const float slope_spd = -vec3_dot(hero_view().vel.ref(), hero_view().up.ref());
        if (lwc1(0x0015ed6cu) * 0.5f < abs_f(slope_spd)) {
            if (slope_spd < 0.0f) {
                hero_view().float_85c = hero_view().float_85c + slope_spd * u2f(0x3a03126fu);
            }
            const float hi = lwc1(0x0015ed6cu) * 27.0f;
            if (hi < hero_view().float_85c) hero_view().float_85c = hi;
            const float lo = lwc1(0x0015ed6cu) * 11.0f;
            if (hero_view().float_85c < lo) hero_view().float_85c = lo;
        }
        const float dt = lwc1(0x0015ed70u);
        float delta = target_spd - hero_view().float_85c;
        const float max_up = dt * 9.0f;
        if (max_up < delta) delta = max_up;
        const float max_dn = dt * u2f(0xbf333333u);
        if (delta < max_dn) delta = max_dn;
        hero_view().float_85c = hero_view().float_85c + delta;
    } else if (frame_scale_i(8) < air2 && hero_view().board_orbit != 0) {
        const float cur = hero_view().float_85c;
        const float diff = hero_view().float_160 - cur;
        if (0.0f < diff) hero_view().float_85c = cur + diff;
    }

    if (hero_view().half_30e != 0) {
        sub_002338d0_v(hero_view().move_vel.ref(), hero_view().move_vel.ref());
        const float vz = hero_view().float_854 - hero_view().float_860;
        hero_view().float_854 = vz;
        sub_002334d0_v(hero_view().move_vel.ref(), hero_view().move_vel.ref(), -vz);
    } else {
        sub_002334d0_v(hero_view().move_vel.ref(), hero_view().move_vel.ref(), lwc1(0x0015ed70u) * 20.0f);
    }
}

// Hoverboard states 0x6b..0x6f in hero_set_state.
// orig: L5:0x0024dbb8..0x0024e0c8 / L16:0x0021f0c4..0x0021f5d4
void hero_hoverboard_set_state(uint32_t state, int32_t mode) {
    player_parts_need(kPartHud);
    switch (state) {
        case 0x6b: {
            hero_view().substate = 0x16;
            const uint32_t prev_st = hero_view().prev_state.as<uint32_t>();
            hero_view().word_2284 = 8;
            hero_view().byte_20b2 = 1;
            hero_view().byte_20a7 = 1;
            hero_view().half_89c = 0;
            hero_view().half_8bc = 0;
            if (prev_st == 0x6d || prev_st == 0x6f || prev_st == 0x6e) {
                const uint32_t alt = hero_view().word_8b4;
                if (alt != 0) {
                    const int32_t idx = path_nearest_l1(hero_view().pos.ee_addr(), alt, 0.0f);  // (Rilgar's 0x2a0260, Kalebo III's 0x271250)
                    if (idx < hero_view().half_898) hero_view().half_898 = static_cast<uint32_t>(idx);
                }
                hero_view().byte_8af = 0;
                hero_view().half_8bc = 0;
                hero_view().half_89c = 0;
                hero_view().boost_frames = 0;
                hero_view().float_8b8.set_as<uint32_t>(0);
                hero_view().race_bolt = 0;
            }
            if (hero_view().word_2094 == 0x16) {
                hero_view().float_854 = -vec3_dot(hero_view().up.ref(), hero_view().vel.ref());
            } else {
                if (lw(0x0015ed84u) == 5) {
                    hero_view().pos.x = u2f(0x43770000u);
                    hero_view().pos.y = u2f(0x438f8000u);
                    hero_view().pos.z = u2f(0x42980000u);
                    hero_view().rot.z = u2f(0xc0066666u);
                }
                const uint32_t bm = hero_view().board_moby;
                {
                    const HeroEeWrite w(P + 0x6c0, 0x210);  // (the raw write goes past the view: hero_state.h)
                    mem_fill32(P + 0x6c0, 0, 0x210);
                }
                hero_view().board_moby = bm;
                const uint32_t pv = lwu(bm + 0x78);
                hero_view().word_890 = lwu(HB_ADDR(0x0015ffd8u)) + (lwu(pv + 0x28) << 8);
                hero_view().float_860 = lwc1(0x0015ed70u) * 22.0f;
                hero_view().float_87c = u2f(0x3f9c61aau);
                hero_view().word_880 = 0xffffffffu;
                if (lbu(0x0013d388u) != 0) {
                    board_race_hud_reset();
                    const uint32_t cb0 = on_rilgar() ? L5_ADDR(0x00262ae8u) : L16_ADDR(0x002351f8u);
                    const uint32_t cb1 = on_rilgar() ? L5_ADDR(0x00262b58u) : L16_ADDR(0x00235268u);
                    const uint32_t cb2 = on_rilgar() ? L5_ADDR(0x00262f50u) : L16_ADDR(0x00235660u);
                    const uint32_t dur = static_cast<uint32_t>(float_to_int(static_cast<float>(frame_scale_i(0x11)) * 60.0f));
                    hero_view().word_880 = static_cast<uint32_t>(camera_request(0x10, 0xffff, cb0, cb1, cb2, hero_view().race_boost.ee_key(), dur));
                }
                if (level_mod_board_hud_off()) {  // enhancement: the board outside a race
                    hero_view().float_874.set_as<uint32_t>(hero_view().rot.z.as<uint32_t>());
                } else {
                    const uint32_t cb3 = on_rilgar() ? L5_ADDR(0x002661a0u) : L16_ADDR(0x002388b0u);
                    const uint32_t cb4 = on_rilgar() ? L5_ADDR(0x002661e8u) : L16_ADDR(0x002388f8u);
                    const uint32_t cb5 = on_rilgar() ? L5_ADDR(0x00266320u) : L16_ADDR(0x00238a30u);
                    const uint32_t cb6 = on_rilgar() ? L5_ADDR(0x00266710u) : L16_ADDR(0x00238e20u);
                    hero_view().float_874.set_as<uint32_t>(hero_view().rot.z.as<uint32_t>());
                    camera_request(5, 0xffff, cb3, cb4, cb5, 0, 0);
                    camera_request(7, 0xffff, cb3, cb4, cb6, 0, 0);
                }
            }
            if (mode != 0) {
                const uint32_t anim = hero_view().race_bolt != 0 ? 0x7du : 0x52u;
                hero_anim_set(anim, 0, static_cast<float>(frame_scale_i(5)));
            }
            break;
        }
        case 0x6c: {
            hero_view().substate = 0x16;
            hero_view().word_2284 = 8;
            hero_view().byte_20a7 = 1;
            hero_view().word_870 = 0;
            if (mode != 0) {
                const uint32_t anim = board_air_anim();
                hero_anim_set(anim, 5, static_cast<float>(frame_scale_i(8)));
            }
            break;
        }
        case 0x6d: {
            hero_view().byte_20a7 = 1;
            hero_view().word_2284 = 0;
            sub_00206c08();
            hero_view().boost_frames = 0;
            vec3_scale(hero_view().move_vel.ref(), hero_view().vec_110.ref(), u2f(0x3f333333u));
            hero_view().move_vel.z = lwc1(0x0015ed6cu) * 10.0f;
            hero_anim_set(0x61, 3, static_cast<float>(frame_scale_i(4)));
            break;
        }
        case 0x6e: {
            hero_view().byte_20a7 = 1;
            hero_view().word_2284 = 0;
            sub_00206c08();
            hero_view().boost_frames = 0;
            hero_view().half_8be = static_cast<uint32_t>(frame_scale_i(0x46));
            hero_view().water_z = hero_view().float_8a0;
            const int32_t spk = float_to_int(abs_f(hero_view().vel.z) * 300.0f);
            hero_land_fx(3, spk < 41 ? spk : 0x28, 1);
            hero_sound_start(3, 0);
            hero_view().half_90a = static_cast<uint32_t>(frame_scale_i(0x4b));
            const float dip = hero_view().vel.z * u2f(0x3e99999au);
            const float dip_min = lwc1(0x0015ed6cu) * u2f(0xc0b66666u);
            hero_view().float_694 = dip < dip_min ? dip_min : dip;
            const float water_z = hero_view().float_8a0;
            hero_view().float_69c = water_z;
            hero_view().word_6a0 = 0;
            const float bob = (hero_view().pos.z - water_z) - u2f(0xbdf5c28fu);
            hero_view().float_690 = u2f(0x3e4ccccdu) < bob ? u2f(0x3e4ccccdu) : bob;
            if (bob < u2f(0xbe4ccccdu)) hero_view().float_690 = u2f(0xbe4ccccdu);
            vec_clear(hero_view().move_vel.ref());
            hero_view().push_vel.ref() = hero_view().vec_110.ref();
            sub_002338d0_v(hero_view().push_vel.ref(), hero_view().push_vel.ref());
            vec3_clamp_length_v(hero_view().push_vel.ref(), lwc1(0x0015ed6cu) * 9.5f);
            hero_view().event_range = 0x68;
            if (mode != 0) {
                hero_anim_set(0x3a, 0, static_cast<float>(frame_scale_i(0x11)));
            }
            break;
        }
        case 0x6f: {
            hero_view().byte_20a7 = 1;
            hero_view().word_2284 = 0;
            sub_00206c08();
            hero_view().boost_frames = 0;
            hero_view().event_range = 0x68;
            if (mode != 0) {
                hero_anim_set(0x62, 4, static_cast<float>(frame_scale_i(4)));
            }
            break;
        }
        default:
            break;
    }
}

// Hoverboard states 0x6b..0x6f in hero_state_update.
// orig: L5:0x00246744..0x002475bc / L16:0x00216a54..0x002178cc
void hero_hoverboard_state_update(uint32_t state) {
    player_parts_need(kPartPose);
    switch (state) {
        case 0x6b:
        case 0x6c: {
            if (hero_view().pos.x < 5.0f || hero_view().pos.y < 5.0f) {
                board_place_at_respawn();
            }

            if (hero_view().half_8bc == 0) {
                if (u2f(0x3e99999au) < hero_view().float_8b8 - hero_view().ground_z) hero_view().half_8bc = 1;
            } else if (hero_view().half_30c.as<int16_t>() == 0 && hero_view().half_89c == 0) {
                hero_view().half_8bc = 0;
            }
            hero_view().float_8b8 = hero_view().ground_z;

            const bool boost_chg = hero_view().half_884 != 0 && hero_view().float_868 != lwc1(0x0015ed6cu) * 11.0f;
            if (boost_chg && hero_view().word_17ac == 0) {
                sub_00262500(hero_view().moby, P + 0x1670);
                sub_00262528(P + 0x1670, 0x28, 1);
                sub_00262528(P + 0x1670, 0x14, 2);
                sub_00262528(P + 0x1670, 0xa, 3);
            }
            const int32_t fade = (hero_view().half_884 != 0 && hero_view().float_868 != lwc1(0x0015ed6cu) * 11.0f) ? 0 : 1;
            trail_update(P + 0x1670, fade);

            const uint32_t bm = hero_view().board_moby;
            if (bm != 0) {
                if (hero_view().half_884 != 0) {
                    hero_sound_slot(7, bm, 2);
                } else {
                    const int32_t s7 = hero_view().held_slots[7];
                    if (s7 != -1) {
                        const SoundSlotView& ch = sound_view().slots[s7];
                        if (ch.moby == bm && ch.state != 0) sub_0028d918(s7);
                    }
                    hero_view().held_slots[7] = 0xffffffffu;
                }
                if (hero_view().half_8bc == 0) {
                    hero_sound_slot(6, hero_view().board_moby, 0);
                } else {
                    const int32_t s6 = hero_view().held_slots[6];
                    if (s6 != -1) {
                        const SoundSlotView& ch = sound_view().slots[s6];
                        if (ch.moby == hero_view().board_moby && ch.state != 0) sub_0028d918(s6);
                    }
                    hero_view().held_slots[6] = 0xffffffffu;
                }
            }

            const uint32_t trick_btn = hero_view().half_89c != 0 && (lwu(0x0013cae0u) & 0xfu) != 0 ? 1u : 0u;
            hero_view().byte_88d = trick_btn;

            const bool wants_boost = (((lwu(0x0013cae0u) & 0x80u) != 0 || hero_view().half_8cc != 0) && hero_view().race_boost != 0) ||
                                     hero_view().boost_frames != 0;
            if (wants_boost) {
                tick_i16(hero_view().half_8cc.ee_addr());
                if (hero_view().half_884 == 0) hero_view().half_8cc = static_cast<uint32_t>(frame_scale_i(0x14));
                const float dt2 = lwc1(0x0015ed64u);
                const float dt1 = lwc1(0x0015ed6cu);
                hero_view().half_884 = 1;
                spring_to_cell(hero_view().float_87c.ref(), hero_view().float_858.cell(), u2f(0x3f9c61aau), dt2 * u2f(0x3c23d70au), dt2 * u2f(0x3e99999au), dt1 * u2f(0x3f32b8c2u));
                approach_f_v(hero_view().float_868.ref(), lwc1(0x0015ed6cu) * 11.0f, lwc1(0x0015ed70u) * 20.0f);
                if (hero_view().boost_frames != 0) {
                    tick_i32(hero_view().boost_frames.ee_addr());
                } else {
                    tick_i32(hero_view().race_boost.ee_addr());
                }
                const uint32_t bm2 = hero_view().board_moby;
                if (bm2 != 0) sb(bm2 + 0xbc, 1);
            } else {
                const float dt2 = lwc1(0x0015ed64u);
                const float dt1 = lwc1(0x0015ed6cu);
                hero_view().half_884 = 0;
                spring_to_cell(hero_view().float_87c.ref(), hero_view().float_858.cell(), u2f(0x3f9c61aau), dt2 * u2f(0x3be56042u), dt2 * u2f(0x3e99999au), dt1 * u2f(0x3f060a92u));
                approach_f_v(hero_view().float_868.ref(), 0.0f, lwc1(0x0015ed70u) * 10.0f);
            }

            Mat4 unused_mat;
            if (hero_view().half_30e == 0) {
                if (hero_view().float_2dc < 1.0f) {
                    vec3_set_length(hero_view().vec_790.ref(), hero_view().vel.ref(), 1.0f);
                    hero_view().vec_780.ref() = hero_view().ground_normal.ref();
                    vec3_set_length(hero_view().vec_780.ref(), hero_view().vec_780.ref(), 1.0f);
                }
                const float dt = lwc1(0x0015ed70u);
                align_to_up_v(hero_view().vec_780.ref(), unused_mat, 0, dt * u2f(0x42517084u), dt * u2f(0x3b64c388u), 0.0f);
            } else if (hero_view().byte_88d == 0) {
                vec_clear(hero_view().vec_780.ref());
                const float dt = lwc1(0x0015ed70u);
                const float dt2 = lwc1(0x0015ed64u);
                hero_view().vec_780.z = 1.0f;
                align_to_up_v(hero_view().vec_780.ref(), unused_mat, 0, dt * u2f(0x422e886eu), dt2 * u2f(0x3e4ccccdu), 0.0f);
            }

            const float dt0 = lwc1(0x0015ed70u);
            if (hero_view().byte_257 != 0) {
                approach_f_v(hero_view().float_85c.ref(), 0.0f, dt0 * 5.0f);
            } else {
                approach_f_v(hero_view().float_85c.ref(), lwc1(0x0015ed6cu) * 15.0f, dt0 * 17.0f);
            }
            const float accel = lwc1(0x0015ed70u) * 36.0f;
            hero_view().target_speed = hero_view().float_85c + hero_view().float_868;
            sub_00212088(accel, accel);

            if (hero_view().half_30e == 0) {
                hero_view().float_874 = hero_view().rot.z;
                hero_view().float_878.set_as<uint32_t>(0);
                sub_002120d8(u2f(0x47c34f80u));
            } else {
                sub_002120d8(hero_view().float_874);
                if (hero_view().byte_88d == 0 && abs_f(hero_view().rot.y) < u2f(0x3f32b8c2u) &&
                    abs_f(hero_view().rot.x) < u2f(0x3f32b8c2u)) {
                    const float dt2 = lwc1(0x0015ed64u);
                    spring_angle_cell(hero_view().rot.z.ref(), hero_view().float_878.cell(), 0, hero_view().float_874, dt2 * u2f(0x3d23d70au), dt2 * u2f(0x3e99999au), lwc1(0x0015ed6cu) * u2f(0x40df66f3u));
                }
            }

            if (hero_view().half_30c.as<int16_t>() != 0 && hero_view().byte_88d != 0) {
                hero_view().float_878.set_as<uint32_t>(0);
                hero_view().yaw_vel.set_as<uint32_t>(0);
                vec_clear(hero_view().vec_720.ref());
            } else {
                float st[2];
                board_stick_smooth(st, hero_view().vec_720.ee_addr(), lwc1(0x0015ed64u) * u2f(0x3e2e147bu));
                const float dir = angle_add(camera_view().angles.z, atan2_f(-st[1], st[0]));
                const float stick_mag = hero_view().stick_tilt;
                hero_view().target_yaw = dir;
                if (u2f(0x3e4ccccdu) < stick_mag) {
                    const float dt1 = lwc1(0x0015ed6cu);
                    const float dt2 = lwc1(0x0015ed64u);
                    float k = dt2 * u2f(0x3ba3d70au);
                    const float d = dt2 * u2f(0x3e99999au);
                    float vmax = (dt1 * u2f(0x403de44eu)) * stick_mag;
                    if (hero_view().half_30c.as<int16_t>() != 0) {
                        k = dt2 * u2f(0x3b727bb3u);
                        vmax = (dt1 * u2f(0x3fdf66f3u)) * stick_mag;
                    }
                    const uint32_t sp = ee_stack_alloc(0x10);
                    swc1(sp, hero_view().yaw_vel);
                    sub_00211e30(0, k, d, vmax);
                    if (hero_view().half_30e != 0) {
                        spring_angle_v(hero_view().float_874.ref(), sp, 0, hero_view().target_yaw, k, d, vmax);
                    }
                    ee_stack_free(0x10);
                }
            }

            const float lean_turn = hero_view().stick_tilt < u2f(0x3e4ccccdu) ? 0.0f : hero_view().yaw_vel;
            fx_params_set_3(u2f(0x3ca3d70au), u2f(0x3e4ccccdu));
            const uint32_t fx = HB_ADDR(0x0017aae0u);
            const float r1 = lean_turn * -22.0f;
            const float r0 = lean_turn * 37.0f;
            swc1(HB_ADDR(0x0017ad54u), r1);
            swc1(HB_ADDR(0x0017ad58u), r0);
            if (0.0f < lean_turn) swc1(HB_ADDR(0x0017ad50u), r1);

            fx_params_set_0(u2f(0x3c03126fu), u2f(0x3dcccccdu));
            const float tilt = lwc1(fx + 0x60) + lean_turn * -11.0f;
            swc1(fx + 0x60, u2f(0x3f29c91fu) < tilt ? u2f(0x3f29c91fu) : tilt);
            if (tilt < u2f(0xbf29c91fu)) swc1(fx + 0x60, u2f(0xbf29c91fu));

            fx_params_set_1(u2f(0x3c449ba6u), u2f(0x3e6147aeu));
            swc1(fx + 0x114, lean_turn * 25.0f);
            swc1(fx + 0x110, lean_turn * -10.0f);

            if (hero_view().half_30e != 0 && hero_view().byte_88d != 0) {
                const Vec4 pivot = V(HB_ADDR(0x00179be0u) + (hero_view().byte_88f << 4));
                hero_view().yaw_vel.set_as<uint32_t>(0);
                float ts[2];
                board_stick_smooth(ts, P + 0x6c0, lwc1(0x0015ed64u) * u2f(0x3e4ccccdu));
                const float rate = lwc1(0x0015ed6cu) * u2f(0x41437a14u);
                const float dx = -ts[0] * rate;
                const float dy = -ts[1] * rate;
                hero_view().floats_6d0[0] = hero_view().floats_6d0[0] + dx;
                hero_view().floats_6d0[1] = hero_view().floats_6d0[1] + dy;
                sub_002090d0_v(pivot, dx, dy, 0.0f);
            }

            board_race_progress();

            const float base_vz = hero_view().byte_257 == 0 ? hero_view().vel.z : hero_view().vec_120.z;
            hero_view().move_vel.z = base_vz - hero_view().float_860;
            if (hero_view().half_30e == 0) {
                const float vz0 = hero_view().vel.z;
                if (vz0 < 0.0f) {
                    if (hero_view().move_vel.z < vz0) hero_view().move_vel.z = vz0;
                } else {
                    const float floor_cap = -hero_view().float_860 * 1.5f;
                    if (hero_view().move_vel.z < floor_cap) hero_view().move_vel.z = floor_cap;
                }
            }

            if (hero_view().half_89c == 0 && hero_view().half_30e < frame_scale_i(5) && hero_view().float_2dc < 0.5f) {
                hero_view().move_vel.z = hero_view().move_vel.z - lwc1(0x0015ed70u) * 20.0f;
            }
            if (hero_view().pos.z < hero_view().ground_z) hero_view().pos.z = hero_view().ground_z;

            Vec4 center;
            vec3_scale(center, hero_view().vel.ref(), 3.0f);
            vec3_add(center, center, hero_view().centre.ref());
            int32_t nhits = mobys_in_sphere_v(center, u2f(0x3f333333u), 0, hero_view().moby, nullptr);
            if (nhits != 0) {
                Vec4 push;
                vec3_scale(push, hero_view().vel.ref(), 7.0f);
                if (nhits > 0) {
                    for (int32_t i = 0; nhits != 0; --nhits, ++i) {
                        const uint32_t m = coll_hit_list_at(i);
                        if (moby_in_range_class_500(m) != 0 || lh(m + 0xa6) == 0x85) {
                            sub_00259bc8_v(m, hero_view().moby, 0x10000u, hero_view().pos.ee_addr(), push, 1.0f);
                        }
                    }
                }
            }
            break;
        }
        case 0x6d: {
            const uint32_t bm = hero_view().board_moby;
            if (bm != 0) sb(bm + 0xbc, 2);
            float spd = vec2_length(hero_view().move_vel.ref());
            approach_f_v(spd, 0.0f, lwc1(0x0015ed70u) * 15.0f);
            vec2_set_length(hero_view().move_vel.ref(), hero_view().move_vel.ref(), spd);
            const float g = lwc1(0x0015ed70u) * 27.0f;
            sub_002334d0_v(hero_view().move_vel.ref(), hero_view().vec_120.ref(), g);
            const int32_t ft = float_to_int(hero_fall_time(60.0f, g, -1.0f));
            if (ft != 0 && 1.0f < static_cast<float>(0x10) - hero_view().anim_pos) {
                sub_00208f20(static_cast<float>(0x10), static_cast<float>(ft), 0.5f, -1.0f);
                if (u2f(0x3f99999au) < hero_view().anim_speed) hero_view().anim_speed = u2f(0x3f99999au);
                if (hero_view().anim_speed < u2f(0x3ea8f5c3u)) hero_view().anim_speed = u2f(0x3ea8f5c3u);
                if (hero_view().float_2dc < 0.5f && hero_view().anim_speed < 1.0f) hero_view().anim_speed = 1.0f;
            } else {
                hero_view().anim_speed = 1.0f;
            }
            const float rate = u2f(0x40c37a14u);
            turn_towards(hero_view().rot.y.ee_addr(), 0, 0.0f, lwc1(0x0015ed6cu) * rate);
            turn_towards(hero_view().rot.ee_addr(), 0, 0.0f, lwc1(0x0015ed6cu) * rate);
            break;
        }
        case 0x6e: {
            const uint32_t bm = hero_view().board_moby;
            if (bm != 0) sb(bm + 0xbc, 2);
            const float rate = u2f(0x40c37a14u);
            vec_clear(hero_view().move_vel.ref());
            sub_00216710(lwc1(0x0015ed70u) * 4.5f);
            sub_00227d40();
            turn_towards(hero_view().rot.y.ee_addr(), 0, 0.0f, lwc1(0x0015ed6cu) * rate);
            turn_towards(hero_view().rot.ee_addr(), 0, 0.0f, lwc1(0x0015ed6cu) * rate);
            break;
        }
        case 0x6f: {
            const float rate = u2f(0x40c37a14u);
            vec_clear(hero_view().move_vel.ref());
            turn_towards(hero_view().rot.y.ee_addr(), 0, 0.0f, lwc1(0x0015ed6cu) * rate);
            turn_towards(hero_view().rot.ee_addr(), 0, 0.0f, lwc1(0x0015ed6cu) * rate);
            turn_towards(hero_view().rot.z.ee_addr(), 0, hero_view().float_8a4, lwc1(0x0015ed6cu) * u2f(0x410ba058u));
            break;
        }
        default:
            break;
    }
}

// Hoverboard states 0x6b..0x6f in hero_input_update; returns true to bypass hero_input_update's epilogue.
// orig: L5:0x0025a160..0x0025a954 / L16:0x0022b660..0x0022be54
bool hero_hoverboard_input_update(uint32_t state) {
    switch (state) {
        case 0x6b: {
            tick_i16(hero_view().half_89e.ee_addr());
            if (board_crash_and_land_check() != 0) return false;

            if (hero_view().half_89c != 0) {
                if (hero_view().half_30e == 0) {
                    hero_view().half_8bc = 0;
                    hero_view().half_89c = 0;
                    hero_view().half_89e = static_cast<uint32_t>(frame_scale_i(5));
                }
                if (hero_view().half_89c != 0) hero_view().half_89c = hero_view().half_89c.as<uint16_t>() + 1u;
            }

            hero_view().floats_7d0[static_cast<uint32_t>(hero_view().half_8b2)] = hero_view().float_2dc;
            const uint16_t raw_cnt = static_cast<uint16_t>(hero_view().half_8b0.as<uint16_t>() + 1u);
            hero_view().half_8b0 = raw_cnt;
            if (!(static_cast<int16_t>(raw_cnt) < 33)) hero_view().half_8b0 = 0x20;
            const int32_t b2 = hero_view().half_8b2;
            const int32_t b2_next = b2 + 1;
            const int32_t b2_div = (-1 < b2_next ? b2_next : b2 + 0x20) >> 5;
            hero_view().half_8b2 = static_cast<uint32_t>(b2_next - (b2_div << 5));

            float max_drop = 0.0f;
            for (int32_t i = 0; i < frame_scale_i(0x1e); ++i) {
                const int32_t cur_b2 = hero_view().half_8b2 - i;
                const int32_t lim_b0 = hero_view().half_8b0 - 1;
                const int32_t sh_in = cur_b2 + 0x20;
                const int32_t q = (-1 < sh_in ? sh_in : cur_b2 + 0x3f) >> 5;
                int32_t slot = sh_in - (q << 5);
                if (lim_b0 < slot) slot = lim_b0;
                const float d = hero_view().floats_7d0[static_cast<uint32_t>(slot)];
                if (max_drop < d) max_drop = d;
            }

            Vec4 vel_up = hero_view().vec_110.ref();
            float vz_up = vel_up.z;
            if (u2f(0xbccccccdu) < vz_up) {
                max_drop = sin_vu(hero_view().float_2e0) * hero_view().float_164;
                if (max_drop < 0.0f) max_drop = 0.0f;
                const float half_spd = hero_view().float_164 * 0.5f;
                if (half_spd < max_drop) max_drop = half_spd;
                vz_up = vel_up.z;
            } else {
                max_drop = vz_up;
            }
            if (vz_up < 0.0f) vel_up.z = 0.0f;
            if (max_drop < 0.0f) max_drop = 0.0f;

            if (hero_view().byte_12e8 != 0) hero_view().half_8ac = static_cast<uint32_t>(frame_scale_i(7));
            tick_i16(hero_view().half_8ac.ee_addr());

            if (hero_view().half_89c == 0) {
                const bool can_jump = (hero_view().half_30e < frame_scale_i(4) || hero_view().half_8bc == 0) && hero_view().half_89e == 0;
                if (can_jump && pad_button_history(0x40, frame_scale_i(9), nullptr) != 0) {
                    hero_view().half_8bc = 1;
                    hero_view().half_89c = 1;
                    {
                        const HeroEeWrite w(P + 0x6c0, 0x60);  // (the raw write goes past the view: hero_state.h)
                        mem_fill32(P + 0x6c0, 0, 0x60);
                    }
                    if (hero_view().half_8ac != 0) {
                        const float jz = max_drop + lwc1(0x0015ed6cu) * u2f(0x416b3333u);
                        hero_view().vel.z = jz;
                        hero_view().vec_110.z = jz;
                        hero_view().vec_120.z = jz;
                        hero_set_state(0x6c, 1);
                        return false;
                    }
                    const int32_t blend = frame_scale_i(0xa);
                    hero_anim_set(board_air_anim(), 5, static_cast<float>(blend));
                    const uint32_t bm = hero_view().board_moby;
                    if (bm != 0) moby_anim_set(bm, 6, 5, blend);
                    const float jz = max_drop + lwc1(0x0015ed6cu) * 5.5f;
                    hero_view().vel.z = jz;
                    hero_view().vec_110.z = jz;
                    hero_view().vec_120.z = jz;
                    return false;
                }
            }

            if (hero_view().half_89c != 0 && hero_view().half_89c < frame_scale_i(0x11) && hero_view().state != 0x6c) {
                if ((lwu(0x0013cae0u) & 0x40u) != 0 || hero_view().half_89c < frame_scale_i(4)) {
                    const float add = lwc1(0x0015ed6cu) * u2f(0x3f170a3du);
                    const float z1 = vel_up.z + add;
                    const float z0 = hero_view().vel.z + add;
                    hero_view().vec_120.z = z1;
                    hero_view().vel.z = z0;
                    hero_view().vec_110.z = z1;
                }
            }

            board_tricks_anim_update();
            board_track_pickups_update();
            board_trick_score_update();

            const uint32_t hm = hero_view().moby;
            const uint32_t cur_a = lbu(hm + 0x53);
            if ((cur_a == 0x55 || cur_a == 0x7f) && lbu(hm + 0x51) < 12u) {
                const int32_t ft = hero_view().half_888;
                if (ft != 0) sub_00208f20(27.0f, static_cast<float>(ft), 0.5f, -1.0f);
                if (u2f(0x3f99999au) < hero_view().anim_speed) hero_view().anim_speed = u2f(0x3f99999au);
            }

            const uint32_t g_anim = board_ground_anim();
            const uint32_t now_a = lbu(hm + 0x53);
            if ((now_a == 0x52 || now_a == 0x7d) && (g_anim == 0x68 || g_anim == 0x7e)) {
                hero_anim_set(g_anim, 0, static_cast<float>(frame_scale_i(7)));
            } else if ((now_a == 0x68 || now_a == 0x7e) && (g_anim == 0x52 || g_anim == 0x7d)) {
                hero_anim_set(g_anim, 0, static_cast<float>(frame_scale_i(0x11)));
            }

            if (hero_view().half_30c.as<int16_t>() == 0) {
                hero_view().anim_speed = 1.0f;
                const uint32_t ca = lbu(hero_view().moby + 0x53);
                if ((ca == 0x55 || ca == 0x7f) && hero_view().anim_pos < 25.0f) {
                    hero_anim_set(board_air_anim(), 0xe, static_cast<float>(frame_scale_i(8)));
                }
            }

            if ((hero_view().anim_flags.as<uint32_t>() & 2u) != 0 && lbu(hero_view().moby + 0x53) != g_anim) {
                hero_anim_set(g_anim, 0, static_cast<float>(frame_scale_i(0xa)));
            }
            return false;
        }
        case 0x6c: {
            const uint32_t cur_a = lbu(hero_view().moby + 0x53);
            if (cur_a == 0x55 || cur_a == 0x7f) {
                const int16_t ft = static_cast<int16_t>(float_to_int(hero_fall_time(60.0f, hero_view().float_860, -1.0f)));
                hero_view().half_888 = static_cast<uint16_t>(ft);
                if (ft != 0) sub_00208f20(27.0f, static_cast<float>(ft), 0.5f, -1.0f);
                if (u2f(0x400ccccdu) < hero_view().anim_speed) hero_view().anim_speed = u2f(0x400ccccdu);
            }
            if (board_crash_and_land_check() != 0) return false;
            board_tricks_anim_update();
            board_track_pickups_update();
            board_trick_score_update();
            return false;
        }
        case 0x6d: {
            bool fell_into_6e = false;
            if (level_mod_board_free()) {  // enhancement: the board outside a race
                fell_into_6e = level_mod_board_fell(hero_view().pos.z);
            } else {
                const uint32_t pl = level_mod_board_planet(lwu(0x0015ed84u));
                if (pl == 5u && hero_view().pos.z < u2f(0x4275999au)) {
                    hero_view().float_8a0 = u2f(0x4275999au);
                    fell_into_6e = true;
                } else if (pl == 0x10u && hero_view().pos.z < u2f(0x42980000u)) {
                    hero_view().float_8a0 = u2f(0x42980000u);
                    fell_into_6e = true;
                }
            }
            if (fell_into_6e) {
                hero_set_state(0x6e, 1);
                uint16_t raw;
                {
                    const HeroEeRead r(P + 0x198, 2);  // (the raw read goes past the view: hero_state.h)
                    raw = static_cast<uint16_t>(static_cast<uint32_t>(frame_scale_i(0x46)) - lhu(P + 0x198));
                }
                hero_view().half_8be = raw;
                if (static_cast<int16_t>(raw) < frame_scale_i(0x1e)) {
                    hero_view().half_8be = static_cast<uint32_t>(frame_scale_i(0x1e));
                }
                return true;  // immediate return from hero_input_update (skips epilogue)
            }
            if ((hero_view().anim_flags.as<uint32_t>() & 2u) != 0) board_place_at_respawn();
            return false;
        }
        case 0x6e: {
            if (hero_view().pos.x < 5.0f || hero_view().pos.y < 5.0f || hero_view().half_8be < hero_view().state_frames) {
                board_place_at_respawn();
            }
            return false;
        }
        case 0x6f: {
            if ((hero_view().anim_flags.as<uint32_t>() & 2u) != 0) board_place_at_respawn();
            return false;
        }
        default:
            return false;
    }
}

}  // namespace rac1
