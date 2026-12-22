#pragma once

#include <cstdint>

namespace rac1 {
// Runs at the save site, while the triggering hero is still in place.
inline void (*g_player_checkpoint)(uint32_t record) = nullptr;
// Skip a downed actor without rewinding live animation and item links.
inline bool (*g_primary_down)() = nullptr;
}
