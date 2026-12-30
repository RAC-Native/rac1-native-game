// A particle's quad on the Wii U without its texture's empty corners (2026-12-30: ports/wiiu/game/mrp_world_gx2.cpp fxq_load, fx_poly_make),
// with mrp_fx.frag's builds that have a texture and no fogging: mrp_fx.vert's picture where a texel has some alpha, nothing drawn where none has.
// The vertices are a polygon's points on the quad, the quads the instances: a quad is its corner 0 and its two sides, to the corners 1 and 2
// (its points and its S T Q alike, FxCorners in wiiu_fx_direct.h), and its four corners have one colour.
#version 330 core
layout(location = 0) in vec2 aAt;
layout(location = 1) in vec3 aP0;
layout(location = 2) in vec3 aP1;
layout(location = 3) in vec3 aP2;
layout(location = 4) in vec3 aT0;
layout(location = 5) in vec3 aT1;
layout(location = 6) in vec3 aT2;
layout(location = 7) in uvec4 aRgba;
layout(std140) uniform TfragFrame {
    vec4 uVP[4];  // the world renderers' view-projection, its columns (mrp_tfrag.vert's)
};
smooth out vec3 vStq;
noperspective out vec4 vColor;
void main() {
    vec3 p = aP0 + (aP1 - aP0) * aAt.x + (aP2 - aP0) * aAt.y;
    gl_Position = mat4(uVP[0], uVP[1], uVP[2], uVP[3]) * vec4(p, 1.0);
    vStq = aT0 + (aT1 - aT0) * aAt.x + (aT2 - aT0) * aAt.y;
    vColor = vec4(aRgba) / 255.0;
}
