// The game's output on the console: stdout and stderr, a line at a time, to the system console (OSConsoleWrite: Cemu's log.txt) and to the
// UDP log (WHBLogWrite, port 4405: the console's own); wut's default stdout reaches neither.
//
// ((2026-12-27) sent by a thread of its own, of the lowest priority, on whichever core has nothing to do: each line is a call to the
// network's processor, 0.8 ms of whoever wrote it, so that the lines of a level's arrival and those of RAC1_WIIU_TIMING were late frames of
// the game. RAC1_WIIU_LOG_THREAD=0: sent by who writes them, as before)
#pragma once

void wiiu_log_start();  // stdout and stderr taken
void wiiu_log_sync();   // what is not sent yet, sent now; from here on every line by who writes it (the end, a crash)
