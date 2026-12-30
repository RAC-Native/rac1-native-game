#include <game/render/clank_eyes.h>

using rac1::skins::clank_eyes;
using RGB = std::array<float, 3>;

static_assert(clank_eyes(0x3aa0ff, 92, 208, 100) == RGB{58, 160, 255});
static_assert(clank_eyes(0x643219, 44, 112, 52) == RGB{52, 26, 13});
static_assert(clank_eyes(0x000000, 68, 160, 76) == RGB{});
static_assert(clank_eyes(0xffffff, 0, 0, 255) == RGB{255, 255, 255});
static_assert(clank_eyes(0x3aa0ff, 168, 64, 64) == RGB{168, 64, 64});
static_assert(clank_eyes(0x3aa0ff, 248, 64, 64) == RGB{248, 64, 64});
static_assert(clank_eyes(0x3aa0ff, 67, 230, 132, true) == RGB{58, 160, 255});

constexpr auto low = clank_eyes(0x0000ff, 148, 160, 76);
static_assert(low[0] > 105 && low[0] < 106 && low[1] > 114 && low[1] < 115 && low[2] > 109 && low[2] < 110);

int main() {}
