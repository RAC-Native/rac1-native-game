// The drop shadows' mask by blocks on the Wii U (2026-12-30, ports/wiiu/game/mrp_world_gx2.cpp RAC1_WIIU_SHADOWS_COARSE), drawn with
// mrp_shadow_dark.vert, twice: into a target a quarter as wide and as high, 1 in red where the mask has a pixel "inside"
// (mrp_shadow_dark.frag: red above green) among the 4 x 4 of the block; then from that one into a target of 8 x 8 blocks, where one of the
// block's four or of the twelve around them has. 0 there: the darkening's taps, within 3 pixels, are all 0. Four reads with a linear
// sampler between the source's texels, 4 x 4 of them: the mean of four counts, one alone a quarter of 1 / 255.
// v_par: one texel of the source in u and v.
#version 330 core
uniform sampler2D u_mask;
in vec4 v_par;
in vec2 v_uv;
out vec4 o_col;
float net(vec2 o) {
    vec4 t = texture(u_mask, v_uv + o * v_par.xy);
    return t.r - t.g;
}
void main() {
    float m = max(max(net(vec2(-1.0, -1.0)), net(vec2(1.0, -1.0))), max(net(vec2(-1.0, 1.0)), net(vec2(1.0, 1.0))));
    o_col = vec4(m > 0.0004 ? 1.0 : 0.0, 0.0, 0.0, 0.0);
}
