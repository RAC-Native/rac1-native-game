// The MRP's 2D on the Wii U, the fast builds (2026-12-26, the GPU's time in the menus: ports/wiiu/game/mrp_2d_gx2.cpp): mrp_2d.vert with
// only what its pixel shader reads (mrp_2d_fast.frag: RAC1_2D_TEX a texture's S T Q, RAC1_2D_CELL a glyph's cell) - an input of the
// pixels costs them as much as two instructions.
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec4 aColor;
#ifdef RAC1_2D_TEX
layout(location = 2) in vec3 aTex;
#endif
#ifdef RAC1_2D_CELL
layout(location = 4) in vec4 aClamp;
#endif
out vec4 vColor;
#ifdef RAC1_2D_TEX
out vec3 vTex;
#endif
#ifdef RAC1_2D_CELL
out vec4 vClamp;
#endif
void main() {
    vColor = aColor;
#ifdef RAC1_2D_TEX
    vTex = aTex;
#endif
#ifdef RAC1_2D_CELL
    vClamp = aClamp;
#endif
    gl_Position = vec4(aPos, 1.0);
}
