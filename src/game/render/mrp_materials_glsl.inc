// The surface materials' GLSL (docs/materials.md), spliced at the end of RAC1_SHADOW_FS (mrp_lighting.h): the lighting's variants
// (SH_POINTS: the world; SH_SPLIT: the mobys) only, but for the lights' aim (sh_aim: every variant). RAC1_NATURE_VS: the world's vertex
// shaders' grass shells (mrp_world_renderer.cpp). tools/gen_vk_shaders.py reads both for Vulkan: one text for the two.
#define RAC1_MATERIALS_FS \
    "/* a light's aim (\"aim\" in an emit line, docs/lighting.md): 1 every way (w 0, the lights without it: their light as before, bit for bit),\n"      \
    "   else the cone around its direction (w its cosine + 2), its edge softened over the cone's inner 40 %; l the unit vector to the light */\n"        \
    "#ifndef VULKAN\n"                                                                                                                                   \
    "uniform vec4 uPtAim[96];\n"                                                                                                                         \
    "#endif\n"                                                                                                                                           \
    "float sh_aim(int i, vec3 l) {\n"                                                                                                                    \
    "    vec4 a = uPtAim[i];\n"                                                                                                                          \
    "    if (a.w == 0.0) return 1.0;\n"                                                                                                                  \
    "    float c = a.w - 2.0;\n"                                                                                                                         \
    "    return smoothstep(c, c + (1.0 - c) * 0.4, dot(-l, a.xyz));\n"                                                                                   \
    "}\n"                                                                                                                                                \
    "#if defined(SH_POINTS) || defined(SH_SPLIT)\n"                                                                                                      \
    "/* the surface materials (docs/materials.md): a slot's type in uEmis[s].z, its parameters (the defaults filled in) in uMat[s].xyz */\n"             \
    "/* a cell's random value in [0, 1): integer arithmetic on the point (16ths of a unit: the callers' points are whole cells and their\n"              \
    "   offsets), exact on every GPU - the floating-point hash it replaces lost its low bits differently per driver (radeonsi's OpenGL\n"                \
    "   and RADV's Vulkan put the puddles in different places) */\n"                                                                                     \
    "float sm_hash(vec2 p) {\n"                                                                                                                          \
    "    uvec2 c = uvec2(ivec2(floor(p * 16.0)));\n"                                                                                                     \
    "    uint h = c.x * 0x8da6b343u ^ c.y * 0xd8163841u;\n"                                                                                              \
    "    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;\n"                                                                \
    "    return float(h >> 8) * (1.0 / 16777216.0);\n"                                                                                                   \
    "}\n"                                                                                                                                                \
    "float sm_noise(vec2 p) {\n"                                                                                                                         \
    "    vec2 i = floor(p), f = fract(p);\n"                                                                                                             \
    "    vec2 u = f * f * (3.0 - 2.0 * f);\n"                                                                                                            \
    "    return mix(mix(sm_hash(i), sm_hash(i + vec2(1.0, 0.0)), u.x), mix(sm_hash(i + vec2(0.0, 1.0)), sm_hash(i + vec2(1.0, 1.0)), u.x), u.y);\n"      \
    "}\n"                                                                                                                                                \
    "/* the options (uMat[255]): z Grass (x, y unused); w 1 when the picture of the 3D is this frame's (the seas drawn after it) */\n"                   \
    "int sm_type(uint s) {\n"                                                                                                                            \
    "    if (s == 0u || uShOn == 0 || uShPass != 0 || uEmis[s].w > 0.0) return 0;\n"                                                                     \
    "    int ty = int(uEmis[s].z + 0.5);\n"                                                                                                              \
    "    if (ty == 8) return uMat[255].z > 0.0 ? ty : 0;  /* grass: its own option */\n"                                                                 \
    "    if (uMat[0].x == 0.0) return 0;\n"                                                                                                              \
    "    return ty;\n"                                                                                                                                   \
    "}\n"                                                                                                                                                \
    "/* lava, mud, quicksand: the texture pushed slowly to and fro by broad waves across the world (bounded: the texture's wrap left alone) */\n"        \
    "vec2 sh_mat_uv(vec2 st, uint s) {\n"                                                                                                                \
    "    int ty = sm_type(s);\n"                                                                                                                         \
    "    if (ty != 4 && ty != 6 && ty != 7) return st;\n"                                                                                                \
    "    float flow = ty == 4 ? 1.0 : ty == 6 ? uMat[s].y : uMat[s].x;\n"                                                                                \
    "    float t = uMat[0].y * (ty == 4 ? 1.0 : 0.3);\n"                                                                                                 \
    "    vec2 p = vShWorld.xy;\n"                                                                                                                        \
    "    vec2 d = vec2(sin(p.y * 0.21 + t * 0.6) + 0.5 * sin(p.x * 0.37 - t * 0.43), cos(p.x * 0.19 + t * 0.5) + 0.5 * cos(p.y * 0.31 + t * 0.71));\n"   \
    "    return st + d * ((ty == 4 ? 0.02 : 0.012) * flow);\n"                                                                                           \
    "}\n"                                                                                                                                                \
    "/* three crossing wave trains (the height's gradient in world x, y; z is up), on the faces turned up */\n"                                          \
    "vec3 sm_waves(vec3 n, vec3 P, float amt, float t) {\n"                                                                                              \
    "    vec2 d1 = vec2(0.8, 0.6), d2 = vec2(-0.447, 0.894), d3 = vec2(0.196, -0.981);\n"                                                                \
    "    vec2 g = d1 * (0.065 * cos(dot(d1, P.xy) * 1.3 + t * 1.7));\n"                                                                                  \
    "    g += d2 * (0.063 * cos(dot(d2, P.xy) * 2.1 - t * 2.3));\n"                                                                                      \
    "    g += d3 * (0.055 * cos(dot(d3, P.xy) * 3.7 + t * 3.1));\n"                                                                                      \
    "    g += vec2(sm_noise(P.xy * 2.3 + t * 0.6) - 0.5, sm_noise(P.xy * 2.3 - t * 0.5 + 9.1) - 0.5) * 0.12;\n"                                          \
    "    return normalize(n - vec3(g, 0.0) * (amt * smoothstep(0.3, 0.7, n.z)));\n"                                                                      \
    "}\n"                                                                                                                                                \
    "/* the same waves seen by a pixel covering px world units of the water (the point's fwidth): each train - and the noise - faded where it is\n"      \
    "   finer than about three pixels a wave (gone at two: past it a train only sparkles from one frame to the next as it scrolls, far away and at\n"    \
    "   grazing angles); .w the share of the waves' slope faded (the glint widened by it, so that the far water keeps a soft sheen, not a sparkle) */\n" \
    "vec4 sm_waves_aa(vec3 n, vec3 P, float amt, float t, float px) {\n"                                                                                 \
    "    vec2 d1 = vec2(0.8, 0.6), d2 = vec2(-0.447, 0.894), d3 = vec2(0.196, -0.981);\n"                                                                \
    "    /* (cycles a unit: 1.3, 2.1, 3.7 radians / 2 pi; the noise's 2.3 cells a unit) */\n"                                                            \
    "    vec4 w = 1.0 - smoothstep(vec4(0.15), vec4(0.45), px * vec4(0.207, 0.334, 0.589, 1.15));\n"                                                     \
    "    vec2 g = d1 * (0.065 * w.x * cos(dot(d1, P.xy) * 1.3 + t * 1.7));\n"                                                                            \
    "    g += d2 * (0.063 * w.y * cos(dot(d2, P.xy) * 2.1 - t * 2.3));\n"                                                                                \
    "    g += d3 * (0.055 * w.z * cos(dot(d3, P.xy) * 3.7 + t * 3.1));\n"                                                                                \
    "    if (w.w > 0.0) g += vec2(sm_noise(P.xy * 2.3 + t * 0.6) - 0.5, sm_noise(P.xy * 2.3 - t * 0.5 + 9.1) - 0.5) * (0.12 * w.w);\n"                   \
    "    float lost = 1.0 - dot(w, vec4(0.065, 0.063, 0.055, 0.035)) / 0.218;\n"                                                                         \
    "    return vec4(normalize(n - vec3(g, 0.0) * (amt * smoothstep(0.3, 0.7, n.z))), lost);\n"                                                          \
    "}\n"                                                                                                                                                \
    "/* the sky (the ambient particles' sky grid, docs/particles.md, Under a roof): 1 under the open sky, 0 under a roof - the rain's rings\n"           \
    "   only where it rains. Its window's heights, then a row: x, y its corner, the squares' size, 1 when on (no texture: 1) */\n"                       \
    "#ifdef VULKAN\n"                                                                                                                                    \
    "layout(set = 1, binding = 6) uniform sampler2D uMatSky;\n"                                                                                          \
    "#else\n"                                                                                                                                            \
    "layout(binding = 30) uniform sampler2D uMatSky;\n"                                                                                                  \
    "#endif\n"                                                                                                                                           \
    "float sm_sky(vec3 p) {\n"                                                                                                                           \
    "    ivec2 n = textureSize(uMatSky, 0);\n"                                                                                                           \
    "    if (n.y < 2) return 1.0;\n"                                                                                                                     \
    "    n.y -= 1;\n"                                                                                                                                    \
    "    vec4 w = vec4(texelFetch(uMatSky, ivec2(0, n.y), 0).r, texelFetch(uMatSky, ivec2(1, n.y), 0).r, texelFetch(uMatSky, ivec2(2, n.y), 0).r,\n"     \
    "                  texelFetch(uMatSky, ivec2(3, n.y), 0).r);\n"                                                                                      \
    "    if (w.w < 0.5 || w.z <= 0.0) return 1.0;\n"                                                                                                     \
    "    vec2 g = (p.xy - w.xy) / w.z - 0.5;\n"                                                                                                          \
    "    ivec2 i0 = ivec2(floor(g));\n"                                                                                                                  \
    "    vec2 f = g - vec2(i0);\n"                                                                                                                       \
    "    vec4 o;\n"                                                                                                                                      \
    "    for (int k = 0; k < 4; ++k) {\n"                                                                                                                \
    "        ivec2 c = i0 + ivec2(k & 1, k >> 1);\n"                                                                                                     \
    "        float h = (any(lessThan(c, ivec2(0))) || any(greaterThanEqual(c, n))) ? -1.0e6 : texelFetch(uMatSky, c, 0).r;\n"                            \
    "        o[k] = smoothstep(h - 0.25, h + 0.25, p.z + 0.75);\n"                                                                                       \
    "    }\n"                                                                                                                                            \
    "    return mix(mix(o.x, o.y, f.x), mix(o.z, o.w, f.x), f.y);\n"                                                                                     \
    "}\n"                                                                                                                                                \
    "/* rain: rings spreading from random points, two layers of cells */\n"                                                                              \
    "vec3 sm_rain(vec3 n, vec3 P, float t, float k) {\n"                                                                                                 \
    "    vec2 g = vec2(0.0);\n"                                                                                                                          \
    "    for (int l = 0; l < 2; ++l) {\n"                                                                                                                \
    "        vec2 q = P.xy * 1.6 + vec2(float(l) * 0.37, float(l) * 0.71);\n"                                                                            \
    "        vec2 c = floor(q);\n"                                                                                                                       \
    "        float ph = fract(t * 0.9 + sm_hash(c + float(l) * 17.0));\n"                                                                                \
    "        vec2 v = q - (c + 0.25 + 0.5 * vec2(sm_hash(c + 3.1), sm_hash(c + 7.7)));\n"                                                                \
    "        float d = length(v);\n"                                                                                                                     \
    "        float x = (d - ph * 0.6) * 18.0;\n"                                                                                                         \
    "        g += (d > 1e-4 ? v / d : vec2(0.0)) * (cos(x * 3.0) * exp(-x * x) * (1.0 - ph) * 0.6);\n"                                                   \
    "    }\n"                                                                                                                                            \
    "    return normalize(n - vec3(g, 0.0) * (k * smoothstep(0.6, 0.9, n.z)));\n"                                                                        \
    "}\n"                                                                                                                                                \
    "/* the specular of the sun (where it is not in shadow) and of the point lights of the pixel's tile: Blinn-Phong with an exponent from a\n"          \
    "   GGX-like roughness, energy-normalised, Schlick's Fresnel */\n"                                                                                   \
    "vec3 sm_spec(vec3 N, vec3 V, float rough, vec3 F0) {\n"                                                                                             \
    "    float r = clamp(rough, 0.03, 1.0);\n"                                                                                                           \
    "    float pw = clamp(2.0 / (r * r * r * r) - 2.0, 1.0, 4096.0);\n"                                                                                  \
    "    float norm = (pw + 8.0) / 25.1327;\n"                                                                                                           \
    "    vec3 sum = vec3(0.0);\n"                                                                                                                        \
    "    if (uShKey.w >= 0.0 && uShSunK > 0.0) {\n"                                                                                                      \
    "        vec3 H = normalize(uShSun + V);\n"                                                                                                          \
    "        float ndl = max(dot(N, uShSun), 0.0), ndh = max(dot(N, H), 0.0), vdh = max(dot(V, H), 0.0);\n"                                              \
    "        float vis = clamp(1.0 - (1.0 - sh_vis) / max(uShStrength, 0.01), 0.0, 1.0);\n"                                                              \
    "        vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);\n"                                                                                          \
    "        sum += uShKey.rgb * (255.0 / 128.0) * (uShSunK * vis * norm * pow(ndh, pw) * ndl) * F;\n"                                                   \
    "    }\n"                                                                                                                                            \
    "    if (uPtN > 0) {\n"                                                                                                                              \
    "        vec4 cp = uPtVP * vec4(vShWorld, 1.0);\n"                                                                                                   \
    "        ivec2 ts = textureSize(uPtTiles, 0);\n"                                                                                                     \
    "        vec2 t01 = cp.w > 0.0 ? cp.xy / cp.w * 0.5 + 0.5 : vec2(0.5);\n"                                                                            \
    "        uvec4 m = texelFetch(uPtTiles, clamp(ivec2(floor(t01 * vec2(ts))), ivec2(0), ts - 1), 0);\n"                                                \
    "        while ((m.x | m.y | m.z) != 0u) {\n"                                                                                                        \
    "            int i;\n"                                                                                                                               \
    "            if (m.x != 0u) { i = findLSB(m.x); m.x &= m.x - 1u; }\n"                                                                                \
    "            else if (m.y != 0u) { i = 32 + findLSB(m.y); m.y &= m.y - 1u; }\n"                                                                      \
    "            else { i = 64 + findLSB(m.z); m.z &= m.z - 1u; }\n"                                                                                     \
    "            if (i >= uPtN) break;\n"                                                                                                                \
    "            vec3 L = uPtPos[i].xyz - vShWorld;\n"                                                                                                   \
    "            float rr = uPtPos[i].w, d2 = dot(L, L);\n"                                                                                              \
    "            if (d2 >= rr * rr || d2 <= 0.0) continue;\n"                                                                                            \
    "            float inv_d = inversesqrt(d2);\n"                                                                                                       \
    "            L *= inv_d;\n"                                                                                                                          \
    "            float ndl = dot(N, L);\n"                                                                                                               \
    "            if (ndl <= 0.0) continue;\n"                                                                                                            \
    "            float att = (1.0 - d2 * inv_d / rr) * sh_aim(i, L);\n"                                                                                  \
    "            vec3 H = normalize(L + V);\n"                                                                                                           \
    "            float ndh = max(dot(N, H), 0.0), vdh = max(dot(V, H), 0.0);\n"                                                                          \
    "            vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);\n"                                                                                      \
    "            sum += uPtCol[i].rgb * (0.5 * att * att * norm * pow(ndh, pw) * ndl) * F;\n"                                                            \
    "        }\n"                                                                                                                                        \
    "    }\n"                                                                                                                                            \
    "    return sum;\n"                                                                                                                                  \
    "}\n"                                                                                                                                                \
    "/* what a reflection sees where nothing is found: the level's sky above, its shade below, softer with the roughness */\n"                           \
    "vec3 sm_env(vec3 R, float rough) {\n"                                                                                                               \
    "    float up = clamp(R.z * (2.0 - rough) + 0.25, 0.0, 1.0);\n"                                                                                      \
    "    return uSsrSky.rgb * mix(0.3, 1.0, up * up * (3.0 - 2.0 * up));\n"                                                                              \
    "}\n"                                                                                                                                                \
    "/* High: the reflection from the last frame's picture (its depth marched along the ray in world space, reprojected with its own view;\n"            \
    "   the first step behind the picture's surface refined by halves); `miss` where the ray leaves the picture or passes behind an object */\n"         \
    "float sm_ssr_dz(vec3 q, out vec2 uv) {\n"                                                                                                           \
    "    vec4 c = uSsrVP * vec4(q, 1.0);\n"                                                                                                              \
    "    uv = c.w > 0.01 ? c.xy / c.w * 0.5 + 0.5 : vec2(-1.0);\n"                                                                                       \
    "    if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) return -1e9;\n"                                                                       \
    "    float d = textureLod(uSsrDepth, uv, 0.0).r;\n"                                                                                                  \
    "    if (d >= 1.0) return -1e9;\n"                                                                                                                   \
    "    return c.w - uSsrZ.y / ((d * 2.0 - 1.0) - uSsrZ.x);  /* > 0: the ray behind the picture's surface (clip w: the depth along the view) */\n"      \
    "}\n"                                                                                                                                                \
    "/* `metal`: the hit kept only where the ray passes within some 0.2 units of the old picture's surface, faded out by twice that (the\n"              \
    "   puddles' and the water's test - 0.3 + 5 % of the distance, faded to three times it - took rays passing well behind an object as hits:\n"         \
    "   on a polished metal the mirror smeared and jumped from frame to frame, #102 batch 1); `blur` (0 sharp, 1) spreads the picture read */\n"         \
    "vec3 sm_ssr(vec3 P, vec3 R, vec3 miss, float blur, bool metal) {\n"                                                                                 \
    "    if (uMat[0].x < 1.5 || uMat[0].w == 0.0) return miss;\n"                                                                                        \
    "    float t0 = 0.0, t = 0.2;\n"                                                                                                                     \
    "    vec2 uv;\n"                                                                                                                                     \
    "    for (int i = 0; i < 24; ++i) {\n"                                                                                                               \
    "        float dz = sm_ssr_dz(P + R * t, uv);\n"                                                                                                     \
    "        if (uv.x < 0.0) return miss;\n"                                                                                                             \
    "        if (dz > 0.0) {\n"                                                                                                                          \
    "            for (int k = 0; k < 5; ++k) {\n"                                                                                                        \
    "                float tm = 0.5 * (t0 + t);\n"                                                                                                       \
    "                if (sm_ssr_dz(P + R * tm, uv) > 0.0) t = tm;\n"                                                                                     \
    "                else t0 = tm;\n"                                                                                                                    \
    "            }\n"                                                                                                                                    \
    "            dz = sm_ssr_dz(P + R * t, uv);\n"                                                                                                       \
    "            if (uv.x < 0.0) return miss;\n"                                                                                                         \
    "            float th = metal ? 0.15 + 0.02 * t : 0.3 + 0.05 * t;  /* (behind an object rather than on its surface: faded out, not cut) */\n"        \
    "            vec2 e = smoothstep(vec2(0.0), vec2(0.08), uv) * smoothstep(vec2(0.0), vec2(0.08), 1.0 - uv);\n"                                        \
    "            vec3 col = textureLod(uSsrCol, uv, 0.0).rgb;\n"                                                                                         \
    "            if (blur > 0.0) {  /* four more taps around the hit, farther apart the rougher and the longer the ray */\n"                             \
    "                float r = blur * clamp(0.004 * t, 0.001, 0.012);\n"                                                                                 \
    "                col = (col + textureLod(uSsrCol, clamp(uv + vec2(r, 0.0), 0.0, 1.0), 0.0).rgb + textureLod(uSsrCol, clamp(uv - vec2(r, 0.0), 0.0, 1.0), 0.0).rgb\n" \
    "                       + textureLod(uSsrCol, clamp(uv + vec2(0.0, r), 0.0, 1.0), 0.0).rgb + textureLod(uSsrCol, clamp(uv - vec2(0.0, r), 0.0, 1.0), 0.0).rgb) * 0.2;\n" \
    "            }\n"                                                                                                                                    \
    "            return mix(miss, col, e.x * e.y * (1.0 - smoothstep(th, (metal ? 2.0 : 3.0) * th, dz)));\n"                                             \
    "        }\n"                                                                                                                                        \
    "        t0 = t;\n"                                                                                                                                  \
    "        t = t * 1.25 + 0.15;\n"                                                                                                                     \
    "    }\n"                                                                                                                                            \
    "    return miss;\n"                                                                                                                                 \
    "}\n"                                                                                                                                                \
    "/* Options > Graphics > Water Reflections (mrp_reflect.cpp): the water's reflection, the screen's last picture no more (it broke as soon\n"          \
    "   as the camera moved: a hole under Ratchet and every object in front of the water, flashing - Daino at Rilgar's harbour). uMat2[253]: x\n"         \
    "   1 Low (the cube map alone), 2 Medium (the planar view, the cube map where it has nothing; + 8: RAC1_REFLECT_DEBUG), y the planar\n"               \
    "   view's water height, z 1 when the planar view is this frame's, w 1 when the cube map is made; uMat2[254] the 3D's rectangle in the\n"             \
    "   framebuffer (x, y, 1 / w, 1 / h) */\n"                                                                                                            \
    "#ifdef VULKAN\n"                                                                                                                                     \
    "layout(set = 1, binding = 8) uniform sampler2D uReflPlanar;\n"                                                                                       \
    "layout(set = 1, binding = 9) uniform sampler2DArray uReflCube;\n"                                                                                    \
    "#else\n"                                                                                                                                             \
    "layout(binding = 22) uniform sampler2D uReflPlanar;\n"                                                                                               \
    "layout(binding = 23) uniform sampler2DArray uReflCube;\n"                                                                                            \
    "#endif\n"                                                                                                                                            \
    "vec3 sm_refl_dbg = vec3(-1.0);\n"                                                                                                                    \
    "/* the cube map along R: its six faces are layers 0..5 (+x, -x, +y, -y, +z, -z; from `base`: the probe's first, uMat2[251].x, or the sky's, .y), each drawn looking along its axis F with the up U (z; y\n"          \
    "   for the faces up and down) as glm::lookAt makes the view, through a square projection of 90 degrees; alpha 0 where no view drew */\n"             \
    "vec4 sm_refl_cube(vec3 R, float base) {\n"                                                                                                                       \
    "    vec3 a = abs(R), F, U;\n"                                                                                                                        \
    "    float layer;\n"                                                                                                                                  \
    "    if (a.x >= a.y && a.x >= a.z) { F = vec3(sign(R.x), 0.0, 0.0); U = vec3(0.0, 0.0, 1.0); layer = R.x > 0.0 ? 0.0 : 1.0; }\n"                      \
    "    else if (a.y >= a.z) { F = vec3(0.0, sign(R.y), 0.0); U = vec3(0.0, 0.0, 1.0); layer = R.y > 0.0 ? 2.0 : 3.0; }\n"                               \
    "    else { F = vec3(0.0, 0.0, sign(R.z)); U = vec3(0.0, 1.0, 0.0); layer = R.z > 0.0 ? 4.0 : 5.0; }\n"                                               \
    "    vec3 Rt = normalize(cross(F, U)), Up = cross(Rt, F);\n"                                                                                          \
    "    vec2 uv = vec2(dot(R, Rt), dot(R, Up)) / max(dot(R, F), 1e-4) * 0.5 + 0.5;\n"                                                                    \
    "    return textureLod(uReflCube, vec3(clamp(uv, vec2(0.0), vec2(1.0)), layer + base), 0.0);\n"                                                              \
    "}\n"                                                                                                                                                 \
    "/* the sky's own faces along R, alpha what they hold: their alpha is not that (the sky's layers are blended over each other, the\n" \
    "   last one's alpha left in the face: 0 over the lower sky, the horizon's haze, and between the clouds), so whatever was drawn there -\n" \
    "   anything but the faces' cleared black - counts as held. Read by its alpha, the far sea, which mirrors the sky just above the\n" \
    "   horizon, took `miss` (the sea's own dark environment colour) wherever the probe had nothing: a flat dark patchwork on Low, where\n" \
    "   Medium's planar view shows the sky. Low's alone: Medium's fallback is read as it was, and the trace's misses too (its far sea,\n" \
    "   bright, flickered more where the half-resolution reflection's edges meet the sky) */\n" \
    "vec4 sm_refl_sky(vec3 R, float base) {\n" \
    "    vec4 s = sm_refl_cube(R, base);\n" \
    "    return vec4(s.rgb, max(s.a, smoothstep(0.0, 0.03, max(s.r, max(s.g, s.b)))));\n" \
    "}\n" \
    "/* the probe's direction for the ray from P along R: where it meets the sphere of uMat2[252].w around the probe (uMat2[252].xyz) -\n"   \
    "   the scenery taken as lying there, so it stays put on the water as the camera moves; R itself outside the sphere */\n"                   \
    "vec3 sm_refl_probe(vec3 P, vec3 R) {\n"                                                                                                     \
    "    vec4 q = uMat2[252];\n"                                                                                                                 \
    "    vec3 o = P - q.xyz;\n"                                                                                                                  \
    "    float b = dot(o, R), c = dot(o, o) - q.w * q.w;\n"                                                                                      \
    "    if (q.w <= 0.0 || c >= 0.0) return R;\n"                                                                                               \
    "    return o + (sqrt(b * b - c) - b) * R;\n"                                                                                               \
    "}\n"                                                                                                                                       \
    "/* how much of the probe a water point at P may take: none past its sphere. There the ray is read from the probe as it is, and the\n" \
    "   probe's few rows around its horizon - the islands' and the shores' silhouettes, seen from 6 units above the water - were spread\n" \
    "   over the whole far sea (whose reflected rays all rise by a hair): flat bands of the islands' colours with stepped edges, the\n" \
    "   cube's texels magnified many times, where Medium shows the sky. Scenery there lies nearer the probe than the point itself: no\n" \
    "   reflection of it can reach the point */\n" \
    "float sm_refl_probe_w(vec3 P) {\n" \
    "    vec4 q = uMat2[252];\n" \
    "    return q.w <= 0.0 ? 1.0 : 1.0 - smoothstep(0.75, 1.0, length(P - q.xyz) / q.w);\n" \
    "}\n" \
    "#ifdef RAC1_RT\n"                                                                                                                                                    \
    "/* RAC1_RT=1 (testing, ray tracing: mrp_rt.h; the seas' Vulkan variant alone): the reflection's ray traced through the level's static\n"                                                                                                                                                    \
    "   world (ties, shrubs, tfrags at their finest; High (RT): the frame's mobys too) from the water along the reflection of a gentle normal. uRtMode: bit 0 on;\n"                                                                                                                                                    \
    "   bits 1..3 RAC1_RT_DEBUG (1 where the colour comes from: green the picture, red the hit's own shading, blue no hit; 2 the hit's\n"                                                                                                                                                    \
    "   distance; 3 what was hit: red a tie, green a shrub, blue a tfrag; 4 the hit's own shading everywhere, the picture left out; 5 the reflection alone);\n"                                                                                                                                                    \
    "   bits 4..5 RAC1_RT_SHADE (0 the picture where the hit lies in it, else the cube map / the sky - phase 0; 1 the picture there, else\n"                                                                                                                                                    \
    "   the hit shaded from its own triangle - phase 2; 2 the hit's own shading always); bits 6..7 the pass (0 traced here, 1 the\n"                                                                                                                                                    \
    "   half-resolution trace: the colour and its distance into its image, 2 that image upsampled - its texels at this pixel's distance -,\n"                                                                                                                                                    \
    "   traced here where none is) */\n"                                                                                                                                                    \
    "layout(set = 2, binding = 0) uniform accelerationStructureEXT uRtTlas;\n"                                                                                                                                                    \
    "layout(std430, set = 2, binding = 1) readonly buffer RtInsts { uvec4 rt_inst[]; };  /* per instance: its first triangle, its first colour, its kind */\n"                                                                                                                                                    \
    "layout(std430, set = 2, binding = 2) readonly buffer RtTris { uvec4 rt_tri[]; };    /* per triangle three: mrp_rt.h RtTri */\n"                                                                                                                                                    \
    "layout(std430, set = 2, binding = 8) readonly buffer RtMTris { uvec4 rt_mtri[]; };  /* the frame's mobys' triangles (High (RT)): RtTri, the colours RGBA8 */\n"        \
    "layout(std430, set = 2, binding = 3) readonly buffer RtRCols { uint rt_rcol[]; };   /* the resident tie / shrub colours */\n"                                                                                                                                                    \
    "layout(std430, set = 2, binding = 4) readonly buffer RtTCols { uint rt_tcol[]; };   /* the tfrags' */\n"                                                                                                                                                    \
    "layout(set = 2, binding = 5) uniform sampler2DArray uRtTex[64];                      /* the world's texture arrays, the mobys' after them */\n"                                                                                                                                                    \
    "layout(std430, set = 2, binding = 7) readonly buffer RtFrame { vec4 rt_fog; vec4 rt_fogcol; vec4 rt_par; };  /* rt_par: the ripples' spread, the upsample's */  /* the world's fog (mrp_rt_note_fog) */\n" \
    "layout(set = 2, binding = 6) uniform sampler2D uRtHalf;                              /* the half-resolution trace */\n"                                                                                                                                                    \
    "vec3 sm_rt_out = vec3(0.0);\n"                                                                                                                                                    \
    "float sm_rt_out_d = -1.0;\n"                                                                                                                                                    \
    "/* a lit colour (the tfrags' or the resident ones; none past the buffer - a level's first frame: grey) */\n" \
    "vec4 sm_rt_col(bool tf, uint i) {\n" \
    "    uint n = uint(tf ? rt_tcol.length() : rt_rcol.length());\n" \
    "    return i < n ? unpackUnorm4x8(tf ? rt_tcol[i] : rt_rcol[i]) : vec4(0.5);\n" \
    "}\n" \
    "/* the surface of triangle `prim` of instance `ii` at the barycentrics `bc`: the texel at the level a footprint of `foot` (in the\n"                                                                                                                                                    \
    "   instance's own units) gives, times the vertices' lit colours as the world's draws combine them (TFX, TCC); alpha 255-based */\n"                                                                                                                                                    \
    "vec4 sm_rt_surface(uint ii, uint prim, vec2 bc, float foot) {\n"                                                                                                                                                    \
    "    bool mob = (ii & 0x800000u) != 0u;  /* (a moby: its custom index the first of its triangles in rt_mtri, bit 23 set) */\n"        \
    "    uvec4 I = mob ? uvec4(ii & 0x7fffffu, 0u, 3u, 0u) : rt_inst[ii];\n"        \
    "    uint tr = 3u * (I.x + prim);\n"        \
    "    uvec4 A = mob ? rt_mtri[tr] : rt_tri[tr], B = mob ? rt_mtri[tr + 1u] : rt_tri[tr + 1u], C = mob ? rt_mtri[tr + 2u] : rt_tri[tr + 2u];\n"        \
    "    vec3 w = vec3(1.0 - bc.x - bc.y, bc.x, bc.y);\n"        \
    "    vec2 st = uintBitsToFloat(A.xy) * w.x + uintBitsToFloat(A.zw) * w.y + uintBitsToFloat(B.xy) * w.z;\n"        \
    "    vec4 c;\n"        \
    "    if (mob) c = unpackUnorm4x8(C.x) * w.x + unpackUnorm4x8(C.y) * w.y + unpackUnorm4x8(C.z) * w.z;\n"        \
    "    else if (I.z == 2u) c = sm_rt_col(true, C.x) * w.x + sm_rt_col(true, C.y) * w.y + sm_rt_col(true, C.z) * w.z;\n"        \
    "    else c = sm_rt_col(false, I.y + C.x) * w.x + sm_rt_col(false, I.y + C.y) * w.y + sm_rt_col(false, I.y + C.z) * w.z;\n"        \
    "    if (I.z == 1u) c.a = 128.0 / 255.0;\n"        \
    "    uint tex = B.z, word = C.w, b = tex & 0xffu;\n"                                                                                                                                                    \
    "    if (b == 0xffu || (word & 1u) != 0u) return vec4(c.rgb, c.a * 255.0);\n"                                                                                                                                                    \
    "    int mips = int((word >> 22) & (mob ? 7u : 3u)) + 1;\n"        \
    "    vec2 tsz = vec2(textureSize(uRtTex[nonuniformEXT(b)], 0).xy);\n"                                                                                                                                                    \
    "    float lod = log2(max(foot, 1e-6)) + uintBitsToFloat(B.w) + log2(max(tsz.x, tsz.y));\n"                                                                                                                                                    \
    "    vec4 t = textureLod(uRtTex[nonuniformEXT(b)], vec3(st, float(tex >> 8)), clamp(lod, 0.0, float(mips - 1)));\n"                                                                                                                                                    \
    "    uint tfx = (word >> 1) & 3u, tcc = (word >> 3) & 1u;\n"                                                                                                                                                    \
    "    vec4 o;\n"                                                                                                                                                    \
    "    if (tfx == 0u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = tcc != 0u ? t.a * c.a * (255.0 / 128.0) : c.a; }\n"                                                                                                                                                    \
    "    else if (tfx == 1u) { o.rgb = t.rgb; o.a = tcc != 0u ? t.a : c.a; }\n"                                                                                                                                                    \
    "    else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a : c.a; }\n"                                                                                                                                                    \
    "    return vec4(clamp(o.rgb, 0.0, 1.0), o.a * 255.0);\n"                                                                                                                                                    \
    "}\n"                                                                                                                                                    \
    "vec3 sm_water_rt(vec3 P, vec3 N, vec3 Nw, vec3 miss) {\n"                                                                                                                                                    \
    "    vec4 r = uMat2[253];\n"                                                                                                                                                    \
    "    int dbg = (uRtMode >> 1) & 7, shade = (uRtMode >> 4) & 3, pass = (uRtMode >> 6) & 3;\n"                                                                                                                                                    \
    "    float d0 = length(uShCam - P);\n"                                                                                                                                                    \
    "    if (pass == 2) {  /* the half-resolution trace read around the pixel: its texels within 1 + rt_par.y half texels (a tent: the\n" \
    "                         planar view's spread, Medium reads its view so), each one fetched alone - never filtered: a filtered read\n" \
    "                         mixed a texel's distance with its neighbour's or with an empty texel's 0, so that at an edge (the far islands'\n" \
    "                         feet, a post's, a shore's) whether the taps matched hung on where the pixel fell among the texels, which changed\n" \
    "                         with every step of the camera: a line flickering under the far islands of Pokitaru and at Hoven's posts -, and\n" \
    "                         kept where its distance is the one the pixel's own water has at that texel (the pixel's 1 / distance carried\n" \
    "                         over the screen by its slope: the far water changes its distance by much from one texel to the next) */\n" \
    "        ivec2 hsz = textureSize(uRtHalf, 0);\n" \
    "        vec2 hp = gl_FragCoord.xy * 0.5 - 0.5;  /* (the pixel in the half image's texels: texel i's centre at i) */\n" \
    "        ivec2 i0 = ivec2(floor(hp));\n" \
    "        float id0 = 1.0 / d0, rad = 1.0 + rt_par.y;\n" \
    "        vec2 gi = vec2(dFdx(id0), dFdy(id0)) * 2.0;  /* (1 / distance a half texel on) */\n" \
    "        vec4 sum = vec4(0.0);\n" \
    "        for (int y = -1; y <= 2; ++y)\n" \
    "            for (int x = -1; x <= 2; ++x) {\n" \
    "                ivec2 t = i0 + ivec2(x, y);\n" \
    "                vec2 dt = vec2(t) - hp;\n" \
    "                float ws = max(1.0 - abs(dt.x) / rad, 0.0) * max(1.0 - abs(dt.y) / rad, 0.0);\n" \
    "                if (ws <= 0.0 || any(lessThan(t, ivec2(0))) || any(greaterThanEqual(t, hsz))) continue;\n" \
    "                vec4 v = texelFetch(uRtHalf, t, 0);\n" \
    "                if (v.a <= 0.0) continue;\n" \
    "                float e = max(id0 + dot(gi, dt), id0 * 0.25);  /* (the 1 / distance the pixel's water has there) */\n" \
    "                float rel = abs(v.a * e - 1.0);\n" \
    "                sum += vec4(v.rgb, 1.0) * (ws * (1.0 - smoothstep(0.03, 0.08, rel)));\n" \
    "            }\n" \
    "        if (sum.w > 0.02) {\n" \
    "            if (dbg == 5) sm_refl_dbg = sum.rgb / sum.w;\n" \
    "            return sum.rgb / sum.w;\n" \
    "        }\n" \
    "        /* (else the texels near the pixel's distance, more loosely, up to four texels up and down - an edge: a sliver of water at an\n" \
    "           island's foot whose texels the island hides at half resolution, a row whose texels all lie a little off: read from the cube\n" \
    "           map, the sky, it was a bright line under the islands every other frame; the one nearest texel alone, a dotted one) */\n" \
    "        vec4 alt = vec4(0.0);\n" \
    "        for (int y = -4; y <= 4; ++y)\n" \
    "            for (int x = -1; x <= 2; ++x) {\n" \
    "                ivec2 t = i0 + ivec2(x, y);\n" \
    "                vec2 dt = vec2(t) - hp;\n" \
    "                float ws = max(1.0 - abs(dt.x) / rad, 0.0) * max(1.0 - abs(dt.y) / 5.0, 0.0);\n" \
    "                if (ws <= 0.0 || any(lessThan(t, ivec2(0))) || any(greaterThanEqual(t, hsz))) continue;\n" \
    "                vec4 v = texelFetch(uRtHalf, t, 0);\n" \
    "                if (v.a <= 0.0) continue;\n" \
    "                float rel = abs(v.a * max(id0 + dot(gi, dt), id0 * 0.25) - 1.0);\n" \
    "                alt += vec4(v.rgb, 1.0) * (ws * (1.0 - smoothstep(0.08, 0.4, rel)));\n" \
    "            }\n" \
    "        if (alt.w > 0.02) {\n" \
    "            if (dbg == 5) sm_refl_dbg = alt.rgb / alt.w;\n" \
    "            return dbg == 1 ? vec3(1.0, 1.0, 0.0) : alt.rgb / alt.w;\n" \
    "        }\n" \
    "        if (dbg == 1) return vec3(1.0, 0.0, 1.0);  /* (magenta: the half image had nothing here: the cube map) */\n" \
    "    }\n" \
"    vec3 V = (uShCam - P) / d0;\n"                                                                                                                                                    \
    "    vec3 R = reflect(-V, normalize(mix(N, Nw, 0.2)));  /* (the ripples' half slope of the cube map's: sharper, less sparkle) */\n"                                                                                                                                                    \
    "    R = normalize(vec3(R.xy, max(R.z, 0.002)));  /* (never into the water) */\n"                                                                                                                                                    \
    "    vec4 c = r.w > 0.5 ? sm_refl_cube(sm_refl_probe(P, R), uMat2[251].x) : vec4(0.0);\n"                                                                                                                                                    \
    "    vec4 sky = r.w > 0.5 && uMat2[251].y >= 0.0 ? sm_refl_cube(R, uMat2[251].y) : vec4(0.0);\n"                                                                                                                                                    \
    "    vec3 env = mix(mix(miss, sky.rgb, sky.a), c.rgb, c.a);\n"                                                                                                                                                    \
    "    /* the footprint of a pixel per unit of distance (the 3D's pixel; twice that at half resolution) and the ripples' spread (rt_par.x, radians): the hit's texture level */\n"                                                                                                                                                    \
    "#ifdef RAC1_RT_UPSAMPLE  /* (the seas reading the half-resolution trace: no ray query in this variant - its registers are the sea's) */\n" \
    "    return env;\n" \
    "#else\n" \
    "    float pix = 2.0 / (uShProj.y * float(textureSize(uSsrDepth, 0).y)) * (pass == 1 ? 2.0 : 1.0);\n"                                                                                                                                                    \
    "    rayQueryEXT q;\n"                                                                                                                                                    \
    "    rayQueryInitializeEXT(q, uRtTlas, gl_RayFlagsNoneEXT, 0xffu, P + N * 0.02, 0.02, R, 4000.0);\n"                                                                                                                                                    \
    "    while (rayQueryProceedEXT(q)) {  /* (a candidate: a triangle of a cluster with alpha-tested textures - kept where its texel passes the world's test) */\n"                                                                                                                                                    \
    "        if (rayQueryGetIntersectionTypeEXT(q, false) != gl_RayQueryCandidateIntersectionTriangleEXT) continue;\n"                                                                                                                                                    \
    "        mat4x3 m = rayQueryGetIntersectionObjectToWorldEXT(q, false);\n"                                                                                                                                                    \
    "        float tc = rayQueryGetIntersectionTEXT(q, false);\n"                                                                                                                                                    \
    "        vec4 s = sm_rt_surface(uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false)), uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false)),\n"                                                                                                                                                    \
    "                               rayQueryGetIntersectionBarycentricsEXT(q, false), ((d0 + tc) * pix + tc * rt_par.x) / max(length(m[0]), 1e-6));\n"                                                                                                                                                    \
    "        if (s.a >= 96.0) rayQueryConfirmIntersectionEXT(q);\n"                                                                                                                                                    \
    "    }\n"                                                                                                                                                    \
    "    vec3 col;\n"                                                                                                                                                    \
    "    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) {\n"                                                                                                                                                    \
    "        col = dbg == 1 ? vec3(0.0, 0.0, 1.0) : dbg == 2 || dbg == 3 ? vec3(0.0) : env;\n"                                                                                                                                                    \
    "    } else {\n"                                                                                                                                                    \
    "        float t = rayQueryGetIntersectionTEXT(q, true);\n"                                                                                                                                                    \
    "        uint ii = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, true));\n"                                                                                                                                                    \
    "        if (dbg == 2) col = vec3(fract(t / 8.0), clamp(t / 150.0, 0.0, 1.0), 0.2);\n"                                                                                                                                                    \
    "        else if (dbg == 3) { uint kind = (ii & 0x800000u) != 0u ? 3u : rt_inst[ii].z; col = kind == 0u ? vec3(1.0, 0.2, 0.2) : kind == 1u ? vec3(0.2, 1.0, 0.2) : kind == 2u ? vec3(0.2, 0.3, 1.0) : vec3(1.0, 1.0, 0.2); }\n"        \
    "        else {\n"                                                                                                                                                    \
    "            vec3 H = P + R * t;\n"                                                                                                                                                    \
    "            float k = 0.0;\n"                                                                                                                                                    \
    "            vec3 pic = vec3(0.0);\n"                                                                                                                                                    \
    "            if (uMat[0].w != 0.0 && shade < 2 && dbg != 4) {\n"                                                                                                                                                    \
    "                vec2 uv;\n"                                                                                                                                                    \
    "                float dz = sm_ssr_dz(H, uv);\n"                                                                                                                                                    \
    "                if (uv.x >= 0.0 && dz > -1e8) {\n"                                                                                                                                                    \
    "                    float tol = 0.05 + 0.01 * (uSsrVP * vec4(H, 1.0)).w;\n"                                                                                                                                                    \
    "                    vec2 e = smoothstep(vec2(0.0), vec2(0.03), uv) * smoothstep(vec2(0.0), vec2(0.03), 1.0 - uv);\n"                                                                                                                                                    \
    "                    k = e.x * e.y * (1.0 - smoothstep(tol, 2.0 * tol, abs(dz)));\n"                                                                                                                                                    \
    "                    vec2 o = 3.0 / vec2(textureSize(uSsrCol, 0));  /* (over a few pixels, as the planar view: the lit windows sparkled) */\n"                                                                                                                                                    \
    "                    pic = (textureLod(uSsrCol, uv, 0.0).rgb * 2.0 + textureLod(uSsrCol, uv + o, 0.0).rgb + textureLod(uSsrCol, uv - o, 0.0).rgb\n"                                                                                                                                                    \
    "                           + textureLod(uSsrCol, uv + vec2(o.x, -o.y), 0.0).rgb + textureLod(uSsrCol, uv - vec2(o.x, -o.y), 0.0).rgb) / 6.0;\n"                                                                                                                                                    \
    "                }\n"                                                                                                                                                    \
    "            }\n"                                                                                                                                                    \
    "            vec3 own = env;\n"                                                                                                                                                    \
    "            if ((shade > 0 || dbg == 4) && k < 1.0) {\n"                                                                                                                                                    \
    "                mat4x3 m = rayQueryGetIntersectionObjectToWorldEXT(q, true);\n"                                                                                                                                                    \
    "                own = sm_rt_surface(ii, uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true)), rayQueryGetIntersectionBarycentricsEXT(q, true),\n"                                                                                                                                                    \
    "                                    ((d0 + t) * pix + t * rt_par.x) / max(length(m[0]), 1e-6)).rgb;\n" \
    "                /* the world's fog, by the reflection's whole path (the ties' F: clamp(fog.y + depth x fog.x, fog.w, fog.z)) */\n" \
    "                if (rt_fogcol.w > 0.5) own = mix(rt_fogcol.rgb, own, clamp(rt_fog.y + (d0 + t) * rt_fog.x, rt_fog.w, rt_fog.z) / 255.0);\n"                                                                                                                                                    \
    "            }\n"                                                                                                                                                    \
    "            col = dbg == 1 ? vec3(0.0, k, (1.0 - k) * (shade > 0 ? 0.0 : 1.0)) + vec3((1.0 - k) * (shade > 0 ? 1.0 : 0.0), 0.0, 0.0) : mix(own, pic, k);\n"                                                                                                                                                    \
    "        }\n"                                                                                                                                                    \
    "    }\n"                                                                                                                                                    \
    "    if (dbg == 5) sm_refl_dbg = col;  /* (5: the reflection alone, as RAC1_REFLECT_DEBUG=2 shows Medium's) */\n" \
    "    if (pass == 1) {\n"                                                                                                                                                    \
    "        sm_rt_out = col;\n"                                                                                                                                                    \
    "        sm_rt_out_d = d0;\n"                                                                                                                                                    \
    "    }\n"                                                                                                                                                    \
    "    return col;\n"                                                                                                                                                    \
    "#endif\n" \
    "}\n"                                                                                                                                                    \
    "#endif\n"                                                                                                                                                    \
    "/* a texel of the planar view: whatever was drawn there counts as held, whatever its alpha - the sky's layers are blended over each\n" \
    "   other and leave the last one's alpha in the target (0 over the haze above the horizon, partial between the clouds), so the far\n"    \
    "   sea took the sky as nothing there and added it over the cube map: a bright band that flickered with the clouds (#176) */\n"          \
    "vec4 sm_refl_planar(vec2 uv) {\n"                                                                                                       \
    "    vec4 s = textureLod(uReflPlanar, uv, 0.0);\n"                                                                                       \
    "    return vec4(s.rgb, max(s.a, smoothstep(0.0, 0.03, max(s.r, max(s.g, s.b)))));\n"                                                    \
    "}\n"                                                                                                                                    \
    "/* the water's reflection: `miss` (the level's sky colour) where the cube map has nothing; on Medium the planar view where the water lies\n"         \
    "   at its plane (faded out over a few tenths of a unit off it, and where the surface is not flat - a stream's slope), read at the pixel's\n"         \
    "   own place moved by the ripples (Nw, a gentle slope, against the face's N: less far away), over a few of its texels (the ripples moving the read over the\n"        \
    "   lit windows of a city sparkled), kept inside its edges; the cube map where it drew nothing, along the reflection of a gentler normal yet\n"           \
    "   (the ripples' whole slope swept the cube's texels: a sparkle) */\n"                                                                               \
    "vec3 sm_water_refl(vec3 P, vec3 N, vec3 Nw, vec3 miss) {\n"                                                                                          \
    "#ifdef RAC1_RT\n"                                                                                                                                    \
    "    if (uRtMode > 0) return sm_water_rt(P, N, Nw, miss);\n"                                                                                          \
    "#endif\n"                                                                                                                                            \
    "    vec4 r = uMat2[253];\n"                                                                                                                          \
    "    bool dbg = r.x > 7.5, raw = r.x > 15.5;\n"                                                                                                       \
    "    float mode = raw ? r.x - 16.0 : dbg ? r.x - 8.0 : r.x;\n"                                                                                        \
    "    vec3 V = normalize(uShCam - P);\n"                                                                                                               \
    "    vec3 Rc = reflect(-V, normalize(mix(N, Nw, 0.4)));\n"                                                                                    \
    "    vec4 c, sky;\n" \
    "    if (mode < 1.5 && r.w > 0.5) {  /* (Low: the far sea read as sm_refl_sky and sm_refl_probe_w say; Medium's fallback read as it was) */\n" \
    "        vec3 Rl = normalize(vec3(Rc.xy, max(Rc.z, 0.002)));  /* (never into the water, as the trace's ray: the far sea's ripples tipped it under the horizon) */\n" \
    "        c = sm_refl_cube(sm_refl_probe(P, Rl), uMat2[251].x);\n" \
    "        c.a *= sm_refl_probe_w(P);\n" \
    "        sky = uMat2[251].y >= 0.0 ? sm_refl_sky(Rl, uMat2[251].y) : vec4(0.0);\n" \
    "    } else {\n" \
    "        c = r.w > 0.5 ? sm_refl_cube(sm_refl_probe(P, Rc), uMat2[251].x) : vec4(0.0);\n" \
    "        sky = r.w > 0.5 && uMat2[251].y >= 0.0 ? sm_refl_cube(Rc, uMat2[251].y) : vec4(0.0);  /* (the sky's own faces: at no distance) */\n" \
    "    }\n" \
    "    vec3 env = mix(mix(miss, sky.rgb, sky.a), c.rgb, c.a);\n"                                                                                                             \
    "    float k = 0.0;\n"                                                                                                                                \
    "    vec4 p = vec4(0.0);\n"                                                                                                                           \
    "    if (mode > 1.5 && r.z > 0.5) {\n"                                                                                                                \
    "        k = (1.0 - smoothstep(0.08, 0.35, abs(P.z - r.y))) * smoothstep(0.9, 0.97, N.z);\n"                                                          \
    "        if (k > 0.0) {\n"                                                                                                                            \
    "            vec4 v = uMat2[254];\n"                                                                                                                  \
    "            float d = length(uShCam - P);\n"                                                                                                         \
    "            vec2 uv = (gl_FragCoord.xy - v.xy) * v.zw + (Nw.xy - N.xy) * (0.18 * 8.0 / (8.0 + d));\n"                                                \
    "            vec2 o = v.zw * 1.5;  /* (the view is drawn at half the size: some three of its texels) */\n"                                            \
    "            uv = clamp(uv, o + 0.002, 1.0 - o - 0.002);\n"                                                                                           \
    "            p = (sm_refl_planar(uv) * 2.0 + sm_refl_planar(uv + vec2(o.x, o.y)) + sm_refl_planar(uv - vec2(o.x, o.y))\n"                              \
    "                 + sm_refl_planar(uv + vec2(o.x, -o.y)) + sm_refl_planar(uv - vec2(o.x, -o.y))) / 6.0;\n"                                            \
    "        }\n"                                                                                                                                         \
    "    }\n"                                                                                                                                             \
    "    /* (testing: green the planar view, red the planar view without anything there, blue the cube map, black neither - the sky colour;\n"            \
    "       or the reflection alone) */\n"                                                                                                                \
    "    if (dbg) sm_refl_dbg = raw ? env * (1.0 - k * p.a) + k * p.rgb : mode > 1.5 ? vec3(k * (1.0 - p.a), k * p.a, (1.0 - k) * c.a) : vec3(0.0, 0.0, c.a);\n"   \
    "    return env * (1.0 - k * p.a) + k * p.rgb;  /* (its taps over the empty texels - alpha 0, black - weigh in as nothing: no dark rim) */\n"                                                                                                              \
    "}\n"                                                                                                                                                 \
    "/* High: lava's heat shimmer - the last frame's picture around the pixel, displaced by a rising noise */\n"                                         \
    "vec3 sm_shimmer(vec3 c, vec3 P, float t) {\n"                                                                                                       \
    "    if (uMat[0].x < 1.5 || uMat[0].w == 0.0) return c;\n"                                                                                           \
    "    vec4 q = uSsrVP * vec4(P, 1.0);\n"                                                                                                              \
    "    if (q.w <= 0.01) return c;\n"                                                                                                                   \
    "    vec2 uv = q.xy / q.w * 0.5 + 0.5;\n"                                                                                                            \
    "    vec2 o = vec2(sm_noise(P.xy * 1.7 + vec2(0.0, -t * 1.9)) - 0.5, sm_noise(P.xy * 1.3 + vec2(t * 1.3, 5.0)) - 0.5) * 0.014;\n"                    \
    "    return mix(c, textureLod(uSsrCol, clamp(uv + o, vec2(0.0), vec2(1.0)), 0.0).rgb, 0.35);\n"                                                      \
    "}\n"                                                                                                                                                \
    "/* the mobys (SH_SPLIT, #110): the modern point lights per pixel - the lights placed by hand, per class, the beams, the automatic\n"                \
    "   emitters. The game's own (the list's first uEmis[0].y) light the mobys already, per vertex in the skinning's record: left out.\n"                \
    "   No cube shadows (a moby casts into them: it would shadow itself); the face normal as the world's (sh_n) */\n"                                    \
    "vec3 sh_points_moby(vec3 c) {\n"                                                                                                                    \
    "    if (uShOn == 0 || uShPass == 1 || uPtN <= 0) return c;\n"                                                                                       \
    "    int first = int(uEmis[0].y + 0.5);\n"                                                                                                           \
    "    if (first >= uPtN) return c;\n"                                                                                                                 \
    "    vec3 add = vec3(0.0);\n"                                                                                                                        \
    "    vec4 cp = uPtVP * vec4(vShWorld, 1.0);\n"                                                                                                       \
    "    ivec2 ts = textureSize(uPtTiles, 0);\n"                                                                                                         \
    "    vec2 t01 = cp.w > 0.0 ? cp.xy / cp.w * 0.5 + 0.5 : vec2(0.5);\n"                                                                                \
    "    uvec4 m = texelFetch(uPtTiles, clamp(ivec2(floor(t01 * vec2(ts))), ivec2(0), ts - 1), 0);\n"                                                    \
    "    while ((m.x | m.y | m.z) != 0u) {\n"                                                                                                            \
    "        int i;\n"                                                                                                                                   \
    "        if (m.x != 0u) { i = findLSB(m.x); m.x &= m.x - 1u; }\n"                                                                                    \
    "        else if (m.y != 0u) { i = 32 + findLSB(m.y); m.y &= m.y - 1u; }\n"                                                                          \
    "        else { i = 64 + findLSB(m.z); m.z &= m.z - 1u; }\n"                                                                                         \
    "        if (i >= uPtN) break;\n"                                                                                                                    \
    "        if (i < first) continue;\n"                                                                                                                 \
    "        vec3 L = uPtPos[i].xyz - vShWorld;\n"                                                                                                       \
    "        float r = uPtPos[i].w, d2 = dot(L, L);\n"                                                                                                   \
    "        if (d2 >= r * r || d2 <= 0.0) continue;\n"                                                                                                  \
    "        float inv_d = inversesqrt(d2), d = d2 * inv_d;\n"                                                                                           \
    "        float ndl_p = dot(sh_n, L) * inv_d;\n"                                                                                                      \
    "        if (ndl_p <= 0.0) continue;\n"                                                                                                              \
    "        float att = 1.0 - d / r;\n"                                                                                                                 \
    "        att = mix(att, att * att * max(L.z * inv_d, 0.0), uPtDown[i >> 2][i & 3]);\n"                                                               \
    "        att *= sh_aim(i, L * inv_d);\n"                                                                                                             \
    "        add += uPtCol[i].rgb * (ndl_p * att * 0.5);\n"                                                                                              \
    "    }\n"                                                                                                                                            \
    "    return c + add;\n"                                                                                                                              \
    "}\n"                                                                                                                                                \
    "/* ---- Surface Detail's lava and quicksand relief, and the water's depth under it ---- */\n"                                                       \
    "/* a value noise and its gradient */\n"                                                                                                             \
    "vec3 sm_noised(vec2 p) {\n"                                                                                                                         \
    "    vec2 i = floor(p), f = fract(p);\n"                                                                                                             \
    "    vec2 u = f * f * (3.0 - 2.0 * f), du = 6.0 * f * (1.0 - f);\n"                                                                                  \
    "    float a = sm_hash(i), b = sm_hash(i + vec2(1.0, 0.0)), c = sm_hash(i + vec2(0.0, 1.0)), d = sm_hash(i + vec2(1.0, 1.0));\n"                     \
    "    float k = a - b - c + d;\n"                                                                                                                     \
    "    return vec3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y, du * (vec2(b - a, c - a) + k * u.yx));\n"                                        \
    "}\n"                                                                                                                                                \
    "/* two procedural normal maps scrolling across each other (two octaves each): the surface's height's gradient in world x, y; pp the pixel's\n"      \
    "   size in p's units: each octave faded where its cells are finer than about two pixels (gone past 0.7 cells a pixel: it only sparkled from\n"      \
    "   frame to frame as it scrolled, far away and at grazing angles), .z the share of the slope faded */\n"                                            \
    "vec3 sm_wgrad(vec2 p, float t, float pp) {\n"                                                                                                       \
    "    /* (cells a unit of p: 0.55, 1.265, 1.4, 2.94) */\n"                                                                                            \
    "    vec4 w = 1.0 - smoothstep(vec4(0.3), vec4(0.7), pp * vec4(0.55, 1.265, 1.4, 2.94));\n"                                                          \
    "    vec2 q1 = p * 0.55 + vec2(0.31, 0.12) * t;\n"                                                                                                   \
    "    vec2 g1 = sm_noised(q1).yz * (0.55 * w.x) + (w.y > 0.0 ? sm_noised(q1 * 2.3 + 5.1).yz * (0.44 * w.y) : vec2(0.0));\n"                           \
    "    mat2 R = mat2(0.8, 0.6, -0.6, 0.8);\n"                                                                                                          \
    "    vec2 q2 = R * (p * 1.4) + vec2(-0.21, 0.33) * (t * 1.3);\n"                                                                                     \
    "    vec2 g2 = sm_noised(q2).yz * (1.4 * w.z) + (w.w > 0.0 ? sm_noised(q2 * 2.1 + 1.3).yz * (0.9 * w.w) : vec2(0.0));\n"                             \
    "    float lost = 1.0 - dot(w, vec4(0.275, 0.22, 0.308, 0.198)) / 1.001;\n"                                                                          \
    "    return vec3(g1 * 0.5 + (transpose(R) * g2) * 0.22, lost);\n"                                                                                    \
    "}\n"                                                                                                                                                \
    "/* the 3D's depth under a point (the picture: its view-depth less the point's; 1e4 none - the sky, off the picture, or the\n"                       \
    "   last frame's picture holding the surface itself, the world's water) and its place in the picture */\n"                                           \
    "float sm_under(vec3 P, out vec2 uv) {\n"                                                                                                            \
    "    uv = vec2(-1.0);\n"                                                                                                                             \
    "    if (uMat[0].w == 0.0) return 1e4;\n"                                                                                                            \
    "    float dz = sm_ssr_dz(P, uv);\n"                                                                                                                 \
    "    if (dz < -1e8) return 1e4;\n"                                                                                                                   \
    "    float d = -dz;\n"                                                                                                                               \
    "    if (uMat[255].w == 0.0 && d < 0.03) return 1e4;\n"                                                                                              \
    "    return max(d, 0.0);\n"                                                                                                                          \
    "}\n"                                                                                                                                                \
    "/* Surface Detail's water standing for what lies under it (0..1; kV7Fs: the sea put over its texture's average colour there, opaque at 1,\n"        \
    "   not over what the game draws behind it): set by sm_material's water */\n"                                                                        \
    "float sm_w_open = 0.0;\n"                                                                                                                           \
    "/* ---- Options > Graphics > Grass on the tfrags with the `grass` material: Low's relief (sm_grass_detail) and High's shells (sm_grass;\n"          \
    "   uShell k + 256 n), with the stencil's mask of where the grass is the ground seen (sm_grass_probe, uShell < 0). uMat[s]: height,\n"               \
    "   density, bend; uMat2[255]: the wind, the distance; uMat2[0] the hero ---- */\n"                                                                  \
    "/* the blades' field (a cell's blade: its offset, height 0.45..1; the wind's lean, Ratchet's push): the blade's height at a point (0 none) */\n"    \
    "vec2 sm_grass_bend(vec3 P, vec4 m) {\n"                                                                                                             \
    "    vec4 w = uMat2[255], hero = uMat2[0];\n"                                                                                                        \
    "    float t = uMat[0].y;\n"                                                                                                                         \
    "    vec2 bend = w.xy * (0.35 + 0.25 * sin(t * 1.7 + dot(P.xy, vec2(0.6, 0.4)))) * m.z;\n"                                                           \
    "    if (hero.w > 0.0) {  /* pushed away from Ratchet's feet */\n"                                                                                   \
    "        vec2 d = P.xy - hero.xy;\n"                                                                                                                 \
    "        float r = length(d);\n"                                                                                                                     \
    "        float near = (1.0 - smoothstep(0.25, 1.1, r)) * (1.0 - smoothstep(0.4, 1.4, abs(P.z - hero.z)));\n"                                         \
    "        bend += (r > 1e-3 ? d / r : vec2(0.0)) * (near * 1.5 * m.z);\n"                                                                             \
    "    }\n"                                                                                                                                            \
    "    return bend;\n"                                                                                                                                 \
    "}\n"                                                                                                                                                \
    "/* Low: no geometry - the ground's texel darkened between the blades and lit on their tips, the relief turned by the sun, as a detail\n"            \
    "   normal map would; faded with the distance as the shells */\n"                                                                                    \
    "vec3 sm_grass_detail(vec3 lit, uint s) {\n"                                                                                                         \
    "    vec4 m = uMat[s];\n"                                                                                                                            \
    "    vec3 P = vShWorld;\n"                                                                                                                           \
    "    float fade = 1.0 - smoothstep(uMat2[255].z * 0.6, uMat2[255].z, length(uShCam - P));\n"                                                         \
    "    if (fade <= 0.0) return lit;\n"                                                                                                                 \
    "    vec2 base = (P.xy - sm_grass_bend(P, m) * 0.15) * m.y;\n"                                                                                       \
    "    vec2 fq = fwidth(base);\n"                                                                                                                      \
    "    fade *= 1.0 - smoothstep(0.25, 0.6, max(fq.x, fq.y));  /* (a blade under a couple of pixels: the relief faded, not aliased) */\n"               \
    "    if (fade <= 0.0) return lit;\n"                                                                                                                 \
    "    /* two grids of thin blades, the second turned and finer: no regular pattern; h the tallest blade's height here, g its slope */\n"              \
    "    float h = 0.0;\n"                                                                                                                               \
    "    vec2 g = vec2(0.0);\n"                                                                                                                          \
    "    for (int l = 0; l < 2; ++l) {\n"                                                                                                                \
    "        vec2 q = l == 0 ? base : mat2(0.6, -0.8, 0.8, 0.6) * base * 1.7 + 3.1;\n"                                                                   \
    "        vec2 cell = floor(q), f = fract(q) - 0.5;\n"                                                                                                \
    "        vec2 jit = vec2(sm_hash(cell + 0.37 + float(l)), sm_hash(cell + 7.1 + float(l))) - 0.5;\n"                                                  \
    "        vec2 dir = normalize(vec2(sm_hash(cell + 5.3), sm_hash(cell + 2.9)) - 0.5 + 1e-4);\n"                                                       \
    "        vec2 d = f - jit * 0.6;\n"                                                                                                                  \
    "        vec2 e = vec2(dot(d, dir), dot(d, vec2(-dir.y, dir.x)));  /* (along and across the blade: thin) */\n"                                       \
    "        float hr = 0.4 + 0.6 * sm_hash(cell + 3.3 + float(l));\n"                                                                                   \
    "        float b = hr * (1.0 - smoothstep(0.0, 0.32, length(e * vec2(1.0, 3.0))));\n"                                                                \
    "        if (b > h) {\n"                                                                                                                             \
    "            h = b;\n"                                                                                                                               \
    "            g = d * (hr * 2.0);\n"                                                                                                                  \
    "        }\n"                                                                                                                                        \
    "    }\n"                                                                                                                                            \
    "    vec3 n = normalize(vec3(-g, 1.0));\n"                                                                                                           \
    "    float sun = uShKey.w >= 0.0 ? uShSunK * (dot(n, uShSun) - uShSun.z) : 0.0;  /* (the relief's light against the flat ground's) */\n"             \
    "    return lit * mix(1.0, (0.96 + 0.3 * (h - 0.15)) * (1.0 + 0.3 * sun), fade);  /* (the mean kept: the palette the texture's) */\n"                \
    "}\n"                                                                                                                                                \
    "/* High: shell k of n at this pixel - the factor of the blade's colour there (darker roots, lighter tips), -1 where no blade is (the\n"             \
    "   pixel discarded). The blades are Low's own (its first grid: the same cells, offsets, directions and heights), so a shell grows from\n"           \
    "   a tuft the relief already shows and fading it leaves the relief alone; past 30 % of the distance they get shorter and fewer, per\n"              \
    "   pixel, until none at the distance or where a blade would be under a pixel (no edge where the shells end) */\n"                                   \
    "float sm_grass(uint s, int k, int n) {\n"                                                                                                           \
    "    if (sm_type(s) != 8) return -1.0;\n"                                                                                                            \
    "    vec4 m = uMat[s], w = uMat2[255];\n"                                                                                                            \
    "    float h = float(k) / float(n);\n"                                                                                                               \
    "    vec3 P = vShWorld;\n"                                                                                                                           \
    "    vec2 q = (P.xy - sm_grass_bend(P, m) * (0.15 + m.x * h * h * 3.0)) * m.y;\n"                                                                    \
    "    vec2 fq = fwidth(q);\n"                                                                                                                         \
    "    float fade = (1.0 - smoothstep(w.z * 0.3, w.z, length(uShCam - P))) * (1.0 - smoothstep(0.2, 0.55, max(fq.x, fq.y)));\n"                        \
    "    if (fade <= 0.0) return -1.0;\n"                                                                                                                \
    "    vec2 cell = floor(q), f = fract(q) - 0.5;\n"                                                                                                    \
    "    if (sm_hash(cell + 11.3) > 0.8 * fade) return -1.0;  /* (fewer with the distance: 80 % of the relief's tufts near the camera) */\n"             \
    "    vec2 jit = vec2(sm_hash(cell + 0.37), sm_hash(cell + 7.1)) - 0.5;\n"                                                                            \
    "    vec2 dir = normalize(vec2(sm_hash(cell + 5.3), sm_hash(cell + 2.9)) - 0.5 + 1e-4);\n"                                                           \
    "    vec2 d = f - jit * 0.6;\n"                                                                                                                      \
    "    vec2 e = vec2(dot(d, dir), dot(d, vec2(-dir.y, dir.x)));\n"                                                                                     \
    "    float hr = (0.4 + 0.6 * sm_hash(cell + 3.3)) * (0.35 + 0.65 * fade);  /* (Low's height; shorter with the distance) */\n"                        \
    "    if (h > hr) return -1.0;\n"                                                                                                                     \
    "    if (length(e * vec2(1.0, 1.6)) > 0.36 * (1.0 - h / hr) + 0.05) return -1.0;  /* (narrow, tapering to the tip) */\n"                             \
    "    return mix(0.97, 1.16, h / hr) * mix(0.94, 1.06, sm_hash(cell + 9.9));\n"                                                                       \
    "}\n"                                                                                                                                                \
    "/* the stencil's mask under the shells, drawn in the world's order before them: probe -1 the grass (stencil 1), -2 the grass blended,\n"            \
    "   -3 the other tfrags (stencil 0: the dirt path over the meadow), -4 the others blended - a blended draw covers as much of the pixel as\n"         \
    "   its alpha (cov), dithered on the screen. False: the pixel left as it is (discarded) */\n"                                                        \
    "bool sm_grass_probe(uint s, float cov, int probe) {\n"                                                                                              \
    "    int p = -probe;\n"                                                                                                                              \
    "    if ((sm_type(s) == 8) != (p <= 2)) return false;\n"                                                                                             \
    "    if (p == 2 || p == 4) return cov > fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"                            \
    "    return true;\n"                                                                                                                                 \
    "}\n"                                                                                                                                                \
    "/* a material's texel: lit the texel as lit (after the emissive), orig as the original lighting shows it (the game's vertex colour,\n"              \
    "   unshadowed), tex the texel, light the lit vertex colour (x 255 / 128: 1 the texture as painted) */\n"                                            \
    "vec3 sm_material(vec3 lit, vec3 orig, vec3 tex, vec3 light, uint s, int ty) {\n"                                                                    \
    "    vec4 m = uMat[s];\n"                                                                                                                            \
    "    float t = uMat[0].y, rain = uMat[0].z;\n"                                                                                                       \
    "    vec3 P = vShWorld, N = sh_n, V = normalize(uShCam - P);\n"                                                                                      \
    "    vec3 A = clamp(tex * (255.0 / 128.0), 0.0, 1.0);\n"                                                                                             \
    "    vec3 L = clamp(light, 0.0, 1.5);\n"                                                                                                             \
    "    float ndv = max(dot(N, V), 0.0);\n"                                                                                                             \
    "    vec3 R = reflect(-V, N);\n"                                                                                                                     \
    "    if (ty == 8) return sm_grass_detail(lit, s);  /* (Low: the blades as a detail relief of the ground; High's shells over it) */\n"                \
    "    if (ty == 1) {  /* metal: a roughness (0 a mirror .. 1 brushed), b strength */\n"                                                               \
    "        float r = clamp(m.x, 0.03, 1.0), gloss = 1.0 - r;\n"                                                                                        \
    "        vec3 F0 = mix(vec3(0.04), A, 0.85);\n"                                                                                                      \
    "        vec3 Fv = F0 + (1.0 - F0) * pow(1.0 - ndv, 5.0);\n"                                                                                         \
    "        /* what it mirrors: the sky above and the ground's shade below, its horizon sharper the more polished it is (at most four\n"                \
    "           times: the faces are flat, and a sharper horizon flipped whole faces between the sky and the ground as they turned); on\n"               \
    "           High the last frame's picture along the reflected ray, from roughness 0.45 down (crisp only toward 0.05, blurred above: a\n"             \
    "           crisp mirror from 0.4 down showed every flaw of the old picture, #102 batch 1) - not on a moby: the old picture holds the\n"             \
    "           moby itself where it was a frame before (a spinning bolt mirrored its own last pose) */\n"                                               \
    "        float up = clamp(R.z * mix(1.0, 4.0, gloss * gloss) + 0.5, 0.0, 1.0);\n"                                                                    \
    "        vec3 env = uSsrSky.rgb * mix(0.25, 1.15, up * up * (3.0 - 2.0 * up)) * L;\n"                                                                \
    "#ifndef SH_MOBY\n"                                                                                                                                  \
    "        if (gloss > 0.55) env = mix(env, sm_ssr(P + N * 0.03, R, env, smoothstep(0.05, 0.45, r), true), smoothstep(0.55, 0.95, gloss));\n"          \
    "#endif\n"                                                                                                                                           \
    "        /* polished: less of the painted (diffuse) colour, more mirror; the mirror dimmed where the sun does not reach (its shadow, with\n"         \
    "           the occlusion drawn after: the metals stayed as bright in the shadow as in the sun, #102 batch 1) */\n"                                  \
    "        float sun = sh_state.w > 0.0 ? sh_state.x : 1.0;\n"                                                                                         \
    "        sun *= mix(1.0, smoothstep(-0.2, 0.2, dot(N, uShSun)), uShKey.w >= 0.0 ? uShSunK : 0.0);  /* (and on the faces turned from the sun) */\n"   \
    "        vec3 mirror = env * Fv * mix(0.35, 1.5, gloss * gloss) * mix(0.35, 1.0, sun);\n"                                                            \
    "        return lit * (1.0 - m.y * mix(0.25, 0.55, gloss)) + m.y * (sm_spec(N, V, r, F0) + mirror);\n"                                               \
    "    }\n"                                                                                                                                            \
    "    if (ty == 2 || ty == 3) {  /* wet: a wetness, b roughness; puddle: a coverage, b the noise's scale, c wetness */\n"                             \
    "        float wet = ty == 2 ? m.x : m.z, rough = ty == 2 ? m.y : 0.4;\n"                                                                            \
    "        float Fw = 0.04 + 0.96 * pow(1.0 - ndv, 5.0);\n"                                                                                            \
    "        vec3 base = lit * (1.0 - 0.4 * wet) + wet * (sm_spec(N, V, rough, vec3(0.04)) + sm_env(R, rough) * L * (Fw * 0.8));\n"                      \
    "        if (ty == 2) return base;\n"                                                                                                                \
    "        float n = sm_noise(P.xy * m.y) * 0.65 + sm_noise(P.xy * (m.y * 2.7) + 7.3) * 0.35;\n"                                                       \
    "        float mask = smoothstep(1.0 - m.x - 0.04, 1.0 - m.x + 0.04, n) * smoothstep(0.85, 0.97, N.z);\n"                                            \
    "        if (mask <= 0.0) return base;\n"                                                                                                            \
    "        vec3 Np = sm_waves(N, P, 0.05, t);\n"                                                                                                       \
    "        if (rain > 0.0) Np = sm_rain(Np, P, t, rain * 0.6 * sm_sky(P));\n"                                                                          \
    "        vec3 Rp = reflect(-V, Np);\n"                                                                                                               \
    "        float F = mix(0.15, 0.9, pow(1.0 - max(dot(Np, V), 0.0), 4.0));\n"                                                                          \
    "        vec3 refl = sm_ssr(P + N * 0.03, Rp, sm_env(Rp, 0.05) * L, 0.0, false);\n"                                                                  \
    "        vec3 pud = lit * (0.4 * (1.0 - F)) + refl * F + sm_spec(Np, V, 0.06, vec3(0.02));\n"                                                        \
    "        return mix(base, pud, mask);\n"                                                                                                             \
    "    }\n"                                                                                                                                            \
    "    /* the slow relief of lava's crust and of quicksand: two normal maps scrolling slowly in world space, faded where finer than the pixel\n"       \
    "       (up where the surface lies flat) */\n"                                                                                                       \
    "    vec2 fwp = fwidth(P.xy);\n"                                                                                                                     \
    "    float px = max(fwp.x, fwp.y);\n"                                                                                                                \
    "    if (ty == 4 || ty == 7) {\n"                                                                                                                    \
    "        vec3 gw = sm_wgrad(P.xy * 1.5, t * (ty == 4 ? 0.12 : 0.05), px * 1.5);\n"                                                                   \
    "        N = normalize(N - vec3(gw.xy * 0.1, 0.0) * smoothstep(0.3, 0.7, N.z));\n"                                                                   \
    "        R = reflect(-V, N);\n"                                                                                                                      \
    "        ndv = max(dot(N, V), 0.0);\n"                                                                                                               \
    "    }\n"                                                                                                                                            \
    "    if (ty == 4) {  /* lava: a strength, b pulse, c threshold; emissive by nature, a slow pulse across the world; its relief lit by the sun */\n"   \
    "        float pulse = 1.0 + m.y * sin(t * 0.8 + sm_noise(P.xy * 0.08) * 6.2832);\n"                                                                 \
    "        float v = max(tex.r, max(tex.g, tex.b)), th = m.z;\n"                                                                                       \
    "        float k = th > 0.0 ? smoothstep(th - 0.04, th + 0.04, v) : 1.0;\n"                                                                          \
    "        vec3 c = lit * (0.85 + 0.3 * clamp(dot(N, normalize(uShSun + vec3(0.0, 0.0, 0.5))), 0.0, 1.0));\n"                                          \
    "        c = mix(c, max(c, orig * (m.x * pulse)), k);\n"                                                                                             \
    "        return sm_shimmer(c, P, t);\n"                                                                                                              \
    "    }\n"                                                                                                                                            \
    "    if (ty == 5) {  /* water: a strength, b ripples; on top of the game's own water (its scrolling and colours kept) */\n"                          \
    "        /* (the ripples faded where they are finer than the pixel - far away, at grazing angles - and the glint widened by what they lost:\n"       \
    "           drawn whole, the far sea sparkled from frame to frame, Pokitaru's patches of tagged sea around its islands worst. The\n"              \
    "           reflection: Water Reflections' cube map or planar view, sm_water_refl - no longer the last frame's picture) */\n"                                                                                                \
    "        vec4 wa = sm_waves_aa(N, P, m.y, t, px);\n"                                                                                                 \
    "        vec3 Nw = wa.xyz;\n"                                                                                                                        \
    "        if (rain > 0.0) Nw = sm_rain(Nw, P, t, rain * 0.5 * sm_sky(P));\n"                                                                          \
    "        vec3 Rw = reflect(-V, Nw);\n"                                                                                                               \
    "        float F = 0.02 + 0.98 * pow(1.0 - max(dot(Nw, V), 0.0), 5.0);\n"                                                                            \
    "        F = mix(0.15, 1.0, F);\n"                                                                                                                   \
    "        /* (the reflection moved by a gentler slope: the waves as a pixel four times as wide sees them - with the finer trains, the noise\n"         \
    "           and the rain, the reflected lights of a city glittered from frame to frame as the camera moved) */\n"                                     \
    "        vec3 refl = sm_water_refl(P, N, sm_waves_aa(N, P, m.y, t, px * 4.0 + 0.1).xyz, sm_env(Rw, 0.05) * L);\n"                                     \
    "        /* (standing for what lies under it - kV7Fs, a sea blended by its texture's alpha: over that texture's average - where nothing of\n"        \
    "           the 3D lies under it in this frame's picture - the void past Pokitaru's skirts of sand around its islands, which seen through\n"         \
    "           showed the skirts' edges as hard-edged clear trapezoids -, and far away, where a pixel covers more than half a unit of the\n"            \
    "           water: there what lies under it is a thin sliver - the skirts a hair under the surface - drawn or not from frame to frame) */\n"         \
    "        sm_w_open = smoothstep(0.35, 0.9, px);\n"                                                                                                   \
    "        vec2 uv;\n"                                                                                                                                 \
    "        if (uMat[255].w != 0.0 && sm_under(P, uv) > 1e3) sm_w_open = 1.0;\n"                                                                        \
    "        if (sm_refl_dbg.x >= 0.0) { sm_w_open = 1.0; return sm_refl_dbg; }  /* (RAC1_REFLECT_DEBUG) */\n"                                            \
    "        return lit * (1.0 - 0.35 * F * m.x) + m.x * (refl * (F * 0.7) + sm_spec(Nw, V, 0.07 + 0.18 * wa.w, vec3(0.02)) * 1.5);\n"                   \
    "    }\n"                                                                                                                                            \
    "    /* mud: a wetness, b drift; quicksand: a drift, b gloss - a sheen over the slow drift (sh_mat_uv) */\n"                                         \
    "    float g = ty == 6 ? m.x : m.y;\n"                                                                                                               \
    "    float Fm = 0.04 + 0.96 * pow(1.0 - ndv, 5.0);\n"                                                                                                \
    "    return lit * (1.0 - 0.25 * g) + g * (sm_spec(N, V, ty == 6 ? 0.38 : 0.5, vec3(0.04)) * 0.8 + sm_env(R, 0.5) * L * (Fm * 0.5));\n"               \
    "}\n"                                                                                                                                                \
    "/* the material, then its glow (an emissive line's strength and threshold on the same texture: a lamp's metal body and its bulb);\n"                \
    "   lava is emissive by itself */\n"                                                                                                                 \
    "vec3 sh_material(vec3 lit, vec3 orig, vec3 tex, vec3 light, uint s) {\n"                                                                            \
    "    int ty = sm_type(s);\n"                                                                                                                         \
    "    if (ty == 0) return lit;\n"                                                                                                                     \
    "    vec3 r = sm_material(lit, orig, tex, light, s, ty);\n"                                                                                          \
    "    return ty == 4 || uMat[0].x == 0.0 ? r : sh_glow(r, orig, tex, uEmis[s]);  /* (Surface Detail Off: sh_emissive glowed it already) */\n"         \
    "}\n"                                                                                                                                                \
    "#ifdef SH_MOBY\n"                                                                                                                                   \
    "/* Per-region surface materials on mobys (docs/skins.md): one R8_UNORM nearest mask array, one RGBA8_UNORM mipmapped auxiliary array\n"             \
    "   (R=drawn-feature height, G/B=anisotropic flow direction, A=interior flag for soft region-edge blending), and a 256-entry shader table.\n"         \
    "   vCmd.w packs: bits 0..7 emissive/material slot, bits 8..15 mask layer + 1 (0 none), bits 16..23 table base, bits 24..31 max region id.\n"        \
    "   Precedence: editor preview (uEmis[s].w > 0) always wins; for pixels with rid > 0, per-region shading replaces a coarse whole-texture\n"         \
    "   material moby line while preserving any emissive/glow on uEmis[s]; unmasked pixels (rid == 0) fall back to the level light file. */\n"           \
    "#ifdef VULKAN\n"                                                                                                                                    \
    "layout(set = 0, binding = 5) uniform sampler2DArray uRegMask;\n"                                                                                    \
    "layout(std430, set = 0, binding = 6) readonly buffer RacRegMatTable { vec4 uRegMat[768]; };\n"                                                      \
    "layout(set = 0, binding = 7) uniform sampler2DArray uRegAux;\n"                                                                                     \
    "#else\n"                                                                                                                                            \
    "uniform sampler2DArray uRegMask;\n"                                                                                                                 \
    "uniform sampler2DArray uRegAux;\n"                                                                                                                  \
    "layout(std430, binding = 4) readonly buffer RacRegMatTable { vec4 uRegMat[768]; };\n"                                                               \
    "#endif\n"                                                                                                                                           \
    "/* Runtime level-coloured chrome/polished-metal environment built from live level uniforms (uSsrSky, uShKey, uShSun) and uReflCube when live.\n"    \
    "   Produces clear sliding dark/light bands as the model or camera turns, both in direct sun and in outdoor shade, with zero baked textures. */\n"   \
    "vec3 sh_chrome_env(vec3 R, float rough_aa, float sun_vis, float sky_open) {\n"                                                                      \
    "    float g = 1.0 - rough_aa;\n"                                                                                                                    \
    "    float g2 = g * g;\n"                                                                                                                            \
    "    /* Normalise level sky luminance gently so bright sky levels do not blow chrome out to flat white. */\n"                                        \
    "    vec3 sky_raw = uSsrSky.rgb;\n"                                                                                                                  \
    "    float sky_l = max(dot(sky_raw, vec3(0.299, 0.587, 0.114)), 0.08);\n"                                                                            \
    "    vec3 sky = sky_raw * (clamp(sky_l, 0.28, 0.72) / sky_l);\n"                                                                                     \
    "    vec3 key_raw = uShKey.w >= 0.0 ? uShKey.rgb * (255.0 / 128.0) : sky * 1.15;\n"                                                                  \
    "    float key_l = max(dot(key_raw, vec3(0.299, 0.587, 0.114)), 0.08);\n"                                                                            \
    "    vec3 key = key_raw * (clamp(key_l, 0.35, 0.92) / key_l);\n"                                                                                     \
    "    vec3 sun_dir = uShKey.w >= 0.0 ? normalize(uShSun) : vec3(0.3, 0.4, 0.86);\n"                                                                   \
    "    /* Azimuthal variation relative to the level sun so vertical bands visibly slide across curved panels as the body or camera rotates. */\n"       \
    "    vec2 s_xy = length(sun_dir.xy) > 1e-3 ? normalize(sun_dir.xy) : vec2(1.0, 0.0);\n"                                                              \
    "    vec2 s_perp = vec2(-s_xy.y, s_xy.x);\n"                                                                                                         \
    "    float az_sun = dot(R.xy, s_xy);\n"                                                                                                              \
    "    float az_side = dot(R.xy, s_perp);\n"                                                                                                           \
    "    /* Classic chromed-toy multi-band profile: smooth dark ground belly below 0, bright sky horizon band just above 0, tinted zenith dome. */\n"    \
    "    float sharp = mix(1.1, 3.4, g2);\n"                                                                                                             \
    "    float above = smoothstep(-0.18 / sharp, 0.24 / sharp, R.z);\n"                                                                                  \
    "    float horizon_band = exp(-pow((R.z - 0.12) * mix(1.8, 4.2, g2), 2.0));\n"                                                                       \
    "    float belly_dark = exp(-pow((R.z + 0.22) * mix(1.6, 3.6, g2), 2.0));\n"                                                                         \
    "    float zenith = smoothstep(0.28, 0.95, R.z);\n"                                                                                                  \
    "    vec3 upper = mix(sky * 0.86, mix(sky, key, 0.30) * 1.12, horizon_band * (0.62 + 0.38 * clamp(az_sun, -1.0, 1.0)));\n"                           \
    "    upper = mix(upper, sky * 0.92, zenith * 0.60);\n"                                                                                               \
    "    /* Smooth sweeping side reflection bands so turning reveals clear sliding dark/light bands across domes and chests. */\n"                       \
    "    float az_wave = 0.5 + 0.5 * (az_side * 0.82 + az_sun * 0.57);\n"                                                                                \
    "    float strip = pow(clamp(az_wave, 0.0, 1.0), mix(1.8, 4.5, g2));\n"                                                                              \
    "    upper *= mix(0.76, 1.14, strip);\n"                                                                                                             \
    "    vec3 lower = mix(sky * 0.26, sky * 0.08, belly_dark * mix(0.45, 0.88, g2));\n"                                                                  \
    "    lower += key * (0.09 * smoothstep(-0.88, -0.35, R.z) * (0.5 + 0.5 * az_sun));\n"                                                                \
    "    vec3 env = mix(lower, upper, above);\n"                                                                                                         \
    "    /* Crisp reflected sun-sky hotspot along R (muted in shadow so shade stays cool sky-lit). */\n"                                                 \
    "    if (uShKey.w >= 0.0 && uShSunK > 0.0) {\n"                                                                                                      \
    "        float r_sun = max(dot(R, sun_dir), 0.0);\n"                                                                                                 \
    "        float lobe = pow(r_sun, mix(6.0, 56.0, g2));\n"                                                                                             \
    "        env += key * (lobe * mix(0.20, 0.78, g2) * uShSunK * mix(0.08, 1.0, sun_vis));\n"                                                           \
    "    }\n"                                                                                                                                            \
    "    /* Blend live runtime level cube map when the Enhanced renderer has built one for this level. */\n"                                             \
    "    if (uMat2[253].w > 0.5) {\n"                                                                                                                    \
    "        vec4 rc = sm_refl_cube(R, uMat2[251].x);\n"                                                                                                 \
    "        vec4 rsky = uMat2[251].y >= 0.0 ? sm_refl_sky(R, uMat2[251].y) : vec4(0.0);\n"                                                              \
    "        vec3 live = mix(env, mix(rsky.rgb, rc.rgb, rc.a), max(rc.a, rsky.a));\n"                                                                    \
    "        env = mix(env, live, mix(0.25, 0.55, g2));\n"                                                                                               \
    "    }\n"                                                                                                                                            \
    "    /* Indoor roof darkening keeps chrome grounded under ceilings without killing outdoor-shade reflections. */\n"                                  \
    "    return env * mix(0.26, 1.0, sky_open);\n"                                                                                                       \
    "}\n"                                                                                                                                                \
    "vec3 sh_region_material(vec3 lit, vec3 orig, vec3 tex, vec3 light, vec2 st, vec2 st_dx, vec2 st_dy, float tex_layer, float tex_max_lod, bool tex_valid, vec3 smooth_n, uint cmd_w) {\n" \
    "    vec3 A = clamp(tex * (255.0 / 128.0), 0.0, 1.0);\n"                                                                                             \
    "    float lum = dot(A, vec3(0.299, 0.587, 0.114));\n"                                                                                               \
    "    vec3 dPdx = dFdx(vShWorld), dPdy = dFdy(vShWorld);\n"                                                                                           \
    "    float sn2 = dot(smooth_n, smooth_n);\n"                                                                                                         \
    "    vec3 N_geom = sn2 > 1e-6 ? smooth_n * inversesqrt(sn2) : sh_n;\n"                                                                               \
    "    if (dot(N_geom, sh_n) < 0.0) N_geom = -N_geom;\n"                                                                                               \
    "    vec3 dNdx = dFdx(N_geom), dNdy = dFdy(N_geom);\n"                                                                                               \
    "    uint s = cmd_w & 255u;\n"                                                                                                                       \
    "    uint reg_layer = (cmd_w >> 8) & 255u;\n"                                                                                                        \
    "    if (uShOn == 0 || uShPass != 0) return lit;\n"                                                                                                  \
    "    if (s != 0u && uEmis[0].x != 0.0 && uEmis[s].w > 0.0) return sh_emissive(lit, orig, tex, s);\n"                                                 \
    "    if (reg_layer != 0u) {\n"                                                                                                                       \
    "        uint base = (cmd_w >> 16) & 255u;\n"                                                                                                        \
    "        uint max_id = (cmd_w >> 24) & 255u;\n"                                                                                                      \
    "        float layer_f = float(reg_layer - 1u);\n"                                                                                                   \
    "        uint rid = uint(textureLod(uRegMask, vec3(st, layer_f), 0.0).r * 255.0 + 0.5);\n"                                                           \
    "        uint idx = base + rid;\n"                                                                                                                   \
    "        if (rid != 0u && rid <= max_id && idx < 256u) {\n"                                                                                          \
    "            vec4 aux_c = textureLod(uRegAux, vec3(st, layer_f), 0.0);\n"                                                                             \
    "            vec4 p0 = uRegMat[3u * idx];\n"                                                                                                         \
    "            vec4 p1 = uRegMat[3u * idx + 1u];\n"                                                                                                    \
    "            vec4 p2 = uRegMat[3u * idx + 2u];\n"                                                                                                    \
    "            /* Soft region-edge blending (runs only on ~2-4% boundary pixels where aux_c.a < 0.99). */\n"                                           \
    "            if (aux_c.a < 0.99) {\n"                                                                                                                \
    "                vec2 msz = max(vec2(textureSize(uRegMask, 0).xy), vec2(1.0));\n"                                                                    \
    "                vec2 tc = st * msz - 0.5;\n"                                                                                                        \
    "                vec2 tf = fract(tc);\n"                                                                                                             \
    "                vec2 t0 = (floor(tc) + 0.5) / msz;\n"                                                                                               \
    "                vec2 inv_m = 1.0 / msz;\n"                                                                                                          \
    "                uint r00 = uint(textureLod(uRegMask, vec3(t0, layer_f), 0.0).r * 255.0 + 0.5);\n"                                                   \
    "                uint r10 = uint(textureLod(uRegMask, vec3(t0 + vec2(inv_m.x, 0.0), layer_f), 0.0).r * 255.0 + 0.5);\n"                              \
    "                uint r01 = uint(textureLod(uRegMask, vec3(t0 + vec2(0.0, inv_m.y), layer_f), 0.0).r * 255.0 + 0.5);\n"                              \
    "                uint r11 = uint(textureLod(uRegMask, vec3(t0 + inv_m, layer_f), 0.0).r * 255.0 + 0.5);\n"                                           \
    "                uint i00 = (r00 != 0u && r00 <= max_id && base + r00 < 256u) ? (base + r00) : idx;\n"                                               \
    "                uint i10 = (r10 != 0u && r10 <= max_id && base + r10 < 256u) ? (base + r10) : idx;\n"                                               \
    "                uint i01 = (r01 != 0u && r01 <= max_id && base + r01 < 256u) ? (base + r01) : idx;\n"                                               \
    "                uint i11 = (r11 != 0u && r11 <= max_id && base + r11 < 256u) ? (base + r11) : idx;\n"                                               \
    "                float w00 = (1.0 - tf.x) * (1.0 - tf.y), w10 = tf.x * (1.0 - tf.y), w01 = (1.0 - tf.x) * tf.y, w11 = tf.x * tf.y;\n"                \
    "                p0 = uRegMat[3u * i00] * w00 + uRegMat[3u * i10] * w10 + uRegMat[3u * i01] * w01 + uRegMat[3u * i11] * w11;\n"                      \
    "                p1 = uRegMat[3u * i00 + 1u] * w00 + uRegMat[3u * i10 + 1u] * w10 + uRegMat[3u * i01 + 1u] * w01 + uRegMat[3u * i11 + 1u] * w11;\n" \
    "                p2 = uRegMat[3u * i00 + 2u] * w00 + uRegMat[3u * i10 + 2u] * w10 + uRegMat[3u * i01 + 2u] * w01 + uRegMat[3u * i11 + 2u] * w11;\n" \
    "            }\n"                                                                                                                                    \
    "            float rough = clamp(p0.x, 0.03, 1.0);\n"                                                                                                \
    "            float spec_k = p0.y;\n"                                                                                                                 \
    "            float metal = clamp(p0.z, 0.0, 1.0);\n"                                                                                                 \
    "            float rim_k = p0.w;\n"                                                                                                                  \
    "            float rim_pw = max(p1.x, 0.5);\n"                                                                                                       \
    "            float env_k = p1.y;\n"                                                                                                                  \
    "            float norm_k = p1.z;\n"                                                                                                                 \
    "            float f0_val = p1.w;\n"                                                                                                                 \
    "            float fur_w = clamp(p2.x, 0.0, 1.0);\n"                                                                                                 \
    "            float wrap_k = clamp(p2.y, 0.0, 1.0);\n"                                                                                                \
    "            float aniso_k = p2.z;\n"                                                                                                                \
    "            float height_k = p2.w;\n"                                                                                                               \
    "            vec3 P = vShWorld;\n"                                                                                                                   \
    "            vec3 V = normalize(uShCam - P);\n"                                                                                                      \
    "            vec3 N = N_geom;\n"                                                                                                                     \
    "            float bump_var = 0.0;\n"                                                                                                                \
    "            vec2 px_uv = vec2(length(vec2(st_dx.x, st_dy.x)), length(vec2(st_dx.y, st_dy.y)));\n"                                                   \
    "            bool need_tb = (height_k > 0.0) || (norm_k > 0.0 && tex_valid) || (aniso_k > 0.0) || (fur_w > 0.0);\n"                                  \
    "            vec3 T_uv = vec3(0.0), B_uv = vec3(0.0);\n"                                                                                             \
    "            bool have_tb = false;\n"                                                                                                                \
    "            if (need_tb) {\n"                                                                                                                       \
    "                float det_uv = st_dx.x * st_dy.y - st_dx.y * st_dy.x;\n"                                                                            \
    "                if (abs(det_uv) > 1e-12) {\n"                                                                                                       \
    "                    float inv_det = 1.0 / det_uv;\n"                                                                                                \
    "                    vec3 T_raw = (dPdx * st_dy.y - dPdy * st_dx.y) * inv_det;\n"                                                                    \
    "                    vec3 B_raw = (-dPdx * st_dy.x + dPdy * st_dx.x) * inv_det;\n"                                                                   \
    "                    vec3 T = T_raw - N_geom * dot(N_geom, T_raw);\n"                                                                                \
    "                    vec3 B = B_raw - N_geom * dot(N_geom, B_raw);\n"                                                                                \
    "                    float tl = length(T), bl = length(B);\n"                                                                                        \
    "                    if (tl > 1e-6 && bl > 1e-6) {\n"                                                                                                \
    "                        T_uv = T / tl;\n"                                                                                                           \
    "                        B_uv = B / bl;\n"                                                                                                           \
    "                        have_tb = true;\n"                                                                                                          \
    "                    }\n"                                                                                                                            \
    "                }\n"                                                                                                                                \
    "            }\n"                                                                                                                                    \
    "            vec2 total_slope = vec2(0.0);\n"                                                                                                        \
    "            if (height_k > 0.0) {\n"                                                                                                                \
    "                vec2 asz = max(vec2(textureSize(uRegAux, 0).xy), vec2(1.0));\n"                                                                     \
    "                if (asz.x > 1.5 || asz.y > 1.5) {\n"                                                                                                \
    "                    float aux_max_lod = float(max(textureQueryLevels(uRegAux) - 1, 0));\n"                                                          \
    "                    vec2 ddx_a = st_dx * asz, ddy_a = st_dy * asz;\n"                                                                               \
    "                    float rho2_a = max(dot(ddx_a, ddx_a), dot(ddy_a, ddy_a));\n"                                                                    \
    "                    float aux_lod = clamp(0.5 * log2(max(rho2_a, 1e-12)), 0.0, aux_max_lod);\n"                                                     \
    "                    vec2 step_a = max((1.0 / asz) * exp2(aux_lod), px_uv);\n"                                                                       \
    "                    float h_c = textureLod(uRegAux, vec3(st, layer_f), aux_lod).r;\n"                                                               \
    "                    float h_xp = textureLod(uRegAux, vec3(st + vec2(step_a.x, 0.0), layer_f), aux_lod).r;\n"                                        \
    "                    float h_xn = textureLod(uRegAux, vec3(st - vec2(step_a.x, 0.0), layer_f), aux_lod).r;\n"                                        \
    "                    float h_yp = textureLod(uRegAux, vec3(st + vec2(0.0, step_a.y), layer_f), aux_lod).r;\n"                                        \
    "                    float h_yn = textureLod(uRegAux, vec3(st - vec2(0.0, step_a.y), layer_f), aux_lod).r;\n"                                        \
    "                    float dh_u = (h_xp - h_xn) * 0.5;\n"                                                                                            \
    "                    float dh_v = (h_yp - h_yn) * 0.5;\n"                                                                                            \
    "                    float d2_u = h_xp - 2.0 * h_c + h_xn;\n"                                                                                        \
    "                    float d2_v = h_yp - 2.0 * h_c + h_yn;\n"                                                                                        \
    "                    float h_fade = 1.0 - smoothstep(0.012, 0.048, max(px_uv.x, px_uv.y));\n"                                                        \
    "                    vec2 h_slope = vec2(dh_u, dh_v) * (height_k * h_fade * 3.6);\n"                                                                 \
    "                    float hsl = length(h_slope);\n"                                                                                                 \
    "                    if (hsl > 0.65) h_slope *= (0.65 / hsl);\n"                                                                                     \
    "                    total_slope += h_slope;\n"                                                                                                      \
    "                    float h_gain = height_k * 3.6;\n"                                                                                               \
    "                    float h_var = (dh_u * dh_u + dh_v * dh_v + 0.40 * (d2_u * d2_u + d2_v * d2_v)) * (h_gain * h_gain);\n"                          \
    "                    bump_var += h_var * 0.90;\n"                                                                                                    \
    "                }\n"                                                                                                                                \
    "            }\n"                                                                                                                                    \
    "            if (norm_k > 0.0 && tex_valid) {\n"                                                                                                     \
    "                vec2 tsz = vec2(textureSize(uTex, 0).xy);\n"                                                                                        \
    "                vec2 inv_tsz = 1.0 / max(tsz, vec2(1.0));\n"                                                                                        \
    "                vec2 ddx_t = st_dx * tsz, ddy_t = st_dy * tsz;\n"                                                                                   \
    "                float rho2 = max(dot(ddx_t, ddx_t), dot(ddy_t, ddy_t));\n"                                                                          \
    "                float tap_lod = clamp(0.5 * log2(max(rho2, 1e-12)), 0.0, tex_max_lod);\n"                                                           \
    "                vec2 step_uv = max(inv_tsz * exp2(tap_lod), px_uv);\n"                                                                              \
    "                float l_xp = dot(clamp(textureLod(uTex, vec3(st + vec2(step_uv.x, 0.0), tex_layer), tap_lod).rgb * (255.0 / 128.0), 0.0, 1.0), vec3(0.299, 0.587, 0.114));\n" \
    "                float l_xn = dot(clamp(textureLod(uTex, vec3(st - vec2(step_uv.x, 0.0), tex_layer), tap_lod).rgb * (255.0 / 128.0), 0.0, 1.0), vec3(0.299, 0.587, 0.114));\n" \
    "                float l_yp = dot(clamp(textureLod(uTex, vec3(st + vec2(0.0, step_uv.y), tex_layer), tap_lod).rgb * (255.0 / 128.0), 0.0, 1.0), vec3(0.299, 0.587, 0.114));\n" \
    "                float l_yn = dot(clamp(textureLod(uTex, vec3(st - vec2(0.0, step_uv.y), tex_layer), tap_lod).rgb * (255.0 / 128.0), 0.0, 1.0), vec3(0.299, 0.587, 0.114));\n" \
    "                float dh_u = (l_xp - l_xn) * 0.5;\n"                                                                                                \
    "                float dh_v = (l_yp - l_yn) * 0.5;\n"                                                                                                \
    "                float d2_u = l_xp - 2.0 * lum + l_xn;\n"                                                                                            \
    "                float d2_v = l_yp - 2.0 * lum + l_yn;\n"                                                                                            \
    "                float fade = 1.0 - smoothstep(0.008, 0.035, max(px_uv.x, px_uv.y));\n"                                                              \
    "                vec2 slope = vec2(dh_u, dh_v) * (norm_k * fade * 2.2);\n"                                                                           \
    "                float sl = length(slope);\n"                                                                                                        \
    "                if (sl > 0.45) slope *= (0.45 / sl);\n"                                                                                             \
    "                total_slope += slope;\n"                                                                                                            \
    "                float b_gain = norm_k * 2.2;\n"                                                                                                     \
    "                float slope_var = (dh_u * dh_u + dh_v * dh_v + 0.35 * (d2_u * d2_u + d2_v * d2_v)) * (b_gain * b_gain);\n"                          \
    "                float subpx = smoothstep(0.0, 2.0, tap_lod);\n"                                                                                     \
    "                bump_var += slope_var * 1.2 + (norm_k * norm_k) * subpx * 1.6;\n"                                                                   \
    "            }\n"                                                                                                                                    \
    "            if (have_tb && dot(total_slope, total_slope) > 1e-8) {\n"                                                                               \
    "                N = normalize(N_geom - (T_uv * total_slope.x + B_uv * total_slope.y));\n"                                                           \
    "            }\n"                                                                                                                                    \
    "            float geom_var = dot(dNdx, dNdx) + dot(dNdy, dNdy);\n"                                                                                  \
    "            float aa_var = min(0.35 * geom_var, 0.18) + min(bump_var, 0.25);\n"                                                                     \
    "            float rough_aa = sqrt(clamp(rough * rough + aa_var, 0.0009, 1.0));\n"                                                                   \
    "            float ndv = max(dot(N, V), 0.0);\n"                                                                                                     \
    "            vec3 L = clamp(light, 0.0, 1.5);\n"                                                                                                     \
    "            float light_lum = clamp(dot(L, vec3(0.299, 0.587, 0.114)), 0.0, 1.5);\n"                                                                \
    "            float raw_vis = clamp(1.0 - (1.0 - sh_vis) / max(uShStrength, 0.01), 0.0, 1.0);\n"                                                      \
    "            float sun_vis = sh_state.w > 0.0 ? mix(1.0, raw_vis, uShSunK) : 1.0;\n"                                                                 \
    "            float sun_nd = dot(N, uShSun);\n"                                                                                                       \
    "            float sun_face = mix(1.0, smoothstep(-0.15, 0.25, sun_nd), uShKey.w >= 0.0 ? uShSunK : 0.0);\n"                                         \
    "            float sky_open = sm_sky(P);\n"                                                                                                          \
    "            float gloss = 1.0 - rough_aa;\n"                                                                                                        \
    "            vec3 F0 = mix(vec3(f0_val), A, metal * 0.85);\n"                                                                                        \
    "            /* Polished metal dims diffuse so dark chrome reflection bands contrast cleanly against bright sliding sky bands. */\n"                 \
    "            float diff_atten = metal * mix(0.18, 0.54, gloss * gloss);\n"                                                                           \
    "            vec3 out_c = lit * (1.0 - diff_atten);\n"                                                                                               \
    "            if (spec_k > 0.0) {\n"                                                                                                                  \
    "                vec3 N_spec = N;\n"                                                                                                                 \
    "                if (aniso_k > 0.0 && metal > 0.5 && have_tb && uShKey.w >= 0.0) {\n"                                                                \
    "                    /* Anisotropic brushed metal stretch perpendicular to brush direction in shine rather than colour. */\n"                        \
    "                    vec2 flow_uv = aux_c.gb * 2.0 - 1.0;\n"                                                                                         \
    "                    float fl = length(flow_uv);\n"                                                                                                  \
    "                    vec2 fd = fl > 1e-3 ? flow_uv / fl : vec2(1.0, 0.0);\n"                                                                         \
    "                    vec3 T_b = normalize(T_uv * fd.x + B_uv * fd.y);\n"                                                                             \
    "                    vec3 H_b = normalize(uShSun + V);\n"                                                                                            \
    "                    N_spec = normalize(N - T_b * (dot(H_b, T_b) * aniso_k * 0.45));\n"                                                              \
    "                }\n"                                                                                                                                \
    "                out_c += sm_spec(N_spec, V, rough_aa, F0) * spec_k;\n"                                                                              \
    "                /* Subtle zenith sky-dome catchlight for smooth metal and glass when in outdoor shade. */\n"                                        \
    "                if (gloss > 0.55) {\n"                                                                                                              \
    "                    vec3 H_sky = normalize(vec3(0.0, 0.0, 1.0) + V);\n"                                                                             \
    "                    float ndh_s = max(dot(N, H_sky), 0.0);\n"                                                                                       \
    "                    float pw_s = clamp(mix(16.0, 160.0, gloss * gloss), 16.0, 160.0);\n"                                                            \
    "                    float shade_fill = sky_open * mix(1.0, 0.20, sun_vis * sun_face);\n"                                                            \
    "                    out_c += uSsrSky.rgb * F0 * (pow(ndh_s, pw_s) * spec_k * 0.16 * shade_fill);\n"                                                  \
    "                }\n"                                                                                                                                \
    "            }\n"                                                                                                                                    \
    "            if (env_k > 0.0) {\n"                                                                                                                   \
    "                vec3 R = reflect(-V, N);\n"                                                                                                         \
    "                vec3 Fv = F0 + (1.0 - F0) * pow(1.0 - ndv, mix(5.0, 3.6, metal));\n"                                                                \
    "                if (metal > 0.5) {\n"                                                                                                               \
    "                    vec3 env = sh_chrome_env(R, rough_aa, sun_vis, sky_open);\n"                                                                    \
    "                    /* Balanced chrome reflection energy: clearly readable in both sun and outdoor shade without clipping to flat white. */\n"      \
    "                    float env_scale = mix(0.68, 0.96, sun_vis) * clamp(0.54 + 0.36 * light_lum, 0.44, 0.96);\n"                                     \
    "                    out_c += env * Fv * (env_k * mix(0.28, 0.64, gloss * gloss) * env_scale);\n"                                                    \
    "                } else {\n"                                                                                                                         \
    "                    float up = clamp(R.z * mix(1.0, 4.5, gloss * gloss) + 0.5, 0.0, 1.0);\n"                                                        \
    "                    vec3 sky_col = uSsrSky.rgb;\n"                                                                                                  \
    "                    if (uShKey.w >= 0.0 && uShSunK > 0.0)\n"                                                                                        \
    "                        sky_col = mix(sky_col, mix(sky_col, uShKey.rgb * (255.0 / 128.0), 0.45), sun_face * uShSunK);\n"                            \
    "                    vec3 env = sky_col * mix(0.14, 1.24, up * up * (3.0 - 2.0 * up)) * max(L, vec3(0.32 * sky_open));\n"                            \
    "                    float env_vis = mix(0.10, 1.0, sky_open) * mix(0.62, 1.0, sun_vis) * mix(0.65, 1.0, sun_face);\n"                               \
    "                    out_c += env * Fv * (env_k * mix(0.30, 1.15, gloss * gloss) * env_vis);\n"                                                      \
    "                }\n"                                                                                                                                \
    "            }\n"                                                                                                                                    \
    "            if (rim_k > 0.0) {\n"                                                                                                                   \
    "                float rim = pow(1.0 - ndv, rim_pw) * rim_k;\n"                                                                                      \
    "                vec3 key_col = uShKey.w >= 0.0 ? uShKey.rgb * (255.0 / 128.0) : uSsrSky.rgb;\n"                                                     \
    "                float rim_sun = sun_vis * mix(1.0, smoothstep(-0.25, 0.35, sun_nd), uShKey.w >= 0.0 ? uShSunK : 0.0);\n"                            \
    "                vec3 rim_light = mix(uSsrSky.rgb * mix(0.18, 0.42, fur_w), key_col * 0.78 + uSsrSky.rgb * 0.22, rim_sun);\n"                        \
    "                float head_room = clamp(1.0 - 0.35 * max(out_c.r, max(out_c.g, out_c.b)), 0.35, 1.0);\n"                                            \
    "                float rim_floor = mix(0.04, 0.28 * sky_open, fur_w);\n"                                                                             \
    "                out_c += mix(A, vec3(1.0), mix(0.16, 0.28, fur_w)) * rim_light * (rim * clamp(light_lum, 0.35 * fur_w, 1.0) * head_room * mix(rim_floor, 1.0, rim_sun));\n" \
    "            }\n"                                                                                                                                    \
    "            /* Dedicated general fur shading (any model using material 'fur', blended continuously by fur_w across soft borders):\n"                \
    "               1) soft wrapped diffuse around the body, 2) subtle root darkening from fine fur height in aux.r,\n"                                  \
    "               3) Kajiya-Kay anisotropic sheen stretched along the authored hair flow in aux.gb (specular-AA widened). */\n"                        \
    "            if (fur_w > 0.0) {\n"                                                                                                                   \
    "                vec3 key_col = uShKey.w >= 0.0 ? uShKey.rgb * (255.0 / 128.0) : uSsrSky.rgb;\n"                                                     \
    "                float fur_fade = 1.0 - smoothstep(0.010, 0.042, max(px_uv.x, px_uv.y));\n"                                                          \
    "                /* 1) Subtle root darkening when looking straight into the coat; grazing angles see bright tips. */\n"                              \
    "                float h_fur = clamp((aux_c.r - 0.5) * 6.5, -1.0, 1.0);\n"                                                                           \
    "                float root_ao = 1.0 + clamp(h_fur, -1.0, 0.25) * (0.14 * ndv * fur_fade * fur_w);\n"                                                \
    "                out_c *= root_ao;\n"                                                                                                                \
    "                /* 2) Soft wrapped light around curved furred limbs, cheeks, and ears. */\n"                                                        \
    "                if (wrap_k > 0.0 && uShKey.w >= 0.0 && uShSunK > 0.0) {\n"                                                                          \
    "                    float nd_wrap = clamp((sun_nd + wrap_k) / (1.0 + wrap_k), 0.0, 1.0);\n"                                                         \
    "                    float wrap_extra = max(nd_wrap - max(sun_nd, 0.0), 0.0) * wrap_k * 0.44 * uShSunK * sun_vis * fur_w;\n"                         \
    "                    out_c += mix(A, A * key_col, 0.48) * wrap_extra;\n"                                                                             \
    "                }\n"                                                                                                                                \
    "                /* 3) Kajiya-Kay anisotropic hair sheen aligned smoothly along surface flow (continuous across UV/mirror seams) with micro-tilt from aux.r. */\n" \
    "                if (aniso_k > 0.0 && uShKey.w >= 0.0 && uShSunK > 0.0) {\n"                                                                        \
    "                    vec3 up_ref = abs(N.z) < 0.94 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);\n"                                                    \
    "                    vec3 T_hair = normalize(up_ref - N * dot(up_ref, N) + N * (h_fur * 0.16 * fur_fade));\n"                                        \
    "                    vec3 H_f = normalize(uShSun + V);\n"                                                                                            \
    "                    float tdh = dot(T_hair, H_f);\n"                                                                                                \
    "                    float sin_th = sqrt(max(1.0 - tdh * tdh, 0.0));\n"                                                                              \
    "                    float kk_exp = mix(14.0, 34.0, 1.0 - rough_aa) / (1.0 + aa_var * 8.0);\n"                                                       \
    "                    float kk_vis = smoothstep(-0.18, 0.32, sun_nd) * sun_vis * uShSunK;\n"                                                          \
    "                    float kk = pow(sin_th, kk_exp) * kk_vis * aniso_k * 0.24 * fur_w;\n"                                                            \
    "                    out_c += mix(A, vec3(1.0), 0.30) * key_col * (kk * clamp(light_lum, 0.3, 1.1));\n"                                              \
    "                }\n"                                                                                                                                \
    "            }\n"                                                                                                                                    \
    "            /* Smooth highlight shoulder keeps sky reflections rich and preserves original cartoon hue without flat white clipping. */\n"           \
    "            vec3 excess = max(out_c - vec3(0.84), vec3(0.0));\n"                                                                                    \
    "            out_c = min(out_c, vec3(0.84)) + excess / (1.0 + excess * 2.6);\n"                                                                      \
    "            if (s != 0u && uEmis[0].x != 0.0) out_c = sh_glow(out_c, orig, tex, uEmis[s]);\n"                                                       \
    "            return out_c;\n"                                                                                                                        \
    "        }\n"                                                                                                                                        \
    "    }\n"                                                                                                                                            \
    "    vec3 r = sh_emissive(lit, orig, tex, s);\n"                                                                                                     \
    "    return sh_material(r, orig, tex, light, s);\n"                                                                                                  \
    "}\n"                                                                                                                                                \
    "/* Prototype short fur shells (RAC1_FUR_SHELLS=1..4, off by default): returns soft tapered alpha (> 0) only on 'fur' regions\n"                    \
    "   at fine hair tufts aligned with aux.gb, or <= 0 to discard outside fur / between strands. Zero cost when RAC1_FUR_SHELLS=0. */\n"                \
    "float sh_fur_shell_alpha(vec2 st, vec2 st_dx, vec2 st_dy, uint cmd_w, int fur_shell) {\n"                                                           \
    "    uint reg_layer = (cmd_w >> 8) & 255u;\n"                                                                                                        \
    "    if (reg_layer == 0u || uShOn == 0 || uShPass != 0) return -1.0;\n"                                                                              \
    "    uint base = (cmd_w >> 16) & 255u;\n"                                                                                                            \
    "    uint max_id = (cmd_w >> 24) & 255u;\n"                                                                                                          \
    "    float layer_f = float(reg_layer - 1u);\n"                                                                                                       \
    "    uint rid = uint(textureLod(uRegMask, vec3(st, layer_f), 0.0).r * 255.0 + 0.5);\n"                                                               \
    "    uint idx = base + rid;\n"                                                                                                                       \
    "    if (rid == 0u || rid > max_id || idx >= 256u) return -1.0;\n"                                                                                   \
    "    float fur_w = clamp(uRegMat[3u * idx + 2u].x, 0.0, 1.0);\n"                                                                                     \
    "    if (fur_w < 0.25) return -1.0;\n"                                                                                                               \
    "    vec2 px_uv = vec2(length(vec2(st_dx.x, st_dy.x)), length(vec2(st_dx.y, st_dy.y)));\n"                                                           \
    "    float dist_fade = 1.0 - smoothstep(0.008, 0.025, max(px_uv.x, px_uv.y));\n"                                                                     \
    "    if (dist_fade <= 0.01) return -1.0;\n"                                                                                                          \
    "    float h = float(fur_shell & 255) / float(max(fur_shell >> 8, 1));\n"                                                                            \
    "    vec4 aux_c = textureLod(uRegAux, vec3(st, layer_f), 0.0);\n"                                                                                    \
    "    vec2 fd = aux_c.gb * 2.0 - 1.0;\n"                                                                                                              \
    "    float fl = length(fd);\n"                                                                                                                       \
    "    fd = fl > 1e-3 ? fd / fl : vec2(0.0, 1.0);\n"                                                                                                   \
    "    vec2 st_s = st - fd * (h * 0.0022);\n"                                                                                                          \
    "    vec2 q = vec2(dot(st_s, fd) * 140.0, dot(st_s, vec2(-fd.y, fd.x)) * 260.0);\n"                                                                  \
    "    float strand = sm_noise(q) * 0.65 + sm_noise(q * 2.1 + 7.3) * 0.35;\n"                                                                          \
    "    float tip_cut = mix(0.28, 0.72, h);\n"                                                                                                          \
    "    float cov = smoothstep(tip_cut - 0.14, tip_cut + 0.14, strand);\n"                                                                              \
    "    if (cov <= 0.04) return -1.0;\n"                                                                                                                \
    "    return cov * fur_w * dist_fade * mix(0.68, 0.30, h);\n"                                                                                         \
    "}\n"                                                                                                                                                \
    "#endif\n"                                                                                                                                           \
    "#endif\n"

#define RAC1_NATURE_VS \
    "/* the vertices' side of the Options' grass (docs/materials.md): the world's vertex shaders, the lighting's variant */\n"                           \
    "#ifndef VULKAN\n"                                                                                                                                   \
    "layout(std430, binding = 12) readonly buffer RacMatTable { vec4 uEmis[256]; vec4 uMat[256]; vec4 uMat2[256]; };\n"                                  \
    "uniform vec3 uShCam;\n"                                                                                                                             \
    "#endif\n"                                                                                                                                           \
    "/* Grass: a shell's vertex (uShell = k + 256 n: shell k of n) - a tfrag vertex of a `grass` texture lifted k / n of the blades' height,\n"          \
    "   the others put behind the near plane (their triangles not drawn); a probe's (uShell < 0) any tfrag vertex, not lifted. Only the\n"               \
    "   vertices 16 units past the grass's distance are dropped: a triangle reaching inside it is drawn whole unless it is that large (the\n"            \
    "   blades fade per pixel: no straight edge where the shells end) */\n"                                                                              \
    "bool sh_shell(inout vec4 wp, uint word, int shell) {\n"                                                                                             \
    "    if (length(wp.xyz - uShCam) > uMat2[255].z + 16.0) return false;\n"                                                                             \
    "    if (shell < 0) return true;\n"                                                                                                                  \
    "    uint s = (word >> 24) & 255u;\n"                                                                                                                \
    "    if (s == 0u || uMat[255].z <= 0.0 || uEmis[s].w > 0.0 || int(uEmis[s].z + 0.5) != 8) return false;\n"                                           \
    "    wp.z += uMat[s].x * float(shell & 255) / float(shell >> 8);\n"                                                                                  \
    "    return true;\n"                                                                                                                                 \
    "}\n"                                                                                                                                                \
