// The debug menu's ImGui on the Direct3D 12 renderer (src/_devtools/dev_menu.cpp; docs/d3d12-plan.md): ImGui's DX12 backend, drawn
// onto the swapchain's image at the present (rac1::vk::render_imgui keeps the draw data). Windows only.
#pragma once

namespace rac1::d3d12 {
bool imgui_init();
void imgui_shutdown();
void imgui_new_frame();
}  // namespace rac1::d3d12
