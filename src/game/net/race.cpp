#include "race.h"
#include "players.h"
#include "wire_le.h"

#include <game/hero/hero.h>
#include <game/ovl/arrival.h>
#include <game/ovl/kalebo_mobys.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/race_hooks.h>
#include <game/ovl/variants_l5.h>
#include <game/ovl/variants_l16.h>
#include <rac/net/coop.h>

#include <bit>
#include <cstdio>
#include <cstdlib>

namespace rac1::mp::race {
using rac::net::coop_player_id;
Round round;
namespace {
constexpr int kMax = 4;
constexpr uint32_t kAnswer = 480, kFinish = 1800;
bool kalebo() { return lw(0x15ed84) == 16; }
uint32_t bit(int n) { return rac::Invitation::bit(coop_player_id(n)); }
bool course() { return kalebo() || lw(0x15ed84) == 5; }
bool rival(int cls) { return cls == (kalebo() ? 556 : 717); }
bool valid(uint32_t m, int cls) {
    const auto base = lwu(OV(0x15ffd8));
    return m >= base && m < lwu(OV(0x15ffe0)) && (m - base) % 256 == 0 && lh(m + 0xa6) == cls && lbu(m + 0x20) < 0xfe && lwu(m + 0x78);
}
void release_board(uint32_t m) {
    if (m && m != round.original && valid(m, 439)) moby_retire(m);
}
void return_to_start() {
    const auto home = kalebo() ? L16_ADDR(0x1d9860) : L5_ADDR(0x215be0);
    hero_place(home, home + 16, 0, 1);
    hero_view().board_moby = 0;
    hero_view().byte_20ac = 0;
}

void talk() { round.speaker = actor(); }
bool ready(uint32_t m) {
    if (!round.organiser) {
        uint32_t present = 0;
        for (int n = 1; n <= kMax; ++n)
            if (available(n)) present |= bit(n);
        const int n = actor();
        if (!(present & bit(n))) return false;
        round.organiser = m;
        round.primary = n;
        round.invite = rac::Invitation::open(coop_player_id(n), present, kAnswer);
        std::printf("[race] level=%d proposer=%d waiting=%x\n", lw(0x15ed84), n, round.invite.waiting);
    }
    if (round.organiser != m || round.invite.remaining || round.mounting || round.original) return false;
    round.mounting = 120;
    std::printf("[race] starting riders=%x\n", round.invite.joined);
    return true;
}

void mounted(uint32_t board) {
    if (!round.mounting || actor() != int(round.primary)) return;
    round.mounting = 0;
    round.original = board;
    round.boards[round.primary - 1] = board;
    // The start line is entered by the organiser's own script. Give each
    // other rider a distinct copy of its board before the first hero step.
    for (int n = 1; n <= kMax; ++n) {
        if (!participating(n) || n == int(round.primary)) continue;
        const auto copy = available(n) ? copy_board(board) : 0;
        if (!copy) {
            round.invite.remove(coop_player_id(n));
            continue;
        }
        round.boards[n - 1] = copy;
        players_run_as(n, [=] {
            auto h = hero_view();
            const auto start = kalebo() ? L16_ADDR(0x1d9840) : L5_ADDR(0x215bc0);
            hero_place(start, start + 16, 0, 1);
            h.cutscene_pos.copy_from_ee(start + 32);
            h.cutscene_rot.copy_from_ee(start + 48);
            h.board_moby = copy;
            hero_set_state(0x6b, 1);
            // Rilgar hardcodes the same origin on entering state 0x6b.
            const float offset = (n - int(round.primary)) * .8f;
            h.pos.x = h.pos.x + offset;
            h.pos.y = h.pos.y + (kalebo() ? offset : -offset);
        });
    }
    std::printf("[race] mounted=%x boards=%x,%x,%x,%x\n", round.invite.joined, round.boards[0], round.boards[1], round.boards[2],
                round.boards[3]);
}

bool may_mount() { return !round.organiser || (round.mounting && actor() == int(round.primary)); }
bool finished() { return waiting_at_finish(actor()); }
void rank() {
    if (!round.original || !participating(actor())) return;
    const auto h = hero_view();
    const auto mine = (uint32_t(h.lap.as<uint16_t>()) << 16) | h.half_898.as<uint16_t>();
    // Compare against a simultaneous sample from before the hero pass.
    unsigned ahead = 0;
    for (int n = 1; n <= kMax; ++n)
        if (n != actor() && participating(n) && ((round.completed & bit(n)) || round.progress[n - 1] > mine)) ++ahead;
    h.race_place = h.race_place.as<uint32_t>() + ahead;
}
bool result(bool prize) {
    const int n = actor();
    if (!round.original || !participating(n)) return false;
    if (!round.completed) {
        round.grace = kFinish;
        if (prize) round.winner = n;
    }
    round.completed |= bit(n);
    std::printf("[race] finished=%d place=%d prize=%d\n", n, int(hero_view().race_place), int(round.winner));
    return true;
}

// The host's view must never decide whether another actor is under
// water. Kalebo lowers its sea by 24 units while the course is open.
float sea(float swell, bool drawing) {
    if (!kalebo() || !round.organiser || lbu(round.organiser + 32) != 3 || participating(drawing ? view() : actor())) return swell;
    return swell < 80.f ? swell + 24.f : swell;
}
float death_height(float height) {
    if (!kalebo() || !round.organiser || participating(actor())) return height;
    return hero_view().substate == 0xf ? 100.f : 115.f;
}
bool hit(uint32_t target, uint32_t source) {
    if (!round.original || !rival(lh(target + 0xa6))) return true;
    // The Zoomerator (class 1475) can still knock a rival off the board.
    // Normal weapons and explosions from outside the race cannot.
    return kalebo() && valid(source, 1475);
}
const RaceHooks hooks{talk, ready, may_mount, mounted, result, finished, rank, sea, death_height, hit};
} // namespace

bool waiting_at_finish(int n) { return participating(n) && (round.completed & bit(n)); }
bool invited(int n) { return n >= 1 && n <= kMax && round.invite.pending(coop_player_id(n)); }
bool participating(int n) { return n >= 1 && n <= kMax && round.invite.participates(coop_player_id(n)); }
void attach(bool enabled) { g_race_hooks = enabled && course() ? &hooks : nullptr; }

void input(int n, uint8_t* packet) {
    if (!invited(n) && !(round.armed & bit(n))) return;
    const bool pressed = !(packet[0] & 1) && (packet[1] & 0x60) != 0x60;
    const bool cross = (packet[1] & 0x20) != 0;
    if (!(packet[0] & 1)) {
        packet[0] |= 1;
        packet[1] |= 0x60;
    }
    if (!pressed) {
        if (invited(n)) round.armed |= bit(n);
        else round.armed &= ~bit(n);
        return;
    }
    if (!invited(n) || !(round.armed & bit(n))) return;
    const bool accept = cross && available(n);
    round.invite.answer(coop_player_id(n), accept);
    std::printf("[race] player=%d accepted=%d\n", n, int(accept));
}

int route(uint32_t m, int cls) {
    // The inviting hero may no longer be the closest one when the talk
    // hands control back, or when two riders return for the same prize.
    if (!round.organiser && round.speaker && cls == (kalebo() ? 1455 : 918) && course()) {
        const auto t = lwu(m + 0x78) + (kalebo() ? 32 : 0);
        if (players_placed(round.speaker) && (lbu(m + 32) > 1 || lh(t + 0x36) == 3 || (lh(t + 0x36) == 4 && lbu(t + 8) == 1)))
            return round.speaker;
        round.speaker = 0;
    }
    if (!round.organiser) return 0;
    if (m == round.organiser) return int(round.primary);
    if (rival(cls)) {
        const auto active = round.invite.joined & ~round.completed;
        if (active && waiting_at_finish(round.primary)) return std::countr_zero(active) + 1;
        return int(round.primary);
    }
    if (cls == 439) {
        for (int i = 0; i < kMax; ++i)
            if (round.boards[i] == m) return i + 1;
        if (round.mounting) return int(round.primary);
    }
    return 0;
}

void close() {
    if (!round.organiser) {
        round = {};
        return;
    }
    if (course() && valid(round.organiser, kalebo() ? 1455 : 918)) {
        for (int n = 1; n <= kMax; ++n) {
            if (round.boards[n - 1] && players_placed(n))
                players_run_as(n, [] {
                    if (hero_view().substate == 0x16) return_to_start();
                });
            release_board(round.boards[n - 1]);
        }
        if (kalebo() && lbu(round.organiser + 32) == 3) {
            kal_race_course_off_l16(round.organiser);
            sb(round.organiser + 32, 1);
        }
        if (!round.original && !round.mounting) {
            const auto talk = lwu(round.organiser + 0x78) + (kalebo() ? 32 : 0);
            if (lh(talk + 0x36) == 3) sh(talk + 0x36, 2);
        }
    }
    round = {};
}

// The placement code seeds an arriving hero from player 1. A board
// already racing belongs to its rider, even when the new slot was empty
// at the invitation tick.
void placed(int n) {
    if (!round.original || participating(n)) return;
    players_run_as(n, [=] {
        if (hero_view().substate != 0x16) return;
        return_to_start();
        std::printf("[race] late arrival=%d mode=%d board=%x\n", n, int(hero_view().substate), unsigned(hero_view().board_moby));
    });
}

void leave(int n) {
    if (round.speaker == uint32_t(n)) round.speaker = 0;
    if (!round.organiser) return;
    round.invite.remove(coop_player_id(n));
    round.armed &= ~bit(n);
    round.completed &= ~bit(n);
    if (round.winner == uint32_t(n)) round.winner = 0;
    release_board(round.boards[n - 1]);
    round.boards[n - 1] = 0;
    if (!round.invite.joined) return close();
    if (round.primary == uint32_t(n)) round.primary = std::countr_zero(round.invite.joined) + 1;
}

void advance() {
    if (!round.organiser) return;
    if (!valid(round.organiser, kalebo() ? 1455 : 918)) {
        round = {};
        return;
    }
    if (round.returning) {
        if (!lbu(round.organiser + 0xbc)) {
            std::printf("[race] returned player=%u\n", round.primary);
            for (int n = 1; n <= kMax; ++n) {
                if (participating(n))
                    players_run_as(n, [] {
                        hero_view().board_moby = 0;
                        hero_view().byte_20ac = 0;
                    });
                release_board(round.boards[n - 1]);
            }
            const auto speaker = round.winner;
            round = {};
            round.speaker = speaker;
        }
        return;
    }
    for (int n = 1; n <= kMax; ++n)
        if (!players_placed(n) && (participating(n) || invited(n))) leave(n);
    if (!round.organiser) return;
    round.invite.advance();
    if (round.mounting && !--round.mounting) {
        players_run_as(round.primary, return_to_start);
        return close();
    }
    if (!round.original) return;
    for (int n = 1; n <= kMax; ++n) {
        if (!participating(n)) continue;
        bool riding = false;
        players_run_as(n, [&] {
            auto h = hero_view();
            riding = h.substate == 0x16 && h.board_moby == round.boards[n - 1];
            round.progress[n - 1] = (uint32_t(h.lap.as<uint16_t>()) << 16) | h.half_898.as<uint16_t>();
        });
        if (!riding) leave(n);
    }
    if (!round.organiser || !round.completed) return;
    if (round.completed != round.invite.joined && round.grace && --round.grace) return;
    // Run the stock prize path once, in the winner's context. No global
    // "race again?" screen can freeze a bystander. Other riders go back
    // without re-running the organiser's story transition.
    if (round.winner) round.primary = round.winner;
    for (int n = 1; n <= kMax; ++n) {
        if (!participating(n)) continue;
        if (n != int(round.primary)) players_run_as(n, return_to_start);
    }
    sb(round.organiser + 0xbc, round.winner ? 1 : 2);
    round.returning = 1;
}

// Fixed little-endian fields. Reject malformed membership before touching
// the game, then check entity types against the newly installed world.
std::vector<uint8_t> save() {
    const auto& r = round;
    std::vector<uint8_t> out;
    append_le(out, r.speaker);
    for (auto v : {r.invite.waiting, r.invite.joined, r.invite.remaining, r.organiser, r.primary, r.original, r.completed, r.winner,
                   r.grace, r.mounting, r.returning, r.armed})
        append_le(out, v);
    for (auto v : r.boards)
        append_le(out, v);
    for (auto v : r.progress)
        append_le(out, v);
    return out;
}
bool read(const std::vector<uint8_t>& bytes, bool install) {
    if (bytes.size() != (13 + 2 * kMax) * 4) return false;
    Round r;
    size_t i = 0;
    auto word = [&]() {
        i += 4;
        return get_le<uint32_t>(bytes.data() + i - 4);
    };
    r.speaker = word();
    if (r.speaker > kMax) return false;
    r.invite = {word(), word(), word()};
    r.organiser = word();
    r.primary = word();
    r.original = word();
    r.completed = word();
    r.winner = word();
    r.grace = word();
    r.mounting = word();
    r.returning = word();
    r.armed = word();
    for (auto& m : r.boards)
        m = word();
    for (auto& v : r.progress)
        v = word();
    const auto& a = r.invite;
    if (!r.organiser) {
        for (size_t j = 4; j < bytes.size(); ++j)
            if (bytes[j]) return false;
    } else {
        if (r.primary < 1 || r.primary > kMax || !a.participates(coop_player_id(r.primary)) || ((a.waiting | a.joined) >> kMax) ||
            (a.waiting & a.joined) || bool(a.waiting) != bool(a.remaining) || a.remaining > kAnswer || r.grace > kFinish ||
            r.mounting > 120 || r.returning > 1 || (r.armed >> kMax) || (r.completed & ~a.joined) || r.winner > kMax ||
            (r.winner && !(r.completed & bit(r.winner))))
            return false;
        if (install && (!course() || !valid(r.organiser, kalebo() ? 1455 : 918) || (r.original && !valid(r.original, 439))))
            return false;
        for (int n = 0; n < kMax; ++n) {
            const auto m = r.boards[n];
            if (bool(m) != bool(r.original && (a.joined & (1u << n)))) return false;
            if (m && install && !valid(m, 439)) return false;
            for (int j = 0; m && j < n; ++j)
                if (m == r.boards[j]) return false;
        }
    }
    if (install) round = r;
    return true;
}

// Feed the local pad before map handling and transmission. As in play,
// only the invited machine answers and the peers see its recorded input.
void replay_packet(uint8_t* packet) {
    static const char* test = std::getenv("RAC1_MULTIHERO_RACE");
    if (!test || !*test || round.invite.remaining > kAnswer - 15) return;
    packet[0] &= uint8_t(~1u);
    packet[1] &= uint8_t(test[1] == '+' ? 0xbf : 0xdf);
}

// Exercise the real organiser, board, standings and result handlers with
// a scripted conversation result, a synchronized answer and a final lap.
void replay(unsigned long long tick) {
    static const char* test = std::getenv("RAC1_MULTIHERO_RACE");
    static bool started = false;
    if (!test || !course() || !players_placed(2)) return;
    const int n = *test == '1' ? 1 : 2;
    if (tick == 80 && !started) {
        started = true;
        for (auto m = lwu(OV(0x15ffd8)); m < lwu(OV(0x15ffdc)); m += 256) {
            if (!valid(m, kalebo() ? 1455 : 918)) continue;
            players_run_as(n, [=] { hero_place(m + 16, m + 64, -1, 1); });
            sh(lwu(m + 0x78) + (kalebo() ? 32 : 0) + 0x36, 3);
            break;
        }
    }
    if (tick == 170 || tick == 195 || tick == 280) {
        for (int i = 1; i <= 2; ++i)
            players_run_as(i, [=] {
                auto h = hero_view();
                std::printf("[race] tick=%llu player=%d mode=%d frames=%u board=%x hp=%d\n", tick, i, int(h.substate),
                            unsigned(h.race_frames), unsigned(h.board_moby), int(h.health));
                if (test[1] != 'L' && participating(i) && tick == (i == n ? 170u : 195u)) h.lap = 3;
            });
    }
}
} // namespace rac1::mp::race
