#pragma once

namespace snd {
// Only the game render called with this output may skip its mix. The mirror can
// run on another thread or on this same thread in a deterministic replay.
inline thread_local const void* unheard_output = nullptr;
}  // namespace snd
