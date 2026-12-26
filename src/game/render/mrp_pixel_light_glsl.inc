// The mobys' lights per pixel (SH_PIXEL, docs/lighting.md), after the engine's model_light.glsl: OpenGL's and Vulkan's one text
// (mrp_moby_renderer.cpp, tools/gen_vk_shaders.py)
#define RAC1_MOBY_PIXEL_FS \
    "/* the two colours of the vertex shader - with and without the key light - made again on this pixel's normal, in the GS's bytes\n"   \
    "   (128: the texture as it is). A part of a fixed colour, or one whose record is not the usual one (the ambient without the EE's\n"  \
    "   conversion constant), keeps the vertices'. sh_n: the same normal in the world for our point lights and the materials; the\n"      \
    "   shadow's bias has used the face's (sh_prepare) */\n"                                                                              \
    "void px_light(inout vec3 full, inout vec3 nokey) {\n"                                                                                \
    "    if (uShOn != 0) sh_n = model_normal(vShNormal, sh_n);\n"                                                                         \
    "    uint part = vCmd.x;\n"                                                                                                           \
    "    vec3 amb = parts[part].light[7].rgb - 12582912.0;\n"                                                                             \
    "    float len2 = dot(vNormal, vNormal);\n"                                                                                           \
    "    if ((parts[part].info.z & 1) != 0 || abs(amb.r) > 65536.0 || !(len2 > 1e-12)) return;\n"                                         \
    "    ModelLight l;\n"                                                                                                                 \
    "    l.to_light = mat3(parts[part].light[0].xyz, parts[part].light[1].xyz, parts[part].light[2].xyz);\n"                              \
    "    l.colour = mat3(parts[part].light[3].rgb, parts[part].light[4].rgb, parts[part].light[5].rgb);\n"                                \
    "    l.wrap = abs(parts[part].light[6].xyz);\n"                                                                                       \
    "    l.ambient = amb;\n"                                                                                                              \
    "    model_light(l, vNormal * inversesqrt(len2), full, nokey);\n"                                                                     \
    "    full = min(full * vTint / 255.0, 1.0);\n"                                                                                        \
    "    nokey = min(nokey * vTint / 255.0, 1.0);\n"                                                                                      \
    "}\n"

// The world's (tfrags, ties, shrubs), after sh_prepare: the normal between the vertices in place of the triangle's, for the sun's
// term, the point lights and the materials. The colour of the vertices stays as the game made it, its key light's term apart:
// sh_apply takes that off as it is in the interpolated colour (sh_ng) and puts it back made on the pixel (sh_n)
#define RAC1_WORLD_PIXEL_FS \
    "void px_world() {\n"                                                             \
    "    sh_ng = dot(vShNormal, vShNormal) > 1e-6 ? vShNormalG : sh_n;\n"             \
    "    sh_nk = dot(vShNormal, vShNormal) > 1e-6 ? normalize(vShNormal) : sh_n;\n"  \
    "    if (uShOn != 0) sh_n = model_normal(vShNormal, sh_n);\n"                     \
    "}\n"
