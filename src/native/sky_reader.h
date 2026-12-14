#pragma once
// src/native/sky_reader.h: RAC1's sky as the engine's sky renderer takes it (engine: rac/facade/scene.h Sky, rac/scene/sky_renderer.h):
// a level's shells and textures from its asset in the game's memory, and what each frame the level's variant (src/game/ovl/sky.cpp)
// drew of them, in its order.
#include <rac/facade/scene.h>
#include <rac/scene/sky_renderer.h>

#include <cstdint>
#include <vector>

namespace rac1::native_world {

struct SkyAsset {
    struct Image {
        uint32_t w = 0, h = 0;
        std::vector<uint32_t> px;  // R G B A, 255 = 1
    };
    std::vector<rac::scene::SkyVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<rac::scene::SkyRange> ranges;
    std::vector<rac::scene::SkyMeshes::Shell> shells;
    std::vector<Image> images;
};
struct SkyFrame {
    std::vector<rac::scene::SkyPart> parts;
    std::vector<rac::scene::SkySprite> sprites;
};

// The textures are in perspective, the original's are not (its Q is 1 at every vertex: sky_hand.cpp triangles): across one of the shells'
// wide triangles its clouds slide as the camera turns, here they keep their place; up to a dozen rows apart at 720
// orig: (host) the game's sky passes noted from now on
void sky_install();
// orig: (host) the last pass's; no parts: none yet
const SkyFrame& sky_frame();
// orig: (host) a number for the asset in memory, another when it is another's or was written; 0: none to read
uint64_t sky_sum();
bool read_sky(SkyAsset& out);

}  // namespace rac1::native_world
