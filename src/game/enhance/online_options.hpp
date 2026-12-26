#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace rac1::online {

// Join and numbered edits carry only the choices that affect this hero's simulation. The first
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
    uint32_t music = 0, effects = 0, stereo = 1;
    uint8_t subtitles = 0;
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
void save_preferences(const Style& style, const Device& device, bool language_changed = false);
bool save_value(uint16_t id, uint8_t& value);
bool follows(int hero);
void advance_camera_input();
// Session host owns the four world rules, even in a guest-led Shared room.
// desired is used by private menus. Only the numbered event edits live EE.
inline bool session = false, host = false, wheel_pause = false;
inline uint8_t original = 0, desired = 0, applied = 0;
uint8_t read_rules();
// `rules` without the quick select's pause (bit 3): a session's host never gives it, the world goes on for everybody
constexpr uint8_t never_paused(uint8_t rules) { return rules & 7; }
void write_rules(uint8_t rules);
bool locked(uint32_t address);
bool rules_locked();
inline int in_place = 1;
inline Hero owner;
inline bool coupled = false;
inline Device device;
inline int local_hero = 1;
inline int64_t tick = -1;  // common time for the session save fixture

}  // namespace rac1::online
