#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace rac1::online {

// The tick carries only the choices that affect this hero's simulation. The first
// quick-select ring is already in the hero's inventory context and player part.
using Style = std::array<uint8_t, 14>;
using Rings = std::array<uint8_t, 16>;
constexpr size_t kBytes = Style{}.size() + Rings{}.size();
struct Hero {
    Style style{};
    Rings rings{};
    bool operator==(const Hero&) const = default;
};
struct Device {
    uint8_t vibration = 0, triggers = 0;
    uint32_t music = 0, effects = 0;
    bool operator==(const Device&) const = default;
};

// advanced.cpp and quick_rings.cpp own the EE addresses and the native ring storage.
Style read_style();
bool valid(const Style& style);
void write_style(const Style& style, bool gameplay);
Device read_device();
void write_device(const Device& device);
Rings read_rings();
void write_rings(const Rings& rings);
int menu_ring(int ring);
Style local_style(int player);
void neutral_device();
void save_preferences(const Style& style, const Device& device);
bool save_value(uint16_t id, uint8_t& value);
bool follows(int hero);
void advance_camera_input();
inline int in_place = 1;
inline Hero owner;
inline bool coupled = false;
inline Device device;
inline int local_hero = 1;

}  // namespace rac1::online
