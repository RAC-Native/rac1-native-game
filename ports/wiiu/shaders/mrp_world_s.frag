// The MRP world's pixels on the Wii U, the packed build (2026-12-26, the GPU's pixels: ports/wiiu/PERFORMANCE.md): mrp_world_fast.frag's
// picture for the draws whose texture is on, MODULATE, with their colour interpolated and, when they test the alpha, GEQUAL - every tie,
// shrub and tfrag of the game but a few (the CPU gives the others to mrp_world_fast.frag's pair). Measured on the console (1080p, a layer
// of the screen): a pixel costs the larger of its inputs (0.237 ms each) and its ALU groups (0.118 ms each) - mrp_world_fast.frag's eight
// inputs 1.89 ms; here four and eight groups (mrp_world_s.glsl: the terms in one flat vec4).
// The same values as mrp_world_fast.frag's: t (k2 c) for the colour, the alpha t.a (k2 c.a) or (TCC off) c.a, the GS's level floor(clamp(
// 2^L (-log2 |q|) + K + 0.5, 0, the last level + 0.5)), the GS's fogging, the alpha's 0x80 as 1.
// Builds: RAC1_UNITS the merged draws' units (the unit in the layer's fraction: x / 32), RAC1_NO_ALPHA_TEST no discard.
#version 330 core
smooth in vec3 vStq;
noperspective in vec2 vQF;   // the GS's Q for the mip level, F / 255
noperspective in vec4 vColor;
flat in vec4 vLod;           // 2^L (0 with LCM), K + 0.5, +-(the last level + 0.5) (negative: TCC off), the layer + the unit / 32
#ifndef RAC1_NO_ALPHA_TEST
flat in vec2 vAt;            // AREF, 1 the alpha test on
#endif
uniform sampler2DArray uTex;
#ifdef RAC1_UNITS
uniform sampler2DArray uT1, uT2, uT3, uT4, uT5, uT6, uT7, uT8, uT9, uT10, uT11, uT12, uT13, uT14, uT15;
#endif
layout(std140) uniform WorldPixel {
    vec4 uFogCol;  // rgb: FOGCOL / 255 (the batch's)
    ivec4 uA;      // x: the alpha test's pass (1, 2), z: FGE (the batch's)
    ivec4 uB;      // x: 1 the texture by the triangle's unit (uTex unit 0, uT1..uT15), 0 uTex
};
#ifdef RAC1_UNITS
// a texture unit's array sampled (u 0..15, a float)
vec4 unit_lod(float u, vec3 c, float l) {
    vec4 t;
    if (u < 7.5) {
        if (u < 3.5) {
            if (u < 1.5) {
                if (u < 0.5) t = textureLod(uTex, c, l);
                else t = textureLod(uT1, c, l);
            } else {
                if (u < 2.5) t = textureLod(uT2, c, l);
                else t = textureLod(uT3, c, l);
            }
        } else {
            if (u < 5.5) {
                if (u < 4.5) t = textureLod(uT4, c, l);
                else t = textureLod(uT5, c, l);
            } else {
                if (u < 6.5) t = textureLod(uT6, c, l);
                else t = textureLod(uT7, c, l);
            }
        }
    } else {
        if (u < 11.5) {
            if (u < 9.5) {
                if (u < 8.5) t = textureLod(uT8, c, l);
                else t = textureLod(uT9, c, l);
            } else {
                if (u < 10.5) t = textureLod(uT10, c, l);
                else t = textureLod(uT11, c, l);
            }
        } else {
            if (u < 13.5) {
                if (u < 12.5) t = textureLod(uT12, c, l);
                else t = textureLod(uT13, c, l);
            } else {
                if (u < 14.5) t = textureLod(uT14, c, l);
                else t = textureLod(uT15, c, l);
            }
        }
    }
    return t;
}
#endif
out vec4 FragColor;
void main() {
    const float k2 = 255.0 / 128.0;
    vec3 c = vColor.rgb * k2;
    float am = vLod.z >= 0.0 ? vColor.a * k2 : 0.0, aa = vLod.z >= 0.0 ? 0.0 : vColor.a;
    float f = uA.z != 0 ? vQF.y : 1.0;
    vec3 fc = uFogCol.rgb * (1.0 - f);
    vec3 tc = vec3(vStq.xy / vStq.z, vLod.w);
    float level = floor(clamp(vLod.x * -log2(abs(vQF.x)) + vLod.y, 0.0, abs(vLod.z)));
#ifdef RAC1_UNITS
    vec4 t = unit_lod(fract(vLod.w) * 32.0, tc, level);
#else
    vec4 t = textureLod(uTex, tc, level);
#endif
    vec3 o = clamp(t.rgb * c, 0.0, 1.0);
    float a = t.a * am + aa;
#ifndef RAC1_NO_ALPHA_TEST
    bool pass = clamp(a, 0.0, 1.0) * 255.0 - vAt.x >= 0.0;
    if (vAt.y != 0.0 && pass == (uA.x == 2)) discard;
#endif
    FragColor = vec4(o * f + fc, clamp(a * k2, 0.0, 1.0));
}
