#pragma once
#include <cstdint>

namespace rac1 {
struct MrpFrame;
struct MrpMoby;
struct MrpMat4;
namespace extrap_pose {
// Indices in the prepared frame. Zero means keep the game's matrices.
void reset();
uint32_t take(const MrpFrame& scene, const MrpMoby& m, bool encoded, const char*& reason);
const char* carry(uint32_t index, uint32_t last, bool stopped, float fraction, MrpMat4* out);
} // namespace extrap_pose
} // namespace rac1
