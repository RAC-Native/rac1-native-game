// The surface materials' GLSL that is ours alone (docs/materials.md): the materials themselves are the engine's (rac/look/material_glsl.h).
// RAC1_WATER_REFL_FS: the water's reflection (Water Reflections, ray tracing), between the engine's bodies (mrp_shadow_fs, mrp_lighting.cpp).
// RAC1_WAVES_FS: what the engine's kMatWaves reads (Reactive Water, mrp_waves.h), before it: the seas' shader alone (RAC_LOOK_WAVES).
// RAC1_NATURE_VS: the world's vertex shaders' grass shells (mrp_world_renderer.cpp). tools/gen_vk_shaders.py reads both for Vulkan: one
// text for the two.
#define RAC1_WATER_REFL_FS \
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
    "}\n"

#define RAC1_WAVES_FS \
    "#ifdef RAC_LOOK_WAVES  /* (Reactive Water: the heights around the view, their place, how the water shows what lies under) */\n" \
    "#ifdef VULKAN\n" \
    "layout(set = 1, binding = 10) uniform sampler2D uWvMap;\n" \
    "#else\n" \
    "layout(binding = 31) uniform sampler2D uWvMap;\n" \
    "#endif\n" \
    "#define uWvBox uMat2[250]\n" \
    "#define uWvLook uMat2[249]\n" \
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
    "}\n"
