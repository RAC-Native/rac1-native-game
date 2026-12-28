// The packed world pixel shader's per-draw terms (mrp_world_s.frag; 2026-12-26, the GPU's pixels): mrp_world_fast.glsl's decoding for the
// draws the packed pair takes - the texture on, MODULATE, the colour interpolated, the alpha test GEQUAL when on (the CPU gives the others
// to the fast pair) - in one flat output (two with the alpha test) instead of six. On Latte a pixel's rate is that of its interpolated
// inputs (~4 clocks a quad each) or of its ALU groups (~2), the larger: four inputs and eight groups cost half of eight inputs.
// Put by variant.cmake where a vertex shader built with RAC1_PACKED has "#pragma rac1_include mrp_world_s.glsl".
noperspective out vec2 vQF;  // the GS's Q for the mip level, F / 255
flat out vec4 vLod;          // 2^L (0 with LCM), K + 0.5, min(MXL, the texture's levels - 1) + 0.5 - negative: TCC off, the alpha the
                             // colour's -, the layer + the texture unit / 32 (the array's layer is rounded: the unit is below half)
#ifndef RAC1_NO_ALPHA_TEST
flat out vec2 vAt;           // AREF, 1 the alpha test on
#endif
// orig: (host) mrp_world_fast.glsl's fast_terms for the packed pair's draws (the same arguments)
void fast_terms(uint w, uint layer, uint fl, float lodq, float fog) {
    vQF = vec2(lodq, fog * (1.0 / 255.0));
    int mips1 = int((w >> 22) & 7u);
    int mxl = int((w >> 4) & 7u);
    uint L = (w >> 8) & 3u;
    float K = float((int(w >> 10) << 20) >> 20) * (1.0 / 16.0);
    float last = float(min(mxl, mips1)) + 0.5;
    vLod = vec4(((w >> 7) & 1u) != 0u ? 0.0 : float(1u << L), K + 0.5, ((w >> 3) & 1u) != 0u ? last : -last,
                float(layer) + float((fl >> 16) & 15u) * (1.0 / 32.0));
#ifndef RAC1_NO_ALPHA_TEST
    vAt = vec2(float((fl >> 8) & 0xffu), float((fl >> 3) & 1u));
#endif
}
