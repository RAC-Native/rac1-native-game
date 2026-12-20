#pragma once

#include <runtime/gs/gs_types.h>

#include <cstdint>
#include <vector>

namespace rac1::equipment_icons {

// The item's own tag, before hud_sprite()/hud_sprite_xyz() emit it. Addresses only live for one
// chain. Keep the notes on the game thread until the packet is handed to the renderer.
struct Note {
    uint32_t address;
    uint8_t icon;
    bool focused, equipped, gold;
};
void begin();
void item(uint32_t address, unsigned id, bool focused, bool equipped, bool gold);
void goodie(uint32_t address, unsigned id, bool focused);
std::vector<Note> take();
void apply(const Note& note, gs::Primitive& sprite);

}  // namespace rac1::equipment_icons
