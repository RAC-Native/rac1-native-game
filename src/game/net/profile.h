#pragma once
#include <game/enhance/online_options.hpp>
#include <game/enhance/advanced.h>
#include <array>
#include <cstdint>
#include <vector>

namespace rac1::mp::profile {

void begin();
void end();
void playing(int local_hero, bool snapshot);
void menu_begin(bool opening);
// The sound groups' volumes in the game's memory: at the reference level from the play's start on, on every machine, each owner's own
// in its playback alone. A host's before its state is taken for its guests; read and put back around a comparison with the state as it came
void reference_groups();
std::array<int32_t, 6> groups_now();
void groups_put(const std::array<int32_t, 6>& levels);
void menu_end();
void encode(uint8_t* out, size_t index);
bool changed();
void published();
bool decode(const uint8_t* data, online::Hero& next);
bool apply(int hero, const uint8_t* data);
void input(int hero, const AdvancedHostInput& input);
void swap(int hero);
std::vector<uint8_t> confirmed();
bool restore(const std::vector<uint8_t>& bytes);
void trace(uint32_t tick);
uint32_t effects();

}  // namespace rac1::mp::profile
