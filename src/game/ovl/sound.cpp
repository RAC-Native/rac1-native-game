// Ported overlay code: the game's sounds. 30 slots at 0x13e5c0 (stride 0x70): +0 the driver's
// handle, +4 the state (7 to start, 1 started, 2 playing, 4 to stop, 6 stopping, 0 free), +8 the
// sound's definition (+0x1a the sound, +0x1c the bank), +0x18 the moby it follows, +0x20 the
// position; their per-frame update 0x28cc08 sends them to 989snd.
#include <rac/core/players.h>
#include <algorithm>
#include <cstdio>

#include <host/sound_listeners.h>
#include <game/hero/hero.h>
#include <game/collision/collision.h>
#include <game/lib/snd989.h>
#include <runtime/iop/snd989_iop.h>
#include <game/ovl/blarg_own.h>
#include <game/ovl/variants_l6.h>
#include <game/ovl/umbris_hooks.h>
#include <game/ovl/gaspar_hooks.h>
#include <game/ovl/batalia_hooks.h>
#include <game/ovl/orxon_hooks.h>
#include <game/ovl/pokitaru_hooks.h>
#include <game/ovl/hoven_hooks.h>
#include <game/ovl/gemlik_hooks.h>
#include <game/ovl/oltanis_hooks.h>
#include <game/ovl/quartu_hooks.h>
#include <game/ovl/kalebo_hooks.h>
#include <game/ovl/veldin_orbit_hooks.h>
#include <game/ovl/veldin_finale_hooks.h>
#include <game/ovl/kerwan_hooks.h>
#include <game/ovl/variants_l2.h>
#include <game/ovl/ovl_reloc.h>
#include <game/boot/level_read.h>
#include <game/ovl/enemy_749.h>
#include <game/ovl/eudora_mobys.h>
#include <game/ovl/rilgar_hooks.h>
#include <game/ovl/music_streams.h>
#include <game/ovl/novalis_level_fns.h>
#include <game/ovl/sound_emitter.h>
#include <game/ovl/ovl.h>
#include <game/math/vecmath.h>
#include <game/ovl/ovl_common.h>
#include <game/port_stubs.h>
#include <game/sound/sound_slots.h>
#include <game/level/level_read.h>
#include <game/camera/cameras.h>
#include <game/ovl/frame_stages.h>

namespace rac1 {

int advanced_audio_channels();  // advanced.cpp: Options > Sound's 5.1 / 7.1 (the device's channels)

// A play reply: the slot's handle; none (0) frees it, a started one is playing.
// orig: 0x0028e108
void snd_play_reply(int32_t reply, uint64_t data) {
    const uint32_t s = static_cast<uint32_t>(data);
    if (s == 0) return;
    const SoundSlotView& e = sound_view().slot_at(s);
    e.handle = static_cast<uint32_t>(reply);
    if (reply == 0) {
        e.state = 0;
        e.moby = 0;
        e.emitter = 0;
    } else if (e.state == 1) {
        e.state = 2;
    }
}

// A set / still-playing reply: the slot's handle; none (0) means the sound ended: freed.
// orig: 0x0028e150
void snd_set_reply(int32_t reply, uint64_t data) {
    const uint32_t s = static_cast<uint32_t>(data);
    if (s == 0) return;
    const SoundSlotView& e = sound_view().slot_at(s);
    e.handle = static_cast<uint32_t>(reply);
    if (reply == 0) {
        e.state = 0;
        e.moby = 0;
        e.emitter = 0;
    }
}

// (host: the listeners of a local split screen, src/host/sound_listeners.h)
int (*g_sound_listeners_hook)(SoundListener* out, int max) = nullptr;

// orig: (none) the nearest listener (sound_listeners.h)
namespace {
// the listeners as the engine's players (rac/core/players.h): listener i player i, its camera's eye the listener's point, each
// present; this machine's own (the network's `own`) its local player
using Ears = rac::PlayersT<kSoundListenersMax, kSoundListenersMax>;
Ears ears_as_players(const SoundListener* l, int n, rac::LocalPlayers* local) {
    Ears ps;
    ps.count = static_cast<uint8_t>(n);
    ps.present = n >= 32 ? ~0u : (1u << n) - 1u;
    if (local != nullptr) local->mask = 0;
    for (int i = 0; i < n; ++i) {
        rac::CameraPose& c = ps.view[static_cast<rac::ViewId>(i)];
        c.eye[0] = l[i].pos.x, c.eye[1] = l[i].pos.y, c.eye[2] = l[i].pos.z;
        if (l[i].under != 0) c.flags |= rac::kViewUnderwater;
        if (local != nullptr && l[i].own) local->mask |= 1u << i;
    }
    return ps;
}
}  // namespace

// (the session's ear: the nearest of every present player, the same on every machine: rac::nearest_present)
int sound_nearest_listener(const Vec4& p, float* distance) {
    if (g_sound_listeners_hook == nullptr) return -1;
    SoundListener l[kSoundListenersMax];
    const int n = g_sound_listeners_hook(l, kSoundListenersMax);
    if (n < 2) return -1;
    const Ears ps = ears_as_players(l, n, nullptr);
    const float at[3] = {p.x, p.y, p.z};
    rac::PlayerId who{};
    if (!rac::nearest_present(ps, at, &who, distance)) return -1;
    return static_cast<int>(rac::index(who));
}

namespace {
// (this machine's own ear: its local player (LocalPlayers), presentation only; -1 when none is here. Its last, as before)
int sound_own_listener(const SoundListener* l, int n) {
    if (n < 2) return -1;
    rac::LocalPlayers local;
    (void)ears_as_players(l, n, &local);
    int own = -1;
    for (int i = 0; i < n; ++i)
        if (local.has(static_cast<rac::PlayerId>(i))) own = i;
    return own;
}
}  // namespace

namespace {
// orig: (helper) 0x0028c760's body, from the camera at `cam`
void sound_listener_point_from(Vec4& p, const Vec4& cam) {
    rand_dir_scaled_v(p, 0.5f, 6.0f);
    vec3_add(p, p, cam);
    if (segment_collide_v(cam, p, 0x82, sound_view().occlusion_ignore, nullptr) != 0) {
        vec3_sub(p, coll_hit_point(), cam);
        vec3_scale(p, p, 0.75f);
        vec3_add(p, p, cam);
    }
}
// orig: (helper) 0x0028c810's body, from the camera at `cam`
uint32_t sound_line_blocked_from(uint32_t slot, const Vec4& from, const Vec4& cam) {
    const SoundSlotView& s = sound_view().slot_at(slot);
    Vec4 t = Vec4{};
    vec3_sub(t, s.pos.ref(), cam);
    vec3_scale(t, t, 0.75f);
    vec3_clamp_length_vu(t, t, 64.0f);
    vec3_add(t, t, cam);
    return static_cast<uint32_t>(segment_collide_v(from, t, 0x82, s.moby, nullptr));
}
// orig: (helper) 0x0028c9e8's body, from the camera at `cam`
int32_t sound_pan_from(uint32_t pos, const Mat4& m, const Vec4& cam) {
    Vec4 t = Vec4{};
    vec3_sub(t, sound_view().vec_at(pos).ref(), cam);
    mat4_transform(t, t, m);
    const float k = clampf(vec2_length(t) - 1.0f, 0.0f, 1.0f);
    const float a = atan2_f(t.x, t.y);
    return float_to_int(-a * 180.0f * k * 0.31830987f);
}
// orig: (none) — host, network play: this machine's own volume and pan of a slot's next play / set command (snd_own_next):
// from its own listener `own` when the session's (`ear`, the nearest player's camera) is another's, and for another player's
// hero's own sounds (no distance in the game: from wherever that hero is), as the game would for its distance
void own_next(const SoundSlotView& e, uint32_t todo, int ear, int own, const SoundListener* ears, const Mat4& own_view, int32_t vol,
              int32_t f) {
    const uint32_t m = e.moby;
    bool other_hero = false;
    if ((e.flags & 0x10) != 0 && m != 0 && m != ears[own].hero)
        for (int k = 0; k < kSoundListenersMax; ++k)
            if (k != own && ears[k].hero == m) other_hero = true;
    if (ear == own && !other_hero) return;
    const uint32_t def = e.def;
    const float d = vec3_distance(e.pos.ref(), ears[own].pos);
    const int32_t fo = sub_0028c8b0(def, d, lwc1(def + 0), lwc1(def + 4));
    int32_t v;
    // (a sound the game plays at no distance (flags 0x10: a hero's own, a bolt's jingle, an item's) on a moby nearer another
    // player: that player's, heard here only near it: whole within 10 units, nothing past 50. The game's own range of such a
    // sound is wide or none: every player's bolts were heard everywhere, playtest of 19.12)
    if ((e.flags & 0x10) != 0 && m != 0 && (other_hero || ear != own)) {
        const float k = d <= 10.0f ? 1.0f : d >= 50.0f ? 0.0f : 1.0f - (d - 10.0f) / 40.0f;
        const int32_t x = (fo * vol < 0 ? fo * vol + 0x3ff : fo * vol) >> 10;  // (the game's range too, where it has one)
        v = static_cast<int32_t>(static_cast<float>(x) * k);
    } else if (other_hero || f <= 0) {
        const int32_t x = fo * vol;
        v = (x < 0 ? x + 0x3ff : x) >> 10;
    } else {
        v = static_cast<int32_t>(static_cast<int64_t>(vol) * fo / f);
    }
    // (a moby's sound past its range from here, heard nearer another player: the game keeps its range's least volume at any
    // distance (a bolt's jingle: 716 of 921), where only its camera could be; from here it fades out by half its range
    // more. Every player's bolts were heard everywhere, playtest of 19.12. The ambience beds (no moby) keep the game's)
    if (const float hi = lwc1(def + 4); m != 0 && (e.flags & 0x10) == 0 && ear != own && hi > 0.0f && d > hi)
        v = d >= hi * 1.5f ? 0 : static_cast<int32_t>(static_cast<float>(v) * (1.0f - (d - hi) / (hi * 0.5f)));
    int32_t pan = 0;
    if ((todo & 2) != 0 || other_hero) pan = sound_pan_from(e.ee_addr() + offsetof(SoundSlot, pos), own_view, ears[own].pos);
    snd_own_next(std::clamp(v, 0, 0x400), pan);
}
// orig: (none) the other listeners' motion over their last 4 positions, as sound_frame's of the camera (0x13e550)
struct ListenerTrack {
    Vec4 ring[4]{};
    int at = 0;
};
ListenerTrack g_tracks[kSoundListenersMax];
Vec4 listener_motion(int who, const Vec4& pos) {
    ListenerTrack& t = g_tracks[who];
    t.at = (t.at + 1) % 4;
    t.ring[t.at] = pos;
    Vec4 motion = Vec4{};
    int n = 0;
    for (int a = t.at, b = (a + 3) % 4; b != t.at; a = b, b = (b + 3) % 4) {
        Vec4 d = Vec4{};
        vec3_sub(d, t.ring[a], t.ring[b]);
        if (!(vec3_length(d) < lwc1(0x0015ed6c) * 60.0f)) break;
        ++n;
        vec3_add(motion, motion, d);
    }
    if (n >= 2) vec3_scale(motion, motion, 1.0f / static_cast<float>(n));
    return motion;
}
}  // namespace

// A point near the camera the sounds are heard from: the camera plus a random offset (0.5..6),
// pulled back to 3/4 of the way to a wall in between (collision 0x82, ignoring 0x13e5bc).
// orig: 0x0028c760
void sound_listener_point_v(Vec4& p) { sound_listener_point_from(p, camera_view().position.ref()); }
// orig: 0x0028c760 (EE address)
void sound_listener_point(uint32_t p) { sound_listener_point_v(V(p)); }

// Whether a sound is blocked from a listener point: the line from `from` to a point 3/4 of the
// way from the camera to the sound (at most 64 out), collision 0x82 ignoring its moby.
// orig: 0x0028c810
uint32_t sound_line_blocked_v(uint32_t slot, const Vec4& from) { return sound_line_blocked_from(slot, from, camera_view().position.ref()); }

// A sound's pan from its position: its angle in the camera's view, in degrees, scaled down
// within 1 unit of the camera (the view matrix `m`, transposed).
// orig: 0x0028c9e8
int32_t sound_pan(uint32_t slot, uint32_t pos, const Mat4& m) { return sound_pan_from(pos, m, camera_view().position.ref()); (void)slot; }

// The sounds' frame: the reverb and the group volumes, the listener's motion (the camera's
// last 4 positions, 0x13e550), each slot's volume (distance 0x28c9a0, occlusion: 36 bytes of
// blocked lines, 0x28c810), pan and Doppler pitch, then the starts / updates / stops sent to
// 989snd; the music streams (0x265aa8); the batch released, sent and held again.
// orig: 0x0028cc08
int32_t sound_frame() {
    const SoundQueriesScope queries_scope;  // (host: the occlusion's queries kept out of a net game's state, frame_stages.h)
    const int32_t under = camera_view().underwater;  // the hero under water: muffled
    float surface = 0.0f;
    if (under != 0) surface = hero_view().water_z;
    snd_flush();
    const SoundView sv = sound_view();
    const uint32_t rv = sv.reverb_changes;
    if ((rv & 8) != 0) {
        snd_cmd_ef68(2, 0, 0, 0, 0);
    } else if ((rv & 0x13) != 0) {
        snd_cmd_ef68(2, sv.reverb_type, sv.reverb_depth, sv.reverb_delay, sv.reverb_feedback);
    } else if ((rv & 4) != 0) {
        snd_cmd_efe0(2, sv.reverb_depth, 0xc, 3);
    }
    sv.reverb_changes = 0;
    Vec4 listener = Vec4{};
    if ((lw(OV(0x0015f5c4)) == 0 || lw(OV(0x0015f5c4)) == 2) && lw(OV(0x0015f5a8)) == 0) {
        sound_listener_point_v(listener);
    }
    Vec4 motion = Vec4{};
    const int32_t cur = (sv.camera_ring_index + 1) % 4;
    sv.camera_ring_index = static_cast<uint32_t>(cur);
    sv.camera_ring[cur] = camera_view().position.ref();
    int32_t n = 0;
    int32_t a = cur;
    int32_t b = (cur + 3) % 4;
    if (b != a) {
        do {
            Vec4 d = Vec4{};
            vec3_sub(d, sv.camera_ring[a].ref(), sv.camera_ring[b].ref());
            if (!(vec3_length(d) < lwc1(0x0015ed6c) * 60.0f)) break;
            ++n;
            vec3_add(motion, motion, d);
            a = b;
            b = (b + 3) % 4;
        } while (b != sv.camera_ring_index);
    }
    if (n >= 2) vec3_scale(motion, motion, fpu_div(1.0f, int_to_float(n)));
    if (lw(OV(0x0015f5c4)) == 2) {
        snd_set_master_volume(1, 0);
        snd_set_master_volume(0, sv.group_volume[0] / 2);
        snd_set_master_volume(3, sv.group_volume[3] / 2);
    } else {
        int32_t v = sv.group_volume[1];
        if (under != 0) v = v * 3 / 5;
        snd_set_master_volume(1, v);
        snd_set_master_volume(0, sv.group_volume[0]);
        snd_set_master_volume(3, sv.group_volume[3]);
    }
    snd_set_master_volume(2, sv.group_volume[2]);
    snd_set_master_volume(4, sv.group_volume[4]);
    snd_set_master_volume(5, sv.group_volume[5]);
    uint32_t todo[30] = {};
    int32_t vol[30] = {};
    float dop[30] = {};
    // (host, a local split screen: each sound's listener, the nearest; `ear` 0 and `ears` 0: the camera, as the original)
    SoundListener ear_of[kSoundListenersMax];
    const int ears = g_sound_listeners_hook != nullptr ? g_sound_listeners_hook(ear_of, kSoundListenersMax) : 0;
    // (host, network play: this machine's own listener, what it hears; -1 the session's own, as the original)
    const int own = sound_own_listener(ear_of, ears);
    snd_own_feed(own >= 0);
    if (own >= 0) {  // (testing: how much this machine's own hearing changed, every 30 s)
        static unsigned frames = 0;
        if (++frames % 1800 == 0) {
            unsigned long long used = 0, lost = 0;
            snd989_host_own_counts(used, lost);
            std::fprintf(stderr, "[sound] own listener %d of %d: commands heard from it %llu, queues out of step %llu\n", own, ears, used, lost);
        }
    }
    int32_t fsim[30] = {};
    Vec4 ear_motion[kSoundListenersMax] = {}, ear_point[kSoundListenersMax] = {};
    for (int k = 1; k < ears; ++k) {
        ear_motion[k] = listener_motion(k, ear_of[k].pos);
        if (lw(OV(0x0015f5a8)) == 0) sound_listener_point_from(ear_point[k], ear_of[k].pos);
    }
    int ear[30] = {};
    const int32_t mode = lw(OV(0x0015f5c4));
    for (uint32_t i = 0; i < 30; ++i) {
        const SoundSlotView& e = sv.slots[i];
        if (e.state != 7) {
            const uint32_t h = e.handle;
            if (h == 0 || h == 0xffffffffu) continue;
        }
        const uint32_t m = e.moby;
        bool dead = false;
        if (m != 0 && (lbu(m + 0x20) == 0xfe || lbu(m + 0x20) == 0xfd)) dead = true;
        if (dead) e.moby = 0;
        const uint32_t st = e.state;
        if (st == 4 || (st != 6 && dead && lbu(e.def + 0x18) != 0)) {
            todo[i] = 0x20;
            continue;
        }
        if (!(mode == 0 || mode == 2 || mode == 6) && st != 7) {
            todo[i] = 0x10;
            continue;
        }
        Vec4 d = Vec4{};
        const uint32_t mo = e.moby;
        if (mo != 0 && (e.flags & 8) == 0) {
            if ((e.flags & 0x40) != 0) {
                Vec4 p = Vec4{};
                mat3_transform(p, e.offset.ref(), M(mo + 0xc0));
                vec3_add(p, p, V(mo + 0x10));
                vec3_sub(d, p, e.pos.ref());
                e.pos = p;
            } else {
                e.pos.z = e.pos.z - 1.0f;
                vec3_sub(d, V(mo + 0x10), e.pos.ref());
                e.pos = V(e.moby + 0x10);
                e.pos.z = e.pos.z + 1.0f;
            }
        }
        if (ears >= 2) {
            float near = 0.0f;
            ear[i] = std::max(sound_nearest_listener(e.pos.ref(), &near), 0);
        }
        vec3_sub(d, d, ear[i] != 0 ? ear_motion[ear[i]] : motion);
        Vec4 to = Vec4{};
        vec3_sub(to, ear[i] != 0 ? ear_of[ear[i]].pos : camera_view().position.ref(), e.pos.ref());
        vec3_set_length(to, to, 1.0f);
        dop[i] = vec3_dot(to, d);
        int32_t f;
        if ((e.flags & 0x10) == 0) {
            f = sub_0028c9a0(e.ee_addr(), e.ee_addr() + offsetof(SoundSlot, pos));
            fsim[i] = f;
            const int32_t v = f * e.volume;
            vol[i] = (v < 0 ? v + 0x3ff : v) >> 10;
            if ((lbu(e.def + 0x19) & 2) == 0) todo[i] |= 8;
        } else {
            f = 0x400;
            vol[i] = e.volume;
        }
        const SoundListener* const own = ear[i] != 0 ? &ear_of[ear[i]] : nullptr;
        if ((own != nullptr ? own->under : under) != 0 && (lbu(e.def + 0x19) & 4) == 0 && (own != nullptr ? own->surface : surface) < e.pos.z)
            vol[i] /= 2;
        todo[i] |= 1;
        if (f < 0x20 && vol[i] < 0x20 && (e.flags & 4) != 0) {
            todo[i] = 0x20;
            continue;
        }
        if ((e.flags & 1) == 0) {
            const uint32_t t = todo[i];
            todo[i] = t | 2;
            if ((e.flags & 0x20) == 0) todo[i] = t | 6;
        }
    }
    for (uint32_t i = 0; i < 30; ++i) {
        if ((todo[i] & 8) == 0) continue;
        const SoundSlotView& e = sv.slots[i];
        int32_t blocked;
        if (e.state == 7) {
            if (!(mode == 0 || mode == 2) || lw(OV(0x0015f5a8)) != 0) continue;
            if (lwu(OV(0x0015f5cc)) != lwu(0x0013f2e8)) {
                for (uint32_t k = 0; k < 6; ++k) sound_listener_point(0x0013f2f0 + k * 0x10);
                sw(0x0013f2e8, lwu(OV(0x0015f5cc)));
            }
            blocked = 0;
            for (uint32_t k = 0, j = 0; j < 0x24; ++k, j += 6) {
                uint32_t o;
                if (ear[i] != 0) {  // (host: another listener's own line)
                    Vec4 from = Vec4{};
                    sound_listener_point_from(from, ear_of[ear[i]].pos);
                    o = sound_line_blocked_from(e.ee_addr(), from, ear_of[ear[i]].pos);
                } else {
                    o = sound_line_blocked_v(e.ee_addr(), V(0x0013f2f0 + k * 0x10));
                }
                e.blocked[j] = o;
                for (uint32_t c = 1; c < 6; ++c) e.blocked[j + c] = e.blocked[j];
                if (e.blocked[j] != 0) blocked += 6;
            }
            if (blocked >= 0x24) {
                vol[i] = 0;
                continue;
            }
            if (blocked < 0x13) continue;
        } else {
            if ((mode == 0 || mode == 2) && lw(OV(0x0015f5a8)) == 0) {
                const uint32_t k = (e.ring_index + 1) % 0x24;
                e.ring_index = k;
                const uint32_t fc = lwu(OV(0x0015f5cc));
                uint32_t now = (i ^ fc) & 1;
                if ((e.flags & 4) == 0) now = ((fc ^ i) & 3) == 0 ? 1 : 0;
                if (now != 0) {
                    e.blocked[e.ring_index] = ear[i] != 0 ? sound_line_blocked_from(e.ee_addr(), ear_point[ear[i]], ear_of[ear[i]].pos)
                                                          : sound_line_blocked_v(e.ee_addr(), listener);
                } else {
                    e.blocked[k] = e.blocked[(k + 0x23) % 0x24];
                }
            }
            blocked = e.blocked.sum(0x24);
            if (blocked >= 0x24) {
                vol[i] = 0;
                continue;
            }
            if (blocked < 0x13) continue;
        }
        vol[i] = (0x24 - blocked) * vol[i] / 0x12;
    }
    Mat4 view = Mat4{};
    mat3_transpose(view, camera_view().rows.ref());
    Mat4 ear_view[kSoundListenersMax] = {};
    for (int k = 1; k < ears; ++k) mat3_transpose(ear_view[k], ear_of[k].rows);
    const bool surround = advanced_audio_channels() > 2;  // (host: the places below, 5.1 / 7.1 only)
    for (uint32_t i = 0; i < 30; ++i) {
        const uint32_t t = todo[i];
        if (t == 0) continue;
        const SoundSlotView& e = sv.slots[i];
        const uint32_t h = e.handle;
        e.handle = 0xffffffffu;
        if ((t & 0x20) != 0) {
            if (e.state == 7) {
                e.state = 0;
                e.moby = 0;
                e.emitter = 0;
            } else {
                snd_stop_sound(h);
                e.state = 6;
                snd_sound_is_playing(h, OVF(0x0028e150), e.ee_addr());
            }
            continue;
        }
        if ((t & 0x10) != 0) {
            snd_sound_is_playing(h, OVF(0x0028e150), e.ee_addr());
            continue;
        }
        const int32_t pb = e.pitch_bend;
        uint32_t flags = pb != 0 ? 0x11 : 1;
        int32_t pan = 0, pm = 0;
        if ((t & 2) != 0) {
            pan = ear[i] != 0 ? sound_pan_from(e.ee_addr() + offsetof(SoundSlot, pos), ear_view[ear[i]], ear_of[ear[i]].pos)
                              : sound_pan(e.ee_addr(), e.ee_addr() + offsetof(SoundSlot, pos), view);
            flags |= 6;
        }
        if ((todo[i] & 4) != 0) {
            flags |= 8;
            pm = snd_pitch_from_cents(float_to_int(dop[i] * 300.0f));
        }
        if ((ear[i] != 0 ? ear_of[ear[i]].under : under) != 0 && (lbu(e.def + 0x19) & 8) == 0) {
            flags |= 8;
            pm -= 0x5f4;
        }
        // Host (5.1 / 7.1): the places the game's pan does not give, outside the commands (the stereo mix keeps pan 0;
        // sound_pan only reads; runtime/iop/snd989_iop.h):
        // - a world sound played without a pan (flags bit 0) but attenuated by its distance (0x10 clear), not on the
        //   hero (Kalebo III's class 471, Rilgar's 855, Kerwan's 574, Quartu / Drek's fleet 655): placed by its direction;
        // - an ambience bed (a level emitter's type 4 / 5, flags 0x15: its slot moved to the camera each frame): diffuse.
        // The menus' and HUD's sounds and the help jingle (0x11), Ratchet's own and Giant Clank's (0x31) stay on the front.
        int place = 0, place_pan = 0;
        if (surround && (t & 2) == 0) {
            const uint32_t f = e.flags, mob = e.moby;
            const bool hero = mob != 0 && (mob == hero_view().moby || mob == hero_view().slots[0].moby || mob == hero_view().rider_moby);
            if ((f & 0x11) == 1 && !hero) {
                place = 1;
                place_pan = ear[i] != 0 ? sound_pan_from(e.ee_addr() + offsetof(SoundSlot, pos), ear_view[ear[i]], ear_of[ear[i]].pos)
                                        : sound_pan(e.ee_addr(), e.ee_addr() + offsetof(SoundSlot, pos), view);
            } else if (f == 0x15 && e.emitter != 0) {
                place = 2;
            }
        }
        if (own >= 0) own_next(e, t, ear[i], own, ear_of, own == 0 ? view : ear_view[own], vol[i], fsim[i]);
        if (e.state == 7) {
            e.state = 1;
            const uint32_t def = e.def;
            if (place != 0) snd989_host_place_next(place, place_pan);
            snd_play_sound(lwu(def + 0x1c), static_cast<uint32_t>(static_cast<int32_t>(lh(def + 0x1a))), vol[i], pan, pm, pb, OVF(0x0028e108), e.ee_addr());
        } else {
            snd_set_sound(h, flags, vol[i], pan, pm, pb, OVF(0x0028e150), e.ee_addr());
            if (place != 0) snd989_host_place(h, place, place_pan);
        }
    }
    music_streams_frame();
    snd_release();
    snd_flush();
    snd_hold();
    sv.occlusion_ignore = 0;
    return 0;
}

// The level's sound `idx` (table 0x15f5f4, 0x20 bytes each; none past its count 0x15f574) started
// with `flags` on `moby`: its slot keeps the index (+0xe) and the moby (+0x18); the slot or -1.
// orig: 0x0028dd40
int32_t sound_play_indexed(int32_t idx, uint32_t flags, uint32_t moby) {
    if (!(idx < lw(OV(0x0015f574)))) return -1;
    const int32_t s = sound_start(lwu(OV(0x0015f5f4)) + static_cast<uint32_t>(idx) * 0x20, flags, moby, 0, 0x400);
    if (!(s < 0)) {
        const SoundSlotView& e = sound_view().slots[s];
        e.index = static_cast<uint32_t>(idx);
        e.moby = moby;
    }
    return s;
}

// A level sound (the level's sound list 0x15f5f4, count 0x15f5f0) played at an emitter's
// position (+0x40); the slot remembers the sound and the emitter. -1 when none.
// orig: 0x0028ddd8
int32_t level_sound_play(int32_t idx, uint32_t flags, uint32_t emitter, int32_t volume) {
    if (on_umbris()) return sound_play_indexed(idx, flags, emitter);  // (level 7's own build, L7:0x002b4a00, is Veldin's sound_play_indexed 0x28dd40: the same code)
    if (on_blarg()) return level_sound_play_l6(idx, flags, emitter);  // (level 6's own build, L6:0x0029aec0: no volume, the level's base)
    if (!(idx < lw(OV(0x0015f5f0)))) return -1;
    const int32_t ch = sound_start(lwu(OV(0x0015f5f4)) + static_cast<uint32_t>(idx) * 0x20, flags, 0, emitter + 0x40, volume);
    if (ch > -1) {
        const SoundSlotView& e = sound_view().slots[ch];
        e.index = static_cast<uint32_t>(idx);
        e.emitter = emitter;
    }
    return ch;
}

// the emitter's next start: `lo` + rand(hi - lo) seconds (params +4 / +8) into its timer +0xc
// orig: (helper) repeated in 0x002ed950 / 0x002edad8
void emitter_rearm(uint32_t prm) {
    if (lw(prm + 8) <= 0) return;
    const int32_t r = rand_mod(lw(prm + 8) - lw(prm + 4));
    const int32_t t = frame_scale_i(lw(prm + 4) + r);
    sw(prm + 0xc, static_cast<uint32_t>(static_cast<int32_t>(static_cast<float>(t) * 60.0f)));
}
// whether the emitter's sound still plays in its slot (params +0x10)
// orig: (helper) repeated in 0x002ed950 / 0x002edad8
bool emitter_playing(uint32_t em, uint32_t prm) {
    const SoundSlotView& e = sound_view().slots[lwu(prm + 0x10)];
    return e.emitter == em && e.state != 0;
}

// A sphere sound emitter (params +8: sound +0, interval +4..+8, timer +0xc, slot +0x10): within
// its radius +0xc of the camera its sound starts when the timer allows; leaving it (1 unit
// past) stops it.
// orig: 0x002ed950
void emitter_sphere_update(uint32_t em) {
    const uint32_t prm = lvd::emitter_u32(em + 8);
    if (lw(prm) < 0) return;
    float d = vec3_distance(camera_view().position.ref(), lvd::emitter_row(em + 0x40));
    (void)sound_nearest_listener(lvd::emitter_row(em + 0x40), &d);  // (host: a split screen's nearest player)
    const float r = lvd::emitter_f32(em + 0xc);
    if (d < r) {
        const uint32_t flags = lbu(lwu(OV(0x0015f5f4)) + lwu(prm) * 0x20 + 0x18) != 0 ? 4u : 0u;
        if (emitter_playing(em, prm)) return;
        int32_t& timer = *static_cast<int32_t*>(ee_ram_ptr(prm + 0xc));
        if (timer_tick_i32(timer) == 0) return;
        sw(prm + 0x10, static_cast<uint32_t>(level_sound_play(lw(prm), flags, em, 0x400)));
        emitter_rearm(prm);
        return;
    }
    if (!(r + 1.0f < d)) return;
    const int32_t ch = lw(prm + 0x10);
    if (ch != -1 && emitter_playing(em, prm)) sub_0028d918(ch);
    sw(prm + 0x10, 0xffffffffu);
}

// A box sound emitter (half size +0xc, turned by +0x10, its inverse +0x50, at +0x40): with the
// camera inside (1 unit of slack) its sound starts at a random point of the box.
// orig: 0x002edad8
void emitter_box_update(uint32_t em) {
    const uint32_t prm = lvd::emitter_u32(em + 8);
    Vec4 d = Vec4{};
    const float h = lvd::emitter_f32(em + 0xc);
    const Vec4 ext = Vec4{h, h, h, 0.0f};
    Vec4 a = Vec4{}, b = Vec4{};
    const auto inside = [&](const Vec4& cam) {
        vec3_sub(d, cam, lvd::emitter_row(em + 0x40));
        d.w = 0.0f;
        mat3_transform(a, d, lvd::emitter_mat(em + 0x50));
        mat3_transform(b, ext, lvd::emitter_mat(em + 0x50));
        return abs_f(a.x) <= abs_f(b.x) + 1.0f && abs_f(a.y) <= abs_f(b.y) + 1.0f && abs_f(a.z) <= abs_f(b.z) + 1.0f;
    };
    bool in = inside(camera_view().position.ref());
    if (!in && g_sound_listeners_hook != nullptr) {  // (host: any of a split screen's players)
        SoundListener l[kSoundListenersMax];
        const int n = g_sound_listeners_hook(l, kSoundListenersMax);
        for (int k = 0; k < n && !in; ++k) in = inside(l[k].pos);
    }
    if (!in) return;
    if (emitter_playing(em, prm)) return;
    int32_t& timer = *static_cast<int32_t*>(ee_ram_ptr(prm + 0xc));
    if (timer_tick_i32(timer) == 0) {
        sw(prm + 0x10, 0xffffffffu);
        return;
    }
    const int32_t ch = level_sound_play(lw(prm), 0, em, 0x400);
    sw(prm + 0x10, static_cast<uint32_t>(ch));
    if (ch != -1) {
        Vec4 p = Vec4{};
        p.x = rand_range_f(-1.0f, 1.0f);
        p.y = rand_range_f(-1.0f, 1.0f);
        p.z = rand_range_f(-1.0f, 1.0f);
        mat3_transform(p, p, lvd::emitter_mat(em + 0x10));
        vec3_add(p, p, lvd::emitter_row(em + 0x40));
        sound_view().slots[lw(prm + 0x10)].pos = p;
    }
    emitter_rearm(prm);
}

// The level's sound emitters (0x13f2e4, 0x13f2e0 of them, 0x90 each): their update functions
// (+4: 0x2ed950 sphere, 0x2edad8 box).
// orig: 0x0028dfc8
void sound_emitters_update() {
    for (int32_t i = 0; i < lw(0x0013f2e0); ++i) {
        const uint32_t em = lwu(0x0013f2e4) + static_cast<uint32_t>(i) * 0x90;
        const uint32_t fn = lvd::emitter_u32(em + 4);
        if (fn == 0) continue;
        if (fn == OVF(0x002ed950)) emitter_sphere_update(em);
        else if (fn == OVF(0x002edad8)) emitter_box_update(em);
        else if (on_eudora() && fn == L4_ADDR(0x002f1988)) emitter_music_box_update(em);  // Eudora's own emitter type 6 (a box that starts the music)
        else if (on_aridia() && fn == L2_ADDR(0x002fc6f0)) emitter_reverb_box_update(em);  // (Aridia's own emitter types 3 / 6)
        else if (on_aridia() && fn == L2_ADDR(0x002fc850)) emitter_music_box_update(em);
        else if (on_batalia() && batalia_sound_emitter_call(fn, em)) {}  // (level 8's own emitter types 1 / 3 / 4 / 6)
        else if (on_umbris() && umbris_sound_emitter_call(fn, em)) {}  // (level 7's own emitter types 3 / 6)
        else if (on_level(ORXON) && orxon_sound_emitter_call(fn, em)) {}  // (level 10's own emitter type 3)
        else if (on_pokitaru() && pokitaru_sound_emitter_call(fn, em)) {}  // (level 11's own emitter types 1 / 5)
        else if (on_hoven() && hoven_sound_emitter_call(fn, em)) {}  // (level 12's own emitter types 1 / 3 / 5 / 6)
        else if (on_level(GEMLIK) && gemlik_sound_emitter_call(fn, em)) {}  // (level 13's own emitter type 1)
        else if (on_oltanis() && oltanis_sound_emitter_call(fn, em)) {}  // (level 14's own emitter types 1 / 3 / 4 / 6)
        else if (on_level(QUARTU) && quartu_sound_emitter_call(fn, em)) {}  // (level 15's own emitter types 3 / 5)
        else if (on_level(KALEBO) && kalebo_sound_emitter_call(fn, em)) {}  // (level 16's own emitter types 1 / 3 / 6)
        else if (on_veldin_orbit() && veldin_orbit_sound_emitter_call(fn, em)) {}  // (level 17's own emitter type 5)
        else if (on_veldin_finale() && veldin_finale_sound_emitter_call(fn, em)) {}  // (level 18's own emitter types 3 / 5 / 6)
        else if (on_gaspar() && gaspar_sound_emitter_call(fn, em)) {}  // (level 9's own emitter types 1 / 3)
        else if (on_level(RILGAR) && rilgar_sound_emitter_call(fn, em)) {}  // (Rilgar's own emitter types 1 / 3 / 5 / 6)
        else if (on_kerwan() && kerwan_sound_emitter_call(fn, em)) {}  // (Kerwan's own emitter types)
        else if (!level_sound_emitter_call(fn, em)) TODO_PORT(fn, "sound emitter update")(em);  // (a level's own emitter)
    }
}

// The music / dialog streams' state 0x1516d0.. reset and 989snd's stream system started (4
// streams, 0xf000 bytes), its callback registered.
// orig: 0x00264b68
void stream_system_init() {
    const uint32_t s = 0x001516d0;
    sb(s + 0x22, 0xff);
    sb(s + 0x30, 0x20);
    sw(s, 0);
    sb(s + 0x31, 0);
    sb(s + 0x32, 0);
    sb(s + 0x33, 0);
    sw(s + 0x34, 0);
    sh(s + 0x3e, 0);
    sw(s + 0x50, 0);
    sh(s + 0x5a, 0);
    sw(s + 0x6c, 0);
    sh(s + 0x76, 0);
    sw(s + 0x1c, 0xffffffffu);
    snd_stream_init(4, 0xf000, 0, 1);
    while (snd_flush() != 0) {
    }
    sub_00264bf8();
}

// The game's sound start (its main's): the listener's positions and the slots cleared, 989snd
// up (mono 0x15ede8, its settings), the streams, the group volumes from the options' sound
// 0x15edf0 (0, 2: 8/10; 3, 4: 7/10; 5: all) and music 0x15edec (1).
// orig: 0x0028ca88
void sound_system_init() {
    const SoundView sv = sound_view();
    for (uint32_t k = 0; k < 4; ++k) sv.camera_ring[k] = Vec4{};
    sv.camera_ring_index = 0;
    sv.bank_busy = 0;
    for (int32_t i = 0; i < kSoundSlots; ++i) {
        sv.slots[i].handle = 0;
        sv.slots[i].state = 0;
    }
    snd_init();
    snd_cmd_0b(lw(0x0015ede8) == 0 ? 1u : 0u);
    snd_cmd_0d(0, 1);
    snd_cmd_51(2, 4);
    snd_cmd_4e(1, 0x18, 0x2f);
    snd_cmd_4e(2, 0x18, 0x2f);
    snd_cmd_4e(4, 0x18, 0x2f);
    const int32_t sfx = lw(0x0015edf0);
    sv.group_volume[1] = lwu(0x0015edec);
    sv.group_volume[0] = static_cast<uint32_t>(sfx * 8 / 10);
    sv.group_volume[2] = static_cast<uint32_t>(sfx * 8 / 10);
    sv.group_volume[3] = static_cast<uint32_t>(sfx * 7 / 10);
    sv.group_volume[4] = static_cast<uint32_t>(sfx * 7 / 10);
    sv.group_volume[5] = static_cast<uint32_t>(sfx);
    stream_system_init();
    snd_set_master_volume(0, sv.group_volume[0]);
    snd_set_master_volume(1, sv.group_volume[1]);
    snd_set_master_volume(2, sv.group_volume[2]);
    snd_set_master_volume(3, sv.group_volume[3]);
    snd_set_master_volume(4, sv.group_volume[4]);
    snd_set_master_volume(5, sv.group_volume[5]);
}

// Every sound stopped (the level restarts): the batch sent, 989snd's sounds stopped and waited
// for, the listener's positions and every slot cleared.
// orig: 0x0028e048
void sound_stop_all() {
    snd_release();
    snd_flush();
    snd_cmd_18();
    while (snd_flush() != 0) {
    }
    const SoundView sv = sound_view();
    for (uint32_t k = 0; k < 4; ++k) sv.camera_ring[k] = Vec4{};
    sv.camera_ring_index = 0;
    for (int32_t i = 0; i < kSoundSlots; ++i) {
        sv.slots[i].handle = 0;
        sv.slots[i].state = 0;
    }
}

// orig: (none) — the EE callbacks 989snd's replies go to, by address
void sound_callbacks_register() {
    snd_register_callback(0x0022dd78, snd_reply_store);
    snd_register_callback(0x0028e0f0, snd_reply_store);  // the same code in the overlay
    snd_register_callback(0x0028e108, snd_play_reply);
    snd_register_callback(0x0028e150, snd_set_reply);
    music_streams_callbacks_register();
}

}  // namespace rac1
