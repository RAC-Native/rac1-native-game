#pragma once
// src/game/net/duel_rules.h - a duel's rules: who was asked, who fights, the score, the clock. Plain C++ over the engine's
// Invitation, no game memory: tested by tests/net/duel.cpp, and meant to move into rac-engine for the other games.
// Every function runs at a simulation tick, on every machine alike.
#include <rac/core/invitation.h>

#include <array>
#include <cstdint>

namespace rac1::mp::duel {

constexpr int kMax = 4;                 // players, numbered 1..kMax
constexpr uint32_t kAnswer = 600;       // ticks to answer the invitation
constexpr uint32_t kReady = 180;        // the countdown before the first hit counts
constexpr uint32_t kLength = 5 * 3600;  // a duel's most
constexpr uint32_t kResult = 480;       // the result shown
constexpr uint32_t kGoal = 5;           // defeats to win
constexpr uint32_t kCredit = 600;       // a fall this soon after a hit is the hitter's

enum class Phase : uint32_t { kOff, kAsking, kReady, kFight, kResult };

// a hit's damage in nanotech, from the game's hit strength (the wrench and the Blaster about 1, the explosions 2 and 3)
inline uint32_t damage_of(float strength) { return strength >= 3.0f ? 2u : 1u; }

struct Rules {
    Phase phase = Phase::kOff;
    rac::Invitation invite;
    uint32_t left = 0;    // ticks of the phase left (kAsking: the invitation's own)
    uint32_t winner = 0;  // kResult: the player, 0 a draw
    uint32_t down = 0;    // players down now (bit = number - 1): one defeat counted once
    std::array<uint32_t, kMax> score{};
    std::array<uint32_t, kMax> hitter{};  // who hit player i + 1 last
    std::array<uint32_t, kMax> credit{};  // ticks that hit still counts

    static constexpr bool valid(int n) { return n >= 1 && n <= kMax; }
    static uint32_t bit(int n) { return 1u << (n - 1); }

    bool fights(int n) const { return valid(n) && phase != Phase::kOff && (invite.joined & bit(n)); }
    bool asked(int n) const { return valid(n) && phase == Phase::kAsking && (invite.waiting & bit(n)); }
    bool fighting() const { return phase == Phase::kFight; }

    // player `host` asks the players in `present`; false: nobody else there, or a duel is on
    bool open(int host, uint32_t present) {
        if ((phase != Phase::kOff && phase != Phase::kResult) || !valid(host) || !(present & bit(host)) || !(present & ~bit(host))) return false;
        *this = {};
        invite = rac::Invitation::open(static_cast<rac::PlayerId>(host - 1), present, kAnswer);
        phase = Phase::kAsking;
        return true;
    }
    void answer(int n, bool yes) {
        if (asked(n)) invite.answer(static_cast<rac::PlayerId>(n - 1), yes);
    }
    // `by` hit `on`: true when the hit counts
    bool hit(int by, int on) {
        if (!fighting() || by == on || !fights(by) || !fights(on) || (down & bit(on))) return false;
        hitter[on - 1] = static_cast<uint32_t>(by);
        credit[on - 1] = kCredit;
        return true;
    }
    void leave(int n) {
        if (!valid(n) || phase == Phase::kOff) return;
        invite.remove(static_cast<rac::PlayerId>(n - 1));
        down &= ~bit(n);
        for (int i = 0; i < kMax; ++i)
            if (hitter[i] == static_cast<uint32_t>(n)) hitter[i] = credit[i] = 0;
        if ((phase == Phase::kReady || phase == Phase::kFight) && !several()) finish(invite.joined);
        if (!invite.joined) *this = {};
    }
    void stop() { *this = {}; }
    // once a tick; `down_now`: the players lying defeated
    void advance(uint32_t down_now) {
        switch (phase) {
            case Phase::kOff: return;
            case Phase::kAsking:
                invite.advance();
                if (invite.waiting) return;
                if (!several()) return stop();
                phase = Phase::kReady;
                left = kReady;
                return;
            case Phase::kReady:
                down = down_now;
                if (--left == 0) phase = Phase::kFight, left = kLength;
                return;
            case Phase::kFight: {
                uint32_t reached = 0;
                for (int n = 1; n <= kMax; ++n) {
                    const int i = n - 1;
                    if ((down_now & bit(n)) && !(down & bit(n)) && fights(n) && credit[i] && fights(static_cast<int>(hitter[i])))
                        if (++score[hitter[i] - 1] >= kGoal) reached |= bit(static_cast<int>(hitter[i]));
                    if (down_now & bit(n)) hitter[i] = credit[i] = 0;
                    else if (credit[i] && --credit[i] == 0) hitter[i] = 0;
                }
                down = down_now;
                if (reached) return finish(reached);
                if (--left == 0) finish(leaders());
                return;
            }
            case Phase::kResult:
                if (--left == 0) stop();
                return;
        }
    }

private:
    bool several() const { return (invite.joined & (invite.joined - 1)) != 0; }
    uint32_t leaders() const {
        uint32_t best = 0, who = 0;
        for (int n = 1; n <= kMax; ++n) {
            if (!(invite.joined & bit(n)) || score[n - 1] < best) continue;
            if (score[n - 1] > best) best = score[n - 1], who = 0;
            who |= bit(n);
        }
        return who;
    }
    void finish(uint32_t who) {  // (one player: the winner; several: a draw)
        winner = 0;
        for (int n = 1; n <= kMax; ++n)
            if (who == bit(n)) winner = static_cast<uint32_t>(n);
        phase = Phase::kResult;
        left = kResult;
    }
};

}  // namespace rac1::mp::duel
