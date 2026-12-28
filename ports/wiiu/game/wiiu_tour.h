// A tour of a level (testing, RAC1_WIIU_TOUR=<first game frame>:<frames a stop>:<stops>): the hero put at places all over it, one after the other,
// so that a run measures the whole level and not the ground around its landing place. ((2026-12-27) the places: next to crates, which stand
// where the hero can walk, each the farthest from the ones before)
#ifndef PORTS_WIIU_GAME_WIIU_TOUR_H
#define PORTS_WIIU_GAME_WIIU_TOUR_H

#include <cstdint>

// orig: (none) -- testing: true when the hero goes to the next stop at this game frame, `at` its x, y, z and the yaw there. Between two game
// frames, in gameplay, the hero alive
bool wiiu_tour_next(uint64_t frame, float at[4]);

#endif
