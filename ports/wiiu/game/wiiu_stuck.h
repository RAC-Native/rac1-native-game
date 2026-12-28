// The game stopped, told on the log (wiiu_stuck.cpp): where every thread is when no frame has come for a while.
#pragma once
// from the main thread, once the picture is up; RAC1_WIIU_STUCK=<seconds without a frame> (default 6; 0: off)
void wiiu_stuck_start();
// the program's threads told to `out`, a line each: those that wait, those that run (each stopped for the look), or the names of the
// functions they are in (the system's search, which may wait for a lock of its own: last)
enum StuckPart { kStuckStopped = 1, kStuckRunning = 2, kStuckNames = 4 };
void wiiu_stuck_tell(void (*out)(const char*), int parts);
void wiiu_stuck_stop();  // (the game over: no frame comes any more, and that is right)
