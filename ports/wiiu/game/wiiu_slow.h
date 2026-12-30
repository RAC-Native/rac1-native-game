// Core 2 giving its threads the core back late, every time: noticed, put right, told (wiiu_slow.cpp).
#pragma once
// from the main thread, once the picture is up; RAC1_WIIU_SLOW=0: off
void wiiu_slow_start();
void wiiu_slow_stop();  // (the game over)
