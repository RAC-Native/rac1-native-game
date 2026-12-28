// The effects on the Wii U by a pair of their own (2026-12-26, the GPU's pixels: ports/wiiu/game/mrp_world_gx2.cpp fxs_load,
// mrp_world_gx2_draw_fx): mrp_tfrag.vert with only what its pixel shader reads (mrp_fx.frag's builds: RAC1_FX_TEX a texture's S T Q,
// RAC1_FX_FOG the fogging's F). What all the vertices of a batch share - the texture function, the alpha test, FOGCOL - is no input of
// theirs but mrp_fx.frag's block.
#version 330 core
layout(location = 0) in vec4 aWorld;
#ifdef RAC1_FX_TEX
layout(location = 2) in vec3 aStq;
#endif
layout(location = 4) in uvec4 aRgba;
#ifdef RAC1_FX_FOG
layout(location = 5) in float aFog;
#endif
layout(std140) uniform TfragFrame {
    vec4 uVP[4];  // the world renderers' view-projection, its columns (mrp_tfrag.vert's)
};
#ifdef RAC1_FX_TEX
smooth out vec3 vStq;
#endif
noperspective out vec4 vColor;
#ifdef RAC1_FX_FOG
noperspective out float vFog;
#endif
void main() {
    gl_Position = mat4(uVP[0], uVP[1], uVP[2], uVP[3]) * aWorld;
#ifdef RAC1_FX_TEX
    vStq = aStq;
#endif
    vColor = vec4(aRgba) / 255.0;
#ifdef RAC1_FX_FOG
    vFog = aFog * (1.0 / 255.0);
#endif
}
