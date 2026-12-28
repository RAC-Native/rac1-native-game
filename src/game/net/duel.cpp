// src/game/net/duel.cpp - the duel (duel.h) on the game: which hits count, how they hurt, who is down.
#include "duel.h"
#include "players.h"
#include "race.h"
#include "wire_le.h"

#include <game/enhance/session_fix.h>
#include <game/hero/hero.h>
#include <game/ovl/arrival.h>
#include <game/ovl/hit_hook.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace rac1::mp::duel {
Rules rules;
namespace {
constexpr uint32_t kPlayerHits = 0x01b30000u;  // (a hit record's kinds: the player's attacks, sdk/rac1_mod.h RAC1_HIT_PLAYER)
constexpr uint32_t kHurtsHero = 1u;            // (... what already hurts a hero: the original's business, but for the Blaster's shot)
constexpr int kBlasterShot = 0x131;            // (its record has that kind too, and as the original reads it takes no nanotech)
constexpr size_t kMostShots = 32;

struct Shot {
    uint32_t moby, cls, player, seen;
};
std::vector<Shot> shots;                 // the shots in flight and whose they are
int updating = 0;                        // the class of the moby whose update runs (route)
uint32_t tick = 0;                       // the duel's own count (the shots' `seen`)
uint32_t level = 0;                      // the level it is fought on
uint32_t fallen = 0;                     // the players lost since the last tick (bits)
uint32_t settle = 0;                     // ticks left for the players to be placed again, the level just restarted
std::array<uint32_t, kMax> hurt{};       // damage waiting for player i + 1
std::array<uint32_t, kMax> hurt_by{};    // ... and who dealt it
std::array<uint32_t, kMax> answering{};  // Select + a button held since before the question: not an answer

// the weapons' mobys that leave the hand: the Blaster's shot, the Devastator's rocket, the Bomb Glove's bomb, the Mine Glove's
// mine, the Drone Device's drones, the Glove of Doom's agents (the hand's own mobys and the Visibomb are routed already)
bool shot_class(int cls) { return cls == kBlasterShot || cls == 0x99 || cls == 0x79 || cls == 0x4a || cls == 479 || cls == 0xe6; }

// testing: RAC1_MULTIHERO_DUEL_TRIALS=<by>:<item>:<how>@<distance>[/<health>[/<side>]][,...], on every machine alike. Once the fight is on, one trial
// after the other, kTrial ticks each, none begun while a player is down: both heroes put face to face at that distance where
// player 1 stood (the one hit <side> to the left), with that health (8), the item in
// player <by>'s hand, his buttons pressed as <how> says (s: Square; o: Circle, pressed again and again; h: Circle held; j: Cross
// then Square, the blow from above; n: nothing). A "[duel] trial" line each: the nanotech each player lost, the hits that counted
struct Trial {
    int by = 0, item = 0;
    char how = 0;
    float distance = 0.0f;
    int health = 8;
    float side = 0.0f;
};
constexpr uint32_t kTrial = 360, kTrialFire = 80;
std::vector<Trial> trials;
size_t trial_now = 0;
uint32_t trial_tick = 0;
std::array<int, kMax> trial_health{}, trial_lost{}, trial_hits{};
Vec4 trial_at, trial_rot;

bool trial_on() { return rules.fighting() && trial_now < trials.size(); }
void trial_place(const Trial& t) {
    const uint32_t f = ee_stack_alloc(0x20);
    for (int n = 1; n <= 2; ++n)
        players_run_as(n, [&] {
            const float yaw = trial_rot.z, away = n == t.by ? 0.0f : t.distance;
            const float aside = n == t.by ? 0.0f : t.side;
            const Vec4 at{trial_at.x + std::cos(yaw) * away - std::sin(yaw) * aside, trial_at.y + std::sin(yaw) * away + std::cos(yaw) * aside, trial_at.z + 0.1f, 1.0f};
            const float turned = n == t.by ? yaw : yaw > 0.0f ? yaw - 3.14159265f : yaw + 3.14159265f;
            const float words[8] = {at.x, at.y, at.z, at.w, 0.0f, 0.0f, turned, 0.0f};
            for (uint32_t k = 0; k < 8; ++k) swc1(f + 4 * k, words[k]);
            hero_place(f, f + 0x10, 0, 1);
            hero_view().health = trial_health[n - 1] = t.health;
            if (n == t.by) {
                const uint32_t slot = lwu(OV(0x00179ac0) + uint32_t(t.item) * 0x4c + 8);
                if (slot < 7) hero_view().slot_requests[slot] = t.item;
            }
        });
    ee_stack_free(0x20);
}
bool trials_read() {
    static const bool read = [] {
        const char* p = std::getenv("RAC1_MULTIHERO_DUEL_TRIALS");
        while (p != nullptr) {
            Trial t;
            if (std::sscanf(p, "%d:%i:%c@%f/%d/%f", &t.by, &t.item, &t.how, &t.distance, &t.health, &t.side) < 4 || t.by < 1 || t.by > 2) break;
            trials.push_back(t);
            p = std::strchr(p, ',');
            if (p != nullptr) ++p;
        }
        return true;
    }();
    return read && !trials.empty();
}
// (where the trials are, for a machine that joins: words after the duel's own, only with trials on)
constexpr size_t kTrialWords = 6 + 3 * kMax;
std::array<uint32_t, kTrialWords> trials_save() {
    std::array<uint32_t, kTrialWords> w{uint32_t(trial_now), trial_tick, std::bit_cast<uint32_t>(trial_at.x), std::bit_cast<uint32_t>(trial_at.y),
                                        std::bit_cast<uint32_t>(trial_at.z), std::bit_cast<uint32_t>(trial_rot.z)};
    size_t i = 6;
    for (const auto* a : {&trial_health, &trial_lost, &trial_hits})
        for (int v : *a) w[i++] = uint32_t(v);
    return w;
}
void trials_install(const std::array<uint32_t, kTrialWords>& w) {
    trial_now = w[0], trial_tick = w[1];
    trial_at = {std::bit_cast<float>(w[2]), std::bit_cast<float>(w[3]), std::bit_cast<float>(w[4]), 1.0f};
    trial_rot = {0.0f, 0.0f, std::bit_cast<float>(w[5]), 0.0f};
    size_t i = 6;
    for (auto* a : {&trial_health, &trial_lost, &trial_hits})
        for (int& v : *a) v = int(w[i++]);
}
void trial_step() {
    if (!trials_read() || !trial_on() || !players_placed(2)) return;
    const Trial& t = trials[trial_now];
    if (trial_tick == 0 && rules.down != 0) return;
    if (trial_now == 0 && trial_tick == 0)
        players_run_as(1, [] {
            const auto h = hero_view();
            trial_at = {h.pos.x, h.pos.y, h.pos.z, 1.0f};
            trial_rot = {0.0f, 0.0f, h.rot.z, 0.0f};
            // (RAC1_MULTIHERO_DUEL_AT=<x>,<y>,<z>,<yaw>: there instead, where enemies may have pushed player 1 to an edge)
            const char* at = std::getenv("RAC1_MULTIHERO_DUEL_AT");
            float x, y, z, yaw;
            if (at != nullptr && std::sscanf(at, "%f,%f,%f,%f", &x, &y, &z, &yaw) == 4) trial_at = {x, y, z, 1.0f}, trial_rot.z = yaw;
        });
    if (trial_tick == 0 || trial_tick == kTrialFire - 20) trial_place(t);
    for (int n = 1; n <= 2; ++n)
        players_run_as(n, [&] {
            const int now = hero_view().health;
            trial_lost[n - 1] += std::max(0, trial_health[n - 1] - now);
            trial_health[n - 1] = now;
        });
    if (++trial_tick < kTrial) return;
    int hand = -1;
    players_run_as(t.by, [&] { hand = hero_view().slots[0].item; });
    std::printf("[duel] trial by=%d item=%d how=%c distance=%.1f: lost %d %d, hits on %d %d, hand=%d score %u %u\n", t.by, t.item, t.how,
                t.distance, trial_lost[0], trial_lost[1], trial_hits[0], trial_hits[1], hand, rules.score[0], rules.score[1]);
    trial_lost = trial_hits = {};
    trial_tick = 0;
    ++trial_now;
}
void trial_input(int n, uint8_t* packet) {
    if (!trial_on() || n != trials[trial_now].by || trial_tick < kTrialFire) return;
    const uint32_t at = (trial_tick - kTrialFire) % 60;
    switch (trials[trial_now].how) {
        case 's': if (at < 4) packet[1] &= 0x7f; break;
        case 'o': if (at < 4) packet[1] &= 0xdf; break;
        case 'h': packet[1] &= 0xdf; break;
        case 'j': if (at < 4) packet[1] &= 0xbf; else if (at >= 12 && at < 16) packet[1] &= 0x7f; break;
        default: break;
    }
}

bool on_hit(uint32_t target, uint32_t kinds, float strength) {
    if (!rules.fighting() || !(kinds & kPlayerHits) || ((kinds & kHurtsHero) && updating != kBlasterShot)) return false;
    const int by = race::actor(), on = players_hero_in_context(target);
    if (on != 0 && trial_on())
        std::printf("[duel] trial tick %u: player %d touches player %d, kinds %08x strength %.2f\n", trial_tick, by, on, kinds, strength);
    if (on == 0 || !rules.hit(by, on)) return on != 0;
    // (one blow touches with several spheres and over several frames: the strongest counts, once)
    if (const uint32_t d = damage_of(strength); d > hurt[on - 1]) hurt[on - 1] = d, hurt_by[on - 1] = static_cast<uint32_t>(by);
    return true;
}
void hook_update() {
    g_hit_hook = rules.fighting() ? on_hit : nullptr;
    g_hit_heroes = {};
    for (int n = 2; n <= kMax && rules.fighting(); ++n)
        if (const uint32_t m = players_extra_moby(n)) g_hit_heroes.moby[g_hit_heroes.count++] = m;
}
void clear() {
    rules.stop();
    shots.clear();
    hurt = hurt_by = answering = {};
    tick = level = settle = fallen = 0;
    hook_update();
}
}  // namespace

bool known() { return session_fix(SessionFix::kDuel); }
bool on() { return rules.phase != Phase::kOff; }

bool possible() {
    if (!known()) return false;
    if (rules.phase != Phase::kOff && rules.phase != Phase::kResult) return false;
    if (race::round.organiser) return false;
    int here = 0;
    for (int n = 1; n <= kMax; ++n) here += race::available(n);
    return here >= 2;
}

void toggle(int n) {
    if (rules.fights(n) && rules.phase != Phase::kResult) {
        std::printf("[duel] ended by player %d\n", n);
        return clear();
    }
    if (!possible()) return;
    uint32_t present = 0;
    for (int i = 1; i <= kMax; ++i)
        if (race::available(i)) present |= Rules::bit(i);
    clear();
    if (rules.open(n, present)) std::printf("[duel] player %d asks, waiting=%x\n", n, rules.invite.waiting);
}

void input(int n, uint8_t* packet) {
    trial_input(n, packet);
    if (n < 1 || n > kMax || (!rules.asked(n) && !answering[n - 1])) return;
    const bool pressed = !(packet[0] & 1) && (packet[1] & 0x60) != 0x60, cross = (packet[1] & 0x20) != 0;
    if (!(packet[0] & 1)) {  // (neither the map nor a jump)
        packet[0] |= 1;
        packet[1] |= 0x60;
    }
    if (!pressed) {
        answering[n - 1] = rules.asked(n);
        return;
    }
    if (!rules.asked(n) || !answering[n - 1]) return;
    rules.answer(n, cross && race::available(n));
    std::printf("[duel] player %d accepted=%d\n", n, int(cross));
}

void advance() {
    trial_step();
    if (rules.phase == Phase::kOff) return;
    ++tick;
    level = lwu(0x0015ed84u);
    if (settle) --settle;
    std::erase_if(shots, [](const Shot& s) { return s.seen + 2 < tick; });
    uint32_t down = std::exchange(fallen, 0);
    for (int n = 1; n <= kMax; ++n) {
        if (!rules.fights(n) && !rules.asked(n)) continue;
        if (!players_placed(n)) {
            if (!settle) leave(n);
            continue;
        }
        players_run_as(n, [&] {
            if (hero_view().health <= 0 || hero_view().respawn) down |= Rules::bit(n);
        });
        if (players_down_left(n) >= 0) down |= Rules::bit(n);
    }
    const auto was = rules.phase;
    rules.advance(down);
    if (rules.phase != was) {
        std::printf("[duel] phase %u winner %u score %u %u %u %u\n", unsigned(rules.phase), rules.winner, rules.score[0], rules.score[1],
                    rules.score[2], rules.score[3]);
        if (!rules.fighting()) hurt = hurt_by = {}, shots.clear();
    }
    if (rules.phase == Phase::kOff) return clear();
    hook_update();
}

void deliver() {
    if (!rules.fighting()) return;
    for (int n = 1; n <= kMax; ++n) {
        const uint32_t damage = hurt[n - 1], by = hurt_by[n - 1];
        hurt[n - 1] = hurt_by[n - 1] = 0;
        if (!damage || !rules.fights(n) || !players_placed(n) || !players_placed(int(by))) continue;
        float from[3] = {};
        players_run_as(int(by), [&] { from[0] = hero_view().pos.x, from[1] = hero_view().pos.y; });
        players_run_as(n, [&] {
            // (as an enemy's hit, mod_code.cpp's hero_damage: the game's own hurt takes it, with its push and its grace time)
            auto h = hero_view();
            if (h.health <= 0 || h.word_1c0 != 0) return;
            const float dx = float(h.pos.x) - from[0], dy = float(h.pos.y) - from[1], len = std::sqrt(dx * dx + dy * dy);
            const Vec4 at{h.pos.x, h.pos.y, float(h.pos.z) + 0.75f, 1.0f};
            const Vec4 push = len > 1e-4f ? Vec4{dx / len * 0.2f, dy / len * 0.2f, 0.0f, 0.0f} : Vec4{0.2f, 0.0f, 0.0f, 0.0f};
            sub_00259bc8_vv(h.moby, 0, kHurtsHero, at, push, static_cast<float>(damage));
            std::printf("[duel] player %u hit player %d: %u of %d\n", by, n, damage, int(h.health));
            ++trial_hits[n - 1];
        });
    }
}

void leave(int n) {
    if (rules.phase == Phase::kOff || !Rules::valid(n)) return;
    const bool in = rules.fights(n) || rules.asked(n);  // (another player's coming and going says nothing)
    rules.leave(n);
    std::erase_if(shots, [n](const Shot& s) { return s.player == uint32_t(n); });
    hurt[n - 1] = hurt_by[n - 1] = answering[n - 1] = 0;
    if (in) std::printf("[duel] player %d left: phase %u winner %u\n", n, unsigned(rules.phase), rules.winner);
    if (rules.phase == Phase::kOff) return clear();
    hook_update();
}
void close() { clear(); }
void fell(int n) {
    if (rules.fights(n)) fallen |= Rules::bit(n);
}
void level_loaded() {
    // (everyone down together: the level starts again, and the duel goes on with its score. Another level ends it)
    if (rules.phase == Phase::kOff || level == 0 || level != lwu(0x0015ed84u)) return clear();
    shots.clear();
    hurt = hurt_by = {};
    settle = 300;
}

void replay(unsigned long long since_place) {
    static const char* test = std::getenv("RAC1_MULTIHERO_DUEL");
    if (!test || since_place != std::strtoull(test, nullptr, 10) || !possible()) return;
    toggle(1);
    for (int n = 2; n <= kMax; ++n) rules.answer(n, true);
}

int route(uint32_t m, int cls) {
    updating = cls;
    if (!rules.fighting() || !shot_class(cls)) return 0;
    for (Shot& s : shots)
        if (s.moby == m && s.cls == uint32_t(cls) && players_placed(int(s.player))) {
            s.seen = tick;
            return int(s.player);
        }
    return 0;
}
int claim(uint32_t m, int cls, int player) {
    if (rules.fighting() && shot_class(cls) && shots.size() < kMostShots) {
        if (trial_on()) std::printf("[duel] trial tick %u: shot %08x class %d state %u is player %d's\n", trial_tick, m, cls, lbu(m + 0x20), player);
        std::erase_if(shots, [m](const Shot& s) { return s.moby == m; });
        shots.push_back({m, uint32_t(cls), uint32_t(player), tick});
    }
    return player;
}

// (for a machine that joins or is given the state again: little-endian words)
std::vector<uint8_t> save() {
    std::vector<uint8_t> out;
    for (uint32_t v : {uint32_t(rules.phase), rules.invite.waiting, rules.invite.joined, rules.invite.remaining, rules.left, rules.winner,
                       rules.down, tick, uint32_t(shots.size()), level, settle, fallen})
        append_le(out, v);
    for (const auto* a : {&rules.score, &rules.hitter, &rules.credit, &hurt, &hurt_by, &answering})
        for (uint32_t v : *a) append_le(out, v);
    for (const Shot& s : shots)
        for (uint32_t v : {s.moby, s.cls, s.player, s.seen}) append_le(out, v);
    if (trials_read())
        for (uint32_t v : trials_save()) append_le(out, v);
    return out;
}
bool read(const std::vector<uint8_t>& b, bool install) {
    constexpr size_t kFixed = 12 + 6 * kMax;
    if (b.size() < kFixed * 4 || b.size() % 4) return false;
    size_t i = 0;
    auto word = [&] { return get_le<uint32_t>(b.data() + 4 * i++); };
    Rules r;
    const uint32_t phase = word();
    if (phase > uint32_t(Phase::kResult)) return false;
    r.phase = Phase(phase);
    r.invite.waiting = word();
    r.invite.joined = word();
    r.invite.remaining = word();
    r.left = word();
    r.winner = word();
    r.down = word();
    const uint32_t at = word(), count = word(), on = word(), wait = word(), lost = word();
    if (((r.invite.waiting | r.invite.joined | r.down | lost) >> kMax) || (r.invite.waiting & r.invite.joined) || r.invite.remaining > kAnswer ||
        r.left > kLength || r.winner > kMax || count > kMostShots || b.size() != (kFixed + 4 * count + (trials_read() ? kTrialWords : 0)) * 4)
        return false;
    if (phase >= uint32_t(Phase::kReady) && r.left == 0) return false;
    std::array<uint32_t, kMax> h{}, by{}, held{};
    for (auto* a : {&r.score, &r.hitter, &r.credit, &h, &by, &held})
        for (uint32_t& v : *a) v = word();
    for (int k = 0; k < kMax; ++k)
        if (r.hitter[k] > kMax || r.credit[k] > kCredit || h[k] > 2 || by[k] > kMax || (r.credit[k] && !r.hitter[k]) || (h[k] && !by[k])) return false;
    std::vector<Shot> list(count);
    for (Shot& s : list) {
        s.moby = word(), s.cls = word(), s.player = word(), s.seen = word();
        if (!shot_class(int(s.cls)) || s.player < 1 || s.player > kMax) return false;
    }
    if (!install) return true;
    if (trials_read()) {
        std::array<uint32_t, kTrialWords> w;
        for (uint32_t& v : w) v = word();
        trials_install(w);
    }
    rules = r;
    tick = at;
    level = on;
    settle = wait;
    fallen = lost;
    hurt = h;
    hurt_by = by;
    answering = held;
    shots = std::move(list);
    hook_update();
    return true;
}
}  // namespace rac1::mp::duel
