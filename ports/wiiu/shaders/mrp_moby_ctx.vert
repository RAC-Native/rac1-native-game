// The MRP's mobys on the Wii U with one context a moby (2026-12-26, the GPU's vertices: ports/wiiu/game/mrp_moby_gx2.cpp, RAC1_WIIU_MOBY_CTX):
// mrp_moby.vert's picture, its arithmetic step by step, with what does not change from a vertex to the next left to the CPU:
//  - a vertex has one matrix, whatever its joints: the blends of two / three made once a moby (rounded as this shader's sums were), the
//    joint's own copied; a matrix is three rows of four - (R0, Tx), (R1, Ty), (R2, Tz) -, their first one's place in the vertex;
//  - its normal is in the vertex (the table's products), its texture's layer too (mrp_moby_ctx.frag);
//  - the colour step in floats: the light row 7 is 65536 + a byte / 128, the sum of the lights on it stays below 65536 + 256 and none is
//    negative (the CPU looks at each moby's lights first and draws the others with mrp_moby.vert): the low 16 bits of the sum, which the
//    EE's program multiplies by the colour's byte, are (sum - 65536) x 128. 65536 comes from the block: written here as a constant, the
//    compiler takes it off the light row before the sum and the sum's rounding to 1 / 128 is lost;
//  - the position kept to its low 16 bits as there, from the truncated value: a multiple of 65536 taken off, exact;
//  - ((2026-12-27) a vertex whose STQ takes another slot's Q too) that factor, times B+292 x, is a row of the moby's block after the matrices,
//    made by the CPU once a moby from the slot's position; the last row is every other vertex's, without one;
//  - one block for the moby (256 bytes), one for its matrices, at places mrp_moby.vert's do not use: both programs' stay bound while the
//    draws go from the one to the other.
// The order of the statements and the blocks' places are the ones that compile into the fewest groups. Not here: the VU1's own projection, the
// testing modes - mrp_moby.vert's.
#version 330 core
#extension GL_ARB_shading_language_420pack : enable
layout(location = 0) in vec4 aPos;   // s16 x, y, z; the texture's layer
layout(location = 1) in vec4 aRgba;  // bytes
layout(location = 2) in vec2 aUv;    // s16
layout(location = 3) in vec4 aNorm;  // the normal; an integer's bits: its matrix's first row in MobyMats, its second factor's above bit 16
layout(std140, binding = 13) uniform MobyCtx {
    vec4 cClip[4];   // model -> clip (columns)
    vec4 cW;         // the VU1 rows' w: R0, R1, R2, T
    vec4 cLight[7];  // the skinning record's rows 0..6, the last one -|row|; [0].w, [1].w: the integers 1, 2
    vec4 cTint;      // its row 7's x, y, z; its w's byte / 128
    vec4 cAdd;       // the sub-mesh colour / 255, 0 without
    vec4 cMisc;      // (B+292 x); the fog = w y + z, at least w
    vec4 cMisc2;     // (B+292 x / 4096); 1 / 255, 0 with the sub-mesh colour; 65536
};
layout(std140, binding = 14) uniform MobyMats {
    vec4 M[4095];  // (mrpm::kCtxRows: what 64 KB of a block hold)
};
noperspective out vec4 vColor;
noperspective out vec4 vStqF;  // S, T, Q; the XYZF2's F byte
flat out float vLayer;
void main() {
    uint bq = floatBitsToUint(aNorm.w);
    int b = int(bq & 0xffffu);
    vec4 m0 = M[b], m1 = M[b + floatBitsToInt(cLight[0].w)], m2 = M[b + floatBitsToInt(cLight[1].w)];
    vec4 mq = M[bq >> 16u];  // Q x w, the same / 4096
    vec3 sq = vec3(aUv * mq.y, mq.x);
    // the position: ((R0 x + R1 y) + R2 z) + T
    vec3 a = m0.xyz * aPos.x;
    a = a + m1.xyz * aPos.y;
    a = a + m2.xyz * aPos.z;
    a = a + vec3(m0.w, m1.w, m2.w);
    // the lighting (mrp_moby.vert's)
    vec3 n = m0.xyz * aNorm.x;
    n = n + m1.xyz * aNorm.y;
    n = n + m2.xyz * aNorm.z;
    vLayer = aPos.w;
    vec3 d = cLight[0].xyz * n.x;
    d = d + cLight[1].xyz * n.y;
    d = d + cLight[2].xyz * n.z;
    d = max(d, d * cLight[6].xyz);
    vec3 l = cLight[3].xyz * d.x;
    l = l + cLight[4].xyz * d.y;
    l = l + cLight[5].xyz * d.z;
    float len2 = n.x * n.x + n.y * n.y;
    len2 = len2 + n.z * n.z;
    float qn = 1.0 / sqrt(max(len2, 1.17549435e-38));
    // ... truncated, then its low 16 bits with their sign: k the nearest multiple of 65536 (the half up), the difference exact in a float
    vec3 q = trunc(a);
    vec3 lc = l * qn + cTint.xyz;
    vec4 u = vec4(lc - vec3(cMisc2.z), cTint.w);
    vec3 k = floor(q * (1.0 / 65536.0) + 0.5);
    q = q - k * 65536.0;
    // the colour: h x the byte >> 7, saturated to an s16 before the shift: at most 255
    vColor = clamp(floor(u * aRgba) * cMisc2.y + cAdd, 0.0, 1.0);
    // the VU1 program's w, Q, STQ x Q and fog
    float pw = cW.w;
    pw = pw + cW.x * q.x;
    pw = pw + cW.y * q.y;
    pw = pw + cW.z * q.z;
    float r = 1.0 / pw;
    gl_Position = mat4(cClip[0], cClip[1], cClip[2], cClip[3]) * vec4(q, 1.0);
    vStqF = vec4(sq * r, floor(min(max(pw * cMisc.y + cMisc.z, cMisc.w), 255.0)));
}
