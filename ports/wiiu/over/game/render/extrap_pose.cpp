// The Wii U's extrap_pose: none. The pictures between two steps (the Frame Rate Cap above 60) are a PC's, and the shared file reads the
// game's memory in a PC's byte order.
#include <game/render/extrap_pose.h>

namespace rac1::extrap_pose {
void reset() {}
uint32_t take(const MrpFrame&, const MrpMoby&, bool, const char*&) { return 0; }
const char* carry(uint32_t, uint32_t, bool, float, MrpMat4*) { return "not on the Wii U"; }
}  // namespace rac1::extrap_pose
