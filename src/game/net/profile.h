#pragma once
#include <game/enhance/online_options.hpp>
#include <game/enhance/advanced.h>
#include <vector>

namespace rac1::mp::profile {

void begin();
void end();
void playing(int local_hero, bool snapshot);
void menu_begin(bool opening);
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
