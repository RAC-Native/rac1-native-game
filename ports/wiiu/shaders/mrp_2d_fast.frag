// The MRP's 2D on the Wii U, the fast builds (2026-12-26): mrp_2d.frag's picture for the runs that are a colour or one texture's texels
// - no mip levels, no fogging, nothing of the screen read -, which are all of the HUD's and nearly all of the menus'. mrp_2d.frag chooses
// the GS's functions pixel by pixel, by branches; here the CPU gives them as terms (mrp_2d_gx2.cpp fast_terms) and the pixel's work is
// straight arithmetic:
//  - the GS's texture function as o = t (A + B c) + C c.a, per channel (uRgb's A, B, C for RGB, uAlpha's for alpha); without a texture
//    o = c;
//  - the alpha test as one comparison: y = a 255 - r, pass when y m + |y| n >= th (uAt: r, m, n, th by ATST);
//  - the alpha written: min(o.a s, 1), s 255 / 128 (the screen's, and what a blend reads: the GS's 0x80 as 1.0) or 1 (the GS's own, a
//    render target's).
// Builds (ports/wiiu/game/CMakeLists.txt, each with its own vertex shader, mrp_2d_fast.vert): RAC1_2D_TEX with a texture,
// RAC1_2D_CELL its coordinates kept inside a glyph's cell (vClamp, where its x <= z), RAC1_2D_AT with the alpha test.
#version 330 core
in vec4 vColor;
#ifdef RAC1_2D_TEX
in vec3 vTex;
uniform sampler2D uTexture;
#endif
#ifdef RAC1_2D_CELL
in vec4 vClamp;
#endif
layout(std140) uniform Fast2d {
    vec4 uRgb;    // A, B, C, 0
    vec4 uAlpha;  // A, B, C, s
    vec4 uAt;     // r, m, n, th
};
out vec4 FragColor;
void main() {
#ifdef RAC1_2D_TEX
    vec2 st = vTex.xy / vTex.z;
#ifdef RAC1_2D_CELL
    st = clamp(st, vClamp.xy, vClamp.zw);
#endif
    vec4 t = texture(uTexture, st);
    vec4 x = vec4(uRgb.xxx, uAlpha.x) + vec4(uRgb.yyy, uAlpha.y) * vColor;
    vec4 o = clamp(t * x + vec4(uRgb.zzz, uAlpha.z) * vColor.a, 0.0, 1.0);
#else
    vec4 o = clamp(vColor, 0.0, 1.0);
#endif
#ifdef RAC1_2D_AT
    float y = o.a * 255.0 - uAt.x;
    if (y * uAt.y + abs(y) * uAt.z < uAt.w) discard;
#endif
    FragColor = vec4(o.rgb, min(o.a * uAlpha.w, 1.0));
}
