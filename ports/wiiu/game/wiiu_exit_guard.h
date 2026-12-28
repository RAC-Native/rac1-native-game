// The program's end watched, and told on the SD card (wiiu_exit_guard.cpp): nothing without its settings.
#pragma once
// the game just ended. RAC1_WIIU_EXIT_GUARD=<seconds>: an end that takes longer is told in exit.txt, its steps and where every thread is;
// RAC1_WIIU_EXIT_RESTART=1: and the console restarted after that (2: by its hardware at once). For tests: RAC1_WIIU_EXIT_LOG=1, the steps
// of every end told, 2, the program's threads at the last one too; RAC1_WIIU_EXIT_STALL=<seconds>: the last step waits that long
void wiiu_exit_guard_start();
bool wiiu_exit_told();  // (the end is on, and watched or told)
void wiiu_restart(const char* why);  // (the console restarted, `why` in exit.txt: a test run that stopped, RAC1_WIIU_STUCK_RESTART)
void wiiu_exit_step(const char* s);
void wiiu_exit_note(const char* format, ...) __attribute__((format(printf, 1, 2)));  // (the same, made of parts: a fault met on the way out)
