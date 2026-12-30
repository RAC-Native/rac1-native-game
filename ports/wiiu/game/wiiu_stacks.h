// The threads' stacks (wiiu_stacks.cpp): the main thread's own large one, and how deep each has been (RAC1_WIIU_STACKS=1, testing).
#pragma once
#include <cstdint>

// fn(arg) on the calling thread with a stack of its own, RAC1_WIIU_MAIN_STACK_KB KB of it (default 1024; 0, or no memory: on the stack
// it has). The system gives the main thread the size elf2rpl writes, 64 KB, and the game's frames run on it whenever they are not beside
// the drawing (the pause menu, the vendor, the scenes, the fades), with stack frames of 45 KB (vsync_passed) and a level's load of 67 KB
void wiiu_run_on_large_stack(void (*fn)(void*), void* arg);

// A stack to watch, painted from its low end: whole before its thread starts, or as far as the caller's own frame when the caller runs
// on it. Nothing without RAC1_WIIU_STACKS=1. `name` is kept, not copied
void wiiu_stack_watch(const char* name, void* low, std::uint32_t bytes) __attribute__((weak));
void wiiu_stack_unwatch(const void* low) __attribute__((weak));
// The deepest each of them has been, on the log
void wiiu_stacks_log();
// The game's own frames' stack (the coroutine's) looked at: a line on the log once when they went past its end
void wiiu_game_stack_check();
