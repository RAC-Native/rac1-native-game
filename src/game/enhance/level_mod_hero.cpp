// See level_mod_hero.h. Not a port: the generic build's lava and deadly liquid (hero_surface_update, 0x0020b960) on Kalebo III's
// hero code, with the states that code has.
#include <game/hero/hero.h>
#include <game/enhance/level_mod_hero.h>

#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <host/level_slots.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace rac1 {

namespace {

// the hero's feet within 1 of the height h (0.25 above them) and below it, coming down (hero_update.cpp's sinking_into)
bool sinking_into(float h) {
    if (!(std::fabs(h - (hero_view().pos.z + 0.25f)) < 1.0f)) return false;
    return 0.0f < h - hero_view().pos.z;
}

int g_hops = 0;              // the hops in a row (the generic 0x68's +0x1660): within 3 seconds of the one before
uint32_t g_frames = 0, g_hop_at = 0;  // (this function's calls: one a frame of play)
bool g_lost = false;         // lost: until the respawn (+0x20b1 cleared)

bool trace() {
    static const bool t = std::getenv("RAC1_LEVEL_TRACE") != nullptr;
    return t;
}

// the hop out (the generic build's 0x69 / 0x3c, here the standing jump 7), or lost after three hops within 3 seconds (the generic
// lava's two bounces out of 0x68, then lost) or with no health
bool hop_or_lost(uint32_t hop) {
    if (g_hops > 0 && g_frames - g_hop_at < 20) return false;  // (the hop under way: its rise starts after its first frames)
    if (g_frames - g_hop_at > 180) g_hops = 0;  // (out of it for a while: a new run)
    if (hero_view().health > 0 && g_hops < 3) {
        ++g_hops;
        g_hop_at = g_frames;
        hero_mode3_exit();
        hero_set_state(7, 1);  // (the standing jump: Kalebo's 0x69 / 0x3c leave him held in place without the generic 0x68 before them)
        if (trace()) std::printf("[levels] Kalebo III's hero: surface %s, a hop out (%d in a row)\n", hop == 0x69 ? "lava" : "deadly liquid", g_hops);
        return true;
    }
    g_hops = 0;
    g_lost = true;
    if (trace()) std::printf("[levels] Kalebo III's hero: lost in the %s\n", hop == 0x69 ? "lava" : "deadly liquid");
    hero_lost();
    return false;
}
}  // namespace

// orig: (none) — enhancement (level_mod_hero.h)
bool level_mod_kalebo_surface(int32_t kind) {
    if (!level_slots_on() || level_slot_current() < 0) return false;  // (the original's Kalebo III: as ported)
    ++g_frames;
    if (g_lost) {
        if (hero_view().respawn != 0) return false;  // (the respawn under way)
        g_lost = false;
    }
    if (kind == 3) hero_view().lava = 1;
    if (kind == 1) hero_view().byte_12e5 = 1;
    if (hero_view().byte_12e5 != 0 && hero_view().word_300 != 0 && !(hero_view().state == 0x3c && hero_view().half_41e == 0)) return hop_or_lost(0x3c);  // deadly liquid
    if (hero_view().lava != 0 && sinking_into(hero_view().float_2f4) && hero_view().vel.z < 0.0f) return hop_or_lost(0x69);  // lava (coming down into it)
    return false;
}

// orig: (none) — enhancement (level_mod_hero.h)
bool level_mod_kalebo_lava_ground() {
    if (!level_slots_on() || level_slot_current() < 0) return false;
    return hero_view().half_12e0 == 3;
}

}  // namespace rac1
