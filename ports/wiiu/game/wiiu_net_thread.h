// wiiu_net_thread.h: the game's UDP sockets on two threads of their own (wiiu_net_thread.cpp)
#pragma once
#include <cstdint>

struct WiiuNetCounts {
    uint32_t in = 0, out = 0;  // the packets taken from the network and given to it by the threads
    uint32_t direct = 0;       // those given by the caller itself (the threads off, a socket not theirs, the ring full)
    uint32_t most_in = 0;      // the most that waited for the game at once
    uint32_t lost = 0;         // those the threads could not give
};
extern "C" void rac1_wiiu_net_counts(WiiuNetCounts* c);
// what is still to be sent, sent: before the program ends (at most `ms`)
extern "C" void rac1_wiiu_net_flush(int ms);
// a short wait of the game's thread for the others' inputs, core 2 at work meanwhile (RAC1_WIIU_NAPS=1: asleep)
void rac1_wiiu_nap(unsigned us);
// the threads ended (the game over: called once, after the network's sockets, before the way back to the menu)
void rac1_wiiu_net_end();
