// The game's output on the console: stdout and stderr, a line at a time, to the system console (OSConsoleWrite: Cemu's log.txt) and to the
// UDP log (WHBLogWrite, port 4405: the console's own); wut's default stdout reaches neither.
//
// ((2026-12-27) sent by a thread of its own, of the lowest priority, on whichever core has nothing to do: each line is a call to the
// network's processor, 0.8 ms of whoever wrote it, so that the lines of a level's arrival and those of RAC1_WIIU_TIMING were late frames of
// the game. RAC1_WIIU_LOG_THREAD=0: sent by who writes them, as before)
//
// RAC1_WIIU_LOG_TO=<address>: to that machine alone, and again when the socket is full (a test that writes much: every line arrives)
#pragma once

void wiiu_log_start();  // stdout and stderr taken
void wiiu_log_sync();   // what is not sent yet, sent now; from here on every line by who writes it (the end, a crash)
bool wiiu_log_say(const char* s);  // a line of the program's own, to RAC1_WIIU_LOG_TO's machine at once; false: there is none

// A game that falls takes the player back to the Wii U Menu, and its log went out on the network, where nobody listens. crash.txt, beside the
// game on the SD card, is what they can send: why, when, the build, where it came from, and the log's last lines without the network's addresses.
// The one before it is kept as crash-before.txt.
void wiiu_fall_line(const char* s);    // a line for its head: a throw and where it came from (the last ones are kept)
void wiiu_fall_tell(const char* why);  // the file written, once a run
