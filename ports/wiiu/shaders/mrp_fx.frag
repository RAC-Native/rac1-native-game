// The effects' pixels on the Wii U (2026-12-26: particles, smoke, water, trails, shadows' marks): mrp_world_fast.frag's picture for a batch
// of one GS state. That shader takes the state as six flat inputs, and a pixel of the GPU's costs the larger of its inputs (1080p, a layer
// of the screen: 0.237 ms each) and its ALU groups (0.118 ms each): nine inputs, 2.1 ms a layer, and the effects are layers over layers.
// Here the state is a block's (mrp_world_gx2.cpp FxTerms, fast_terms_cpu's values): two inputs, three with the fogging.
// The same values as mrp_world_fast.frag's: the texture function as o = t (A + B c) + C c.a per channel, the GS's fogging, the alpha test
// (GEQUAL and GREATER alone: pass when a 255 - r >= th), the alpha's 0x80 as 1. The effects' textures have one level: level 0.
// Builds (ports/wiiu/game/CMakeLists.txt): RAC1_FX_TEX with a texture, RAC1_FX_FOG the fogging, RAC1_FX_AT the alpha test. The colour is
// interpolated: a flat triangle of three colours is not this shader's.
#version 330 core
#ifdef RAC1_FX_TEX
smooth in vec3 vStq;
uniform sampler2DArray uTex;
#endif
noperspective in vec4 vColor;
#ifdef RAC1_FX_FOG
noperspective in float vFog;
#endif
layout(std140) uniform FxTerms {
    vec4 uRgb;    // A, B, C, 0
    vec4 uAlpha;  // A, B, C, 0
    vec4 uAt;     // r, 1, 0, th
    vec4 uFog;    // FOGCOL / 255, 0
};
out vec4 FragColor;
void main() {
    const float k2 = 255.0 / 128.0;
#ifdef RAC1_FX_TEX
    vec4 t = textureLod(uTex, vec3(vStq.xy / vStq.z, 0.0), 0.0);
    vec4 x = vec4(uRgb.xxx, uAlpha.x) + vec4(uRgb.yyy, uAlpha.y) * vColor;
    vec4 o = clamp(t * x + vec4(uRgb.zzz, uAlpha.z) * vColor.a, 0.0, 1.0);
#else
    vec4 o = clamp(vColor, 0.0, 1.0);
#endif
#ifdef RAC1_FX_FOG
    o.rgb = o.rgb * vFog + uFog.rgb * (1.0 - vFog);
#endif
#ifdef RAC1_FX_AT
    if (o.a * 255.0 - uAt.x < uAt.w) discard;
#endif
    FragColor = vec4(o.rgb, clamp(o.a * k2, 0.0, 1.0));
}
