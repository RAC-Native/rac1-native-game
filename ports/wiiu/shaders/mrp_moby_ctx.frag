// The pixels of the mobys drawn with one context a moby (2026-12-26: mrp_moby_ctx.vert): mrp_moby_fast.frag's arithmetic with three inputs in
// place of nine and nothing chosen per pixel - the terms of the texture's word and of the batch from one block (mrp_moby_gx2.cpp
// moby_terms_cpu), kept from draw to draw while they do not change: the layer is the vertex's, so the draws of one texture array that follow
// one another are one. The mip mode is the build's: the GS's own level from Q (mode 0), or every mip by the derivatives (RAC1_EVERY_MIP, mode 1:
// what the graphics menu's full texture detail draws).
// Builds: mrp_moby_ctx, mrp_moby_ctx_noat (RAC1_NO_ALPHA_TEST: no discard), mrp_moby_ctx_mip, mrp_moby_ctx_mip_noat;
// mrp_moby_ctx_mod (RAC1_MODULATE: both of the last's, the texture times the colour alone - TFX MODULATE, TCC RGBA -, its level the GPU's own
// by the same derivatives, the most one the sampler's: 6 ALU groups in place of 17 and one texture instruction in place of three).
#version 330 core
#extension GL_ARB_shading_language_420pack : enable
noperspective in vec4 vColor;
noperspective in vec4 vStqF;
flat in float vLayer;
layout(std140, binding = 4) uniform MobyCtxPixel {
    vec4 uFogCol;  // rgb: FOGCOL / 255
    vec4 uFl;      // the fog's F = x x + y (1 / 255, 0 with FGE; 0, 1 without); the layer = the vertex's x z + w (1, 0; 0, the draw's own)
    vec4 vLod;     // A (2^L, 0 with LCM), K, min(MXL, the levels - 1) + 0.5; RAC1_EVERY_MIP: the bound array's width, height, the levels - 1
    vec4 vFnA;     // RGB's A, B, C, then tm
    vec4 vFnB;     // alpha's A, B, C, then ta
    vec4 vScl;     // RGB's S, alpha's S
    vec4 vAt;      // the alpha test's r, m, n, th (0, 0, 0, 0: every pixel kept)
};
uniform sampler2DArray uTex;
out vec4 FragColor;
#ifdef RAC1_MODULATE
void main() {
    float f = vStqF.w * uFl.x + uFl.y;  // (the GS's fogging, below)
    vec4 t = texture(uTex, vec3(vStqF.xy / vStqF.z, vLayer * uFl.z + uFl.w));
    vec4 o = clamp(t * vColor * (255.0 / 128.0), 0.0, 1.0);
    FragColor = vec4(o.rgb * f + uFogCol.rgb * (1.0 - f), min(o.a * (255.0 / 128.0), 1.0));
}
#else
void main() {
    vec4 c = vColor;
    vec2 st = vStqF.xy / vStqF.z;
#ifdef RAC1_EVERY_MIP
    vec2 ddx = dFdx(st * vLod.xy), ddy = dFdy(st * vLod.xy);
    float auto_lod = 0.5 * log2(max(max(dot(ddx, ddx), dot(ddy, ddy)), 1e-20));
    float lod = clamp(auto_lod, 0.0, vLod.z);
#else
    float l0 = log2(1.0 / max(abs(vStqF.z), 1e-20)) * vLod.x + vLod.y;
    float lod = floor(clamp(l0 + 0.5, 0.0, vLod.z));
#endif
    vec4 t = textureLod(uTex, vec3(st, vLayer * uFl.z + uFl.w), lod);
    t = t * vec4(vFnA.w) + vec4(vFnB.w);
    vec4 p = t * (vec4(vFnA.xxx, vFnB.x) + vec4(vFnA.yyy, vFnB.y) * c);
    vec4 o = p * vec4(vScl.xxx, vScl.y) + vec4(vFnA.zzz, vFnB.z) * c.a;
    o = clamp(o, 0.0, 1.0);
    float f = vStqF.w * uFl.x + uFl.y;  // the GS's fogging (PRIM FGE): Cv F + FOGCOL (1 - F)
    o.rgb = o.rgb * f + uFogCol.rgb * (1.0 - f);
#ifndef RAC1_NO_ALPHA_TEST
    float y = o.a * 255.0 - vAt.x;
    bool pass = y * vAt.y + abs(y) * vAt.z >= vAt.w;
    if (!pass) discard;
#endif
    FragColor = vec4(o.rgb, min(o.a * (255.0 / 128.0), 1.0));
}
#endif
