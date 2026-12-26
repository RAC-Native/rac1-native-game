#pragma once
// src/game/net/duel.h - a duel between the players of one world (issue #283, docs/multiplayer.md "Duel"): asked with the chat's
// /duel, answered with Select + Cross or Select + Circle as a race is; the players' own weapons hurt the others who accepted.
// First to five. Nothing here runs, and no hit is looked at, until a duel is asked for.
#include "duel_rules.h"

#include <vector>

namespace rac1::mp::duel {

extern Rules rules;
bool possible();          // another player in this world, no race and no duel on, and every machine here knows duels
bool known();             // ... the last alone (session_fix.h)
bool on();                // a duel asked for, fought or just over: only then is save() part of the players' state
void toggle(int n);       // /duel at its tick: player n asks for one, or ends the one he is in
void input(int n, uint8_t* packet);
void advance();           // each tick in play, before the moby pass
void deliver();           // after it: the pass's hits given to the heroes they hit
void leave(int n);
void close();
void fell(int n);         // player n is lost: told here, as in Shared he is back within the frame and a tick never sees him down
void level_loaded();  // a level load: the same level again (everyone was down) keeps the duel, another ends it
void replay(unsigned long long since_place);  // (testing: RAC1_MULTIHERO_DUEL=<n>: at player 2's frame n a duel everyone accepts)
int route(uint32_t moby, int cls);             // the player whose shot this is, 0 none
int claim(uint32_t moby, int cls, int player);  // a new shot: `player`'s from now on (returns `player`)
std::vector<uint8_t> save();
bool read(const std::vector<uint8_t>& bytes, bool install);

}  // namespace rac1::mp::duel
