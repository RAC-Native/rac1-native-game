// The frames as the television shows them (testing, RAC1_WIIU_FLIPS=1): how many vsyncs each stayed on the screen, counted at the flips
// themselves and written once, at the end. RAC1_WIIU_TIMING's lines cost milliseconds of the frames that they measure; this costs none.
#pragma once
#include <cstdint>

void wiiu_flips_start();                              // (once, GX2 up)
void wiiu_flips_note(int mode, uint64_t game_frame);  // the main thread, a host frame: the game mode and frame that the next flips count for
void wiiu_flips_report();                             // the summary, a line a game mode, then the late frames
