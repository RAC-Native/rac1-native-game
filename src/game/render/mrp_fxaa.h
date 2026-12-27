// Options > Display > Anti-Aliasing: FXAA over the frame's 3D (docs/settings.md), Off unless turned on.
#ifndef RAC1_GAME_RENDER_MRP_FXAA_H
#define RAC1_GAME_RENDER_MRP_FXAA_H

#include <runtime/gs/gs_types.h>

namespace rac1 {

// orig: (host) the 3D drawn so far smoothed where it has an edge, in the viewport `v` of the target bound (the window's, or the
// render scale's buffer: on its own pixels, before it is put on the window). Called before the effects and the 2D, so that the
// HUD, the text and the menus stay sharp. OpenGL, Vulkan and DirectX 12; the GL state is left as it was
void mrp_fxaa_pass(const rac1::gs::Viewport& v);

}  // namespace rac1

#endif  // RAC1_GAME_RENDER_MRP_FXAA_H
