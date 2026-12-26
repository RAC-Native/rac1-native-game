#pragma once

#include <rac/core/invitation.h>

#include <array>
#include <vector>

namespace rac1::mp::race {

// Rilgar and Kalebo share one course and one field of AI racers.
// Each participating player has a separate board, camera and lap counters.
struct Round {
    rac::Invitation invite;
    uint32_t speaker = 0;
    uint32_t organiser = 0;
    uint32_t primary = 0;
    uint32_t original = 0;
    uint32_t completed = 0;
    uint32_t winner = 0;
    uint32_t grace = 0;
    uint32_t mounting = 0;
    uint32_t returning = 0;
    uint32_t armed = 0;
    std::array<uint32_t, 4> boards{};
    std::array<uint32_t, 4> progress{};
};

extern Round round;
void attach(bool enabled);
void advance();
void leave(int n);
void placed(int n);
void close();
void input(int n, uint8_t* packet);
int route(uint32_t moby, int cls);
bool invited(int n);
bool waiting_at_finish(int n);
bool participating(int n);
std::vector<uint8_t> save();
bool read(const std::vector<uint8_t>& bytes, bool install);

// Adapter to the actor context and the game's spawn allocator.
int actor();
int view();
bool available(int n);
uint32_t copy_board(uint32_t m);
void replay_packet(uint8_t* packet);
void replay(unsigned long long tick);

} // namespace rac1::mp::race
