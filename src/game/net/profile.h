#pragma once
#include <game/enhance/online_options.hpp>
#include <game/enhance/advanced.h>
#include <vector>

namespace rac1::mp::profile {

void begin();
void end();
void playing(int local_hero);
void menu_begin(bool opening);
void menu_end();
void encode(uint8_t* out, size_t index);
bool apply(int hero, const uint8_t* data, const AdvancedHostInput& input);
void swap(int hero);
std::vector<uint8_t> confirmed();
bool restore(const std::vector<uint8_t>& bytes);
void trace(uint32_t tick);
uint32_t effects();

}  // namespace rac1::mp::profile
