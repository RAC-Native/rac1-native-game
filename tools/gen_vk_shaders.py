#!/usr/bin/env python3
"""The Vulkan renderer's GLSL shaders, compiled to SPIR-V at build time (CMakeLists.txt): see main()."""

import os
import re
import subprocess
import tempfile
import struct
import sys

SHADOW_UBO_GLSL = """
layout(std140, set = 1, binding = 0) uniform ShadowUbo {
    mat4 uShInvView;
    mat4 uShLight;
    mat4 uShCasc[3];
    mat4 uPtVP;
    vec4 uShCut;
    vec4 uShCam_Pass;
    vec4 uShSun_On;
    vec4 uShParam;
    vec4 uShTexel_SunK;
    vec4 uShKey;
    vec4 uShKeyDir_Str;
    vec4 uShPart_Near;
    vec2 uShProj;
    int uShDebug;
    int uPtN;
    int uShOpaque;
    int _shPad0, _shPad1, _shPad2;
    vec4 uPtPos[96];
    vec4 uPtCol[96];
    vec4 uPtDown[24];
    mat4 uSsrVP;
    vec4 uSsrZ;
    vec4 uSsrSky;
    vec4 uPtAim[96];
};
// the slots' table (mrp_lighting.h kEmissiveSlots): uEmis the emissive surfaces, uMat the materials, uMat2 the grass's - 12 KB, a
// storage buffer of its own (in the UBO it would pass the 16 KB a uniform buffer is guaranteed); MatTable in mrp_lighting.cpp
layout(std430, set = 1, binding = 7) readonly buffer RacMatTable { vec4 uEmis[256]; vec4 uMat[256]; vec4 uMat2[256]; };
#define uShCam (uShCam_Pass.xyz)
#define uShPass (int(uShCam_Pass.w + 0.5))
#define uShSun (uShSun_On.xyz)
#define uShOn (int(uShSun_On.w + 0.5))
#define uShTexel (uShTexel_SunK.xyz)
#define uShSunK (uShTexel_SunK.w)
#define uShKeyDir (uShKeyDir_Str.xyz)
#define uShStrength (uShKeyDir_Str.w)
#define uShPart (uShPart_Near.xyz)
#define uPtNear (uShPart_Near.w)
"""

RAC1_VK_SHADOW_VS = SHADOW_UBO_GLSL + """
layout(location = 7) smooth out vec3 vShWorld;
vec4 sh_clip(vec4 clip) {
    vShWorld = vec3(0.0);
    gl_ClipDistance[0] = 1.0;
    if (uShPass == 0 && uShOn == 0) return clip;
    vec4 wp = uShInvView * vec4(clip.x / uShProj.x, clip.y / uShProj.y, -clip.w, 1.0);
    vShWorld = wp.xyz;
    if (uShPass == 3) return uShLight * vec4(wp.xyz - uShInvView[3].xyz, 0.0);  // (the water's reflections' sky: a direction)
    if (uShPass != 0) {
        gl_ClipDistance[0] = uShCut.w - dot(wp.xyz, uShCut.xyz);
        return uShLight * vec4(wp.xyz, 1.0);
    }
    return clip;
}
"""



def read_c_glsl(path, name):
    """The GLSL of the C string macro `name` (src/game/render/mrp_materials_glsl.inc): its string literals joined, unescaped - the
    OpenGL and the Vulkan shaders share that one text."""
    import ast
    import re
    out = []
    inside = False
    for line in open(path, encoding="utf-8"):
        if line.startswith("#define "):
            inside = line.split()[1] == name
            continue
        if inside:
            for lit in re.findall(r'"(?:[^"\\]|\\.)*"', line):
                out.append(ast.literal_eval(lit))
    return "".join(out)


# the engine's bodies (RAC_ENGINE_DIR: the checkout CMakeLists.txt builds; engine/ without it): the point lights, what glows and the
# surface materials (src/rac/look/*glsl.h, docs/materials.md), the mobys' lights per pixel (model_light.glsl); then what is ours
_ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
_ENGINE = os.environ.get("RAC_ENGINE_DIR") or os.path.join(_ROOT, "engine")
sys.path.insert(0, os.path.join(_ENGINE, "src", "rac", "look"))
import look_glsl  # noqa: E402

LOOK = look_glsl.bodies(os.path.join(_ENGINE, "src"))
_MATERIALS_INC = os.path.join(_ROOT, "src", "game", "render", "mrp_materials_glsl.inc")
NATURE_VS_GLSL = read_c_glsl(_MATERIALS_INC, "RAC1_NATURE_VS")
# (as mrp_shadow_fs, mrp_lighting.cpp, ends)
MATERIALS_GLSL = "".join([
    LOOK["kLightAim"], "#if defined(SH_POINTS) || defined(SH_SPLIT)\n",
    *(LOOK[k] for k in ("kMatCommon", "kMatSky", "kMatLight", "kMatPicture")), read_c_glsl(_MATERIALS_INC, "RAC1_WATER_REFL_FS"),
    *(LOOK[k] for k in ("kMatShimmer", "kLightPointsMoby", "kMatRelief", "kMatGrass")), read_c_glsl(_MATERIALS_INC, "RAC1_WAVES_FS"),
    *(LOOK[k] for k in ("kMatWaves", "kMatSurface")), "#endif\n"])
with open(os.path.join(_ENGINE, "src", "rac", "scene", "shaders", "model_light.glsl"), encoding="utf-8") as _f:
    _MODEL_LIGHT = _f.read()
_PIXEL_INC = os.path.join(_ROOT, "src", "game", "render", "mrp_pixel_light_glsl.inc")
PIXEL_LIGHT_GLSL = _MODEL_LIGHT + read_c_glsl(_PIXEL_INC, "RAC1_MOBY_PIXEL_FS")
WORLD_PIXEL_GLSL = _MODEL_LIGHT + LOOK["kLightWorldNormal"]

RAC1_VK_SHADOW_FS = SHADOW_UBO_GLSL + """
layout(set = 1, binding = 1) uniform sampler2DArrayShadow uShMap;
layout(set = 1, binding = 3) uniform samplerCubeArrayShadow uPtMap;
layout(set = 1, binding = 4) uniform usampler2D uPtTiles;
layout(set = 1, binding = 2) uniform sampler2D uSsrCol;
layout(set = 1, binding = 5) uniform sampler2D uSsrDepth;
#if defined(SH_POINTS) || defined(SH_SPLIT)
float sh_vis = 1.0;
vec4 sh_ptv = vec4(1.0);  /* (the lamps' shadows by their cube, for the materials' highlights) */
#endif
layout(location = 7) smooth in vec3 vShWorld;
float sh_tap(int k, vec3 p) {
    vec4 q = uShCasc[k] * vec4(p, 1.0);
    float r = uShParam.w / (float(textureSize(uShMap, 0).x) * uShPart[k]);
    float s = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            s += texture(uShMap, vec4((q.xy + vec2(x, y) * r) * uShPart[k], float(k), q.z));
    return s / 9.0;
}
bool sh_inside(int k, vec3 p, float m) {
    vec4 q = uShCasc[k] * vec4(p, 1.0);
    return all(greaterThan(q.xy, vec2(m))) && all(lessThan(q.xy, vec2(1.0 - m))) && q.z < 1.0;
}
vec4 sh_state;
vec3 sh_n = vec3(0.0, 0.0, 1.0);
#ifdef SH_PIXEL
vec3 sh_ng = vec3(0.0, 0.0, 1.0), sh_nk = vec3(0.0, 0.0, 1.0);
#endif
void sh_prepare() {
    sh_state = vec4(1.0, 0.0, -1.0, 0.0);
    if (uShPass == 1 || uShOn == 0) return;
    vec3 dx = dFdx(vShWorld), dy = dFdy(vShWorld);
    vec3 n = cross(dx, dy);
    float nl = length(n);
    n = nl > 0.0 ? n / nl : vec3(0.0, 0.0, 1.0);
    if (dot(n, uShCam - vShWorld) < 0.0) n = -n;
    sh_n = n;
    float ndl = dot(n, uShSun);
    float facing = smoothstep(0.0, 0.25, ndl);
#ifdef SH_POINTS
    if (facing <= 0.0 && uShDebug == 0) {
        sh_state = vec4(1.0, 0.0, -1.0, 1.0);
        return;
    }
#endif
    int count = int(uShParam.y);
    float vis = 1.0;
    int casc = -1;
    for (int k = 0; k < count; ++k) {
        vec3 p = vShWorld + n * (uShTexel[k] * 1.5) + uShSun * (uShTexel[k] * 1.0);
        if (!sh_inside(k, p, 0.02)) continue;
        vis = sh_tap(k, p);
        casc = k;
        if (k + 1 < count && !sh_inside(k, p, 0.02 + uShParam.z)) {
            vec3 p2 = vShWorld + n * (uShTexel[k + 1] * 1.5) + uShSun * uShTexel[k + 1];
            vec4 q = uShCasc[k] * vec4(p, 1.0);
            vec2 e = min(q.xy - 0.02, 0.98 - q.xy);
            float t = clamp(min(e.x, e.y) / uShParam.z, 0.0, 1.0);
            vis = mix(sh_tap(k + 1, p2), vis, t);
        }
        break;
    }
#if defined(SH_POINTS) || defined(SH_SPLIT)
    vis = 1.0 - (1.0 - vis) * uShStrength;
    sh_vis = vis;
    vis = 1.0 - (1.0 - vis) * uShSunK;
#endif
    sh_state = vec4(vis, facing, float(casc), 1.0);
}
float sh_aim(int i, vec3 l);""" + LOOK["kLightPoints"] + """vec3 sh_apply_split(vec3 full, vec3 nokey) {
    if (sh_state.w == 0.0) return full;
    if (uShDebug == 2) return vec3(sh_state.x);
    return mix(nokey, full, sh_state.x);
}
#if defined(SH_POINTS) || defined(SH_SPLIT)""" + LOOK["kLightGlow"] + """#endif
vec3 sh_apply(vec3 c) {
    if (sh_state.w == 0.0) return c;
    if (uShDebug == 2) return vec3(sh_state.x * max(sh_state.y, 0.15));
    float k = 1.0 - uShParam.x * (1.0 - sh_state.x) * sh_state.y;
    vec3 o = c * k;
#ifdef SH_POINTS
    if (uShKey.w >= 0.0) {
#ifdef SH_PIXEL
        float ndg = dot(sh_ng, uShKeyDir), nds = dot(sh_nk, uShSun);
#else
        float ndg = dot(sh_n, uShKeyDir), nds = dot(sh_n, uShSun);
#endif
        vec3 kg = uShKey.rgb * max(ndg, uShKey.w * ndg), ks = uShKey.rgb * max(nds, uShKey.w * nds);
        o = max(c + uShSunK * (ks * sh_vis - kg), vec3(0.0));
    }
#endif
    if (uShDebug == 1) {
        int ci = int(sh_state.z);
        vec3 tint = ci == 0 ? vec3(1.0, 0.6, 0.6) : ci == 1 ? vec3(0.6, 1.0, 0.6) : ci == 2 ? vec3(0.6, 0.6, 1.0) : vec3(1.0);
        o *= tint;
    }
    return o;
}
""" + MATERIALS_GLSL

# ---------------------------------------------------------------------------
# 1. gs_draw.cpp shaders
# ---------------------------------------------------------------------------
GS_DRAW_PUSH = """
layout(push_constant) uniform Push {
    vec2 uFb;
    float uScaleX;
    int uRt;
    vec3 uFogCol;
    int uFge;
    vec4 uScrMap;
    int uTme;
    int uTfx;
    int uTcc;
    int uAte;
    int uAtst;
    int uAref;
    int uAfail;
    int uPass;
    int uScrTex;
    int uDate;
    int uDatm;
    int uMipN;
    int uMipLo;
    int uMipLcm;
    int uMipMxl;
    float uMipK;
    float uMipL;
    int _pad0;
    int _pad1;
    int _pad2;
};
"""

GS_DRAW_VS = "#version 450\n" + GS_DRAW_PUSH + """
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aColor;
layout(location = 2) in vec3 aTex;
layout(location = 3) in float aDepth;
layout(location = 4) in float aFog;
layout(location = 5) in vec4 aClamp;
layout(location = 0) out vec4 vColor;
layout(location = 1) out vec3 vTex;
layout(location = 2) out float vFog;
layout(location = 3) flat out vec4 vClamp;
void main() {
    float x = aPos.x / uFb.x * 2.0 - 1.0;
    float y = uRt != 0 ? (aPos.y / uFb.y * 2.0 - 1.0) : (1.0 - aPos.y / uFb.y * 2.0);
    gl_Position = vec4(x * uScaleX, y, aDepth * 2.0 - 1.0, 1.0);
    vColor = aColor;
    vTex = aTex;
    vFog = aFog;
    vClamp = aClamp;
}
"""

GS_DRAW_FS = "#version 450\n" + GS_DRAW_PUSH + """
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vTex;
layout(location = 2) in float vFog;
layout(location = 3) flat in vec4 vClamp;
layout(location = 0, index = 0) out vec4 FragColor;
layout(location = 0, index = 1) out vec4 FragFactor;
layout(set = 0, binding = 0) uniform sampler2D uTexture;
layout(set = 0, binding = 1) uniform sampler2D uScreen;
layout(set = 0, binding = 2) uniform sampler2D uMip1;
layout(set = 0, binding = 3) uniform sampler2D uMip2;
layout(set = 0, binding = 4) uniform sampler2D uMip3;
void main() {
    if (uDate != 0) {
        bool b7 = texelFetch(uScreen, ivec2(gl_FragCoord.xy), 0).a > 254.0 / 255.0;
        if ((uDatm == 0) == b7) discard;
    }
    vec4 c = vColor;
    vec4 o = c;
    if (uTme != 0) {
        vec2 st = vTex.xy / vTex.z;
        vec4 t;
        if (uScrTex != 0) {
            t = texelFetch(uScreen, ivec2(uScrMap.x + uScrMap.y * st.x, uScrMap.z + uScrMap.w * st.y), 0);
            t.a = t.a * (128.0 / 255.0);
        } else {
            int idx = 0;
            if (uMipN > 0) {
                float lod = uMipLcm != 0 ? uMipK : log2(1.0 / max(abs(vTex.z), 1e-20)) * uMipL + uMipK;
                int level = lod <= 0.0 ? 0 : min(int(floor(lod + 0.5)), uMipMxl);
                idx = clamp(level - uMipLo, 0, uMipN);
            }
            if (vClamp.x <= vClamp.z) st = clamp(st, vClamp.xy, vClamp.zw);
            if (idx == 0) t = texture(uTexture, st);
            else if (idx == 1) t = texture(uMip1, st);
            else if (idx == 2) t = texture(uMip2, st);
            else t = texture(uMip3, st);
        }
        if (uTfx == 0) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = uTcc != 0 ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (uTfx == 1) { o.rgb = t.rgb; o.a = uTcc != 0 ? t.a : c.a; }
        else if (uTfx == 2) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = uTcc != 0 ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = uTcc != 0 ? t.a : c.a; }
    }
    o = clamp(o, 0.0, 1.0);
    if (uFge != 0) {
        float f = vFog / 255.0;
        o.rgb = o.rgb * f + uFogCol * (1.0 - f);
    }
    float a = o.a * 255.0;
    if (uAte != 0) {
        bool pass = true;
        if (uAtst == 0) pass = false;
        else if (uAtst == 2) pass = a < float(uAref);
        else if (uAtst == 3) pass = a <= float(uAref);
        else if (uAtst == 4) pass = abs(a - float(uAref)) < 0.5;
        else if (uAtst == 5) pass = a >= float(uAref);
        else if (uAtst == 6) pass = a > float(uAref);
        else if (uAtst == 7) pass = abs(a - float(uAref)) >= 0.5;
        if (!pass && uPass == 0 && (uAfail == 0 || uAfail == 2)) discard;
        if (!pass && uPass == 1 && uAfail != 2) discard;
    }
    FragColor = uRt != 0 ? o : vec4(o.rgb, min(o.a * (255.0 / 128.0), 1.0));
    FragFactor = vec4(min(o.a * (255.0 / 128.0), 1.0));
}
"""

# ---------------------------------------------------------------------------
# 2. mrp_fx.cpp shaders
# ---------------------------------------------------------------------------
MRP_FX_PUSH = """
layout(push_constant) uniform Push {
    mat4 uVP;
    vec4 uFrame;
    vec4 uXyOff;
    int uMode;
    int uShade;
    int uPass;
    int _pad;
};
"""

MRP_FX_VS = "#version 450\n" + MRP_FX_PUSH + """
layout(location = 0) in vec4 aWorld;
layout(location = 1) in vec3 aStq;
layout(location = 2) in float aFog;
layout(location = 3) in uvec4 aRgba;
layout(location = 4) in uvec4 aTex;
layout(location = 5) in vec3 aVu;
layout(location = 0) smooth out vec3 vStq;
layout(location = 1) noperspective out vec4 vColor;
layout(location = 2) flat out vec4 vFlat;
layout(location = 3) noperspective out float vFog;
layout(location = 4) flat out uvec4 vTex;
void main() {
    if (uMode == 0) {
        gl_Position = uVP * aWorld;
    } else {
        float sx = uFrame.z / (uFrame.x * 0.5), sy = 1.0 / (uFrame.y * 0.5);
        gl_Position = vec4((aVu.x - uXyOff.x) * sx, -(aVu.y - uXyOff.y) * sy, 2.0 * (uXyOff.z + uXyOff.w * aVu.z) - 1.0, 1.0);
    }
    vStq = aStq;
    vColor = vec4(aRgba) / 255.0;
    vFlat = vColor;
    vFog = aFog;
    vTex = aTex;
}
"""

MRP_FX_FS = "#version 450\n" + MRP_FX_PUSH + """
layout(set = 0, binding = 0) uniform sampler2DArray uAtlas;
layout(location = 0) smooth in vec3 vStq;
layout(location = 1) noperspective in vec4 vColor;
layout(location = 2) flat in vec4 vFlat;
layout(location = 3) noperspective in float vFog;
layout(location = 4) flat in uvec4 vTex;
layout(location = 0, index = 0) out vec4 FragColor;
layout(location = 0, index = 1) out vec4 FragFactor;
ivec2 wrapc(ivec2 c, ivec2 sz, bool rs, bool rt) {
    c.x = rs ? ((c.x % sz.x) + sz.x) % sz.x : clamp(c.x, 0, sz.x - 1);
    c.y = rt ? ((c.y % sz.y) + sz.y) % sz.y : clamp(c.y, 0, sz.y - 1);
    return c;
}
void main() {
    uint fl = vTex.z;
    bool tme = (fl & 1u) != 0u, iip = ((fl >> 4) & 1u) != 0u, fge = ((fl >> 5) & 1u) != 0u, ate = ((fl >> 6) & 1u) != 0u;
    uint tfx = (fl >> 1) & 3u, tcc = (fl >> 3) & 1u, atst = (fl >> 7) & 7u, aref = (fl >> 10) & 0xffu, afail = (fl >> 22) & 3u;
    bool lin = ((fl >> 18) & 1u) != 0u, rs = ((fl >> 19) & 1u) != 0u, rt = ((fl >> 20) & 1u) != 0u;
    vec4 c = iip ? vColor : vFlat;
    vec4 o = c;
    if (tme) {
        ivec2 sz = ivec2(int(vTex.y & 0xffffu), int(vTex.y >> 16));
        vec2 uv = vStq.xy / vStq.z * vec2(sz);
        int layer = int(vTex.x);
        vec4 t;
        if (lin) {
            vec2 p = uv - 0.5;
            ivec2 i0 = ivec2(floor(p));
            vec2 f = p - vec2(i0);
            vec4 t00 = texelFetch(uAtlas, ivec3(wrapc(i0, sz, rs, rt), layer), 0);
            vec4 t10 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(1, 0), sz, rs, rt), layer), 0);
            vec4 t01 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(0, 1), sz, rs, rt), layer), 0);
            vec4 t11 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(1, 1), sz, rs, rt), layer), 0);
            t = mix(mix(t00, t10, f.x), mix(t01, t11, f.x), f.y);
        } else {
            t = texelFetch(uAtlas, ivec3(wrapc(ivec2(floor(uv)), sz, rs, rt), layer), 0);
        }
        if (tfx == 0u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = tcc != 0u ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (tfx == 1u) { o.rgb = t.rgb; o.a = tcc != 0u ? t.a : c.a; }
        else if (tfx == 2u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a : c.a; }
        if (uShade == 2) o.rgb = t.rgb;
    }
    if (uShade == 1) o.rgb = c.rgb;
    o = clamp(o, 0.0, 1.0);
    if (fge) {
        uint fc = vTex.w;
        vec3 fogcol = vec3(float(fc & 0xffu), float((fc >> 8) & 0xffu), float((fc >> 16) & 0xffu)) / 255.0;
        float f = vFog / 255.0;
        o.rgb = o.rgb * f + fogcol * (1.0 - f);
    }
    float a = o.a * 255.0;
    if (ate) {
        bool pass = true;
        if (atst == 0u) pass = false;
        else if (atst == 2u) pass = a < float(aref);
        else if (atst == 3u) pass = a <= float(aref);
        else if (atst == 4u) pass = abs(a - float(aref)) < 0.5;
        else if (atst == 5u) pass = a >= float(aref);
        else if (atst == 6u) pass = a > float(aref);
        else if (atst == 7u) pass = abs(a - float(aref)) >= 0.5;
        if (!pass && uPass == 0 && (afail == 0u || afail == 2u)) discard;
        if (!pass && uPass == 1 && afail != 2u) discard;
    }
    float as = min(o.a * (255.0 / 128.0), 1.0);
    uint bk = (fl >> 24) & 3u;
    if (bk == 1u || bk == 2u) {
        FragColor = vec4(o.rgb * as, as);
        FragFactor = vec4(bk == 1u ? 1.0 : 1.0 - as);
    } else {
        FragColor = vec4(o.rgb, as);
        FragFactor = vec4(0.0);
    }
}
"""

# the program 7 surfaces (mrp_fx.cpp kV7Vs / kV7Fs): the effects' fragment shader with the program's fog and the modern lighting
MRP_VU7_PUSH = """
layout(push_constant) uniform Push {
    mat4 uVP;
    int uShade;
    int uPass;
    int uRtMode;  // (RAC1_RT: the ray-traced variant's mode, mrp_rt.h; 0 elsewhere)
    int _pad1;
};
"""

MRP_VU7_VS = "#version 450\n" + MRP_VU7_PUSH + RAC1_VK_SHADOW_VS + """
layout(location = 0) in vec3 aWorld;
layout(location = 1) in vec3 aStq;
layout(location = 2) in float aFogW;
layout(location = 3) in uvec4 aRgba;
layout(location = 4) in uvec4 aTex;
layout(location = 5) in vec2 aFogC;
layout(location = 6) in uint aEmis;
layout(location = 7) in float aDepth;
layout(location = 0) smooth out vec3 vStq;
layout(location = 1) noperspective out vec4 vColor;
layout(location = 2) flat out vec4 vFlat;
layout(location = 3) noperspective out float vFogW;
layout(location = 4) flat out vec2 vFogC;
layout(location = 5) flat out uvec4 vTex;
layout(location = 6) flat out uint vEmis;
void main() {
    gl_Position = sh_clip(uVP * vec4(aWorld, 1.0));
    if (aDepth < 1.5) gl_Position.z = aDepth * gl_Position.w;  // (the GS's depth, as the OpenGL shader)
    vStq = aStq;
    vColor = vec4(aRgba) / 255.0;
    vFlat = vColor;
    vFogW = aFogW;
    vFogC = aFogC;
    vTex = aTex;
    vEmis = aEmis;
}
"""

MRP_VU7_FS = "#version 450\n#define SH_SPLIT 1\n#define RAC_LOOK_WAVES 1\n" + MRP_VU7_PUSH + RAC1_VK_SHADOW_FS + """
layout(set = 0, binding = 0) uniform sampler2DArray uAtlas;
layout(location = 0) smooth in vec3 vStq;
layout(location = 1) noperspective in vec4 vColor;
layout(location = 2) flat in vec4 vFlat;
layout(location = 3) noperspective in float vFogW;
layout(location = 4) flat in vec2 vFogC;
layout(location = 5) flat in uvec4 vTex;
layout(location = 6) flat in uint vEmis;
layout(location = 0, index = 0) out vec4 FragColor;
layout(location = 0, index = 1) out vec4 FragFactor;
ivec2 wrapc(ivec2 c, ivec2 sz, bool rs, bool rt) {
    c.x = rs ? ((c.x % sz.x) + sz.x) % sz.x : clamp(c.x, 0, sz.x - 1);
    c.y = rt ? ((c.y % sz.y) + sz.y) % sz.y : clamp(c.y, 0, sz.y - 1);
    return c;
}
void main() {
    sh_prepare();
    uint fl = vTex.z;
    bool tme = (fl & 1u) != 0u, iip = ((fl >> 4) & 1u) != 0u, fge = ((fl >> 5) & 1u) != 0u, ate = ((fl >> 6) & 1u) != 0u;
    uint tfx = (fl >> 1) & 3u, tcc = (fl >> 3) & 1u, atst = (fl >> 7) & 7u, aref = (fl >> 10) & 0xffu, afail = (fl >> 22) & 3u;
    bool lin = ((fl >> 18) & 1u) != 0u, rs = ((fl >> 19) & 1u) != 0u, rt = ((fl >> 20) & 1u) != 0u;
    vec4 c = iip ? vColor : vFlat;
    vec3 c_game = c.rgb;
#ifdef RAC1_RT
    // (RAC1_RT's half-resolution trace: no surface the 3D hides - its own depth is the seas' alone - and no lighting, the reflection alone)
    bool rt_half = ((uRtMode >> 6) & 3) == 1;
    if (rt_half && uMat[0].w != 0.0) {
        vec2 ouv;
        float odz = sm_ssr_dz(vShWorld, ouv);
        if (ouv.x >= 0.0 && odz > 0.5 + 0.03 * length(uShCam - vShWorld)) discard;  // (clearly behind: an edge's own pixels kept)
    }
    if (!rt_half)
#endif
    c.rgb = sh_points(sh_apply_split(c.rgb, c.rgb * 0.45));
    vec4 o = c;
    // (flag 27: Surface Detail's water put over its texture's average colour where it stands for what lies under it - the average and
    // the texture's size packed with the layer; dav the change of the colour with the average for the texel)
    bool wat = ((fl >> 27) & 1u) != 0u;
    vec3 dav = vec3(0.0);
    if (tme) {
        ivec2 sz = wat ? ivec2(int(vTex.y & 0xffu) + 1, int((vTex.y >> 8) & 0xffu) + 1) : ivec2(int(vTex.y & 0xffffu), int(vTex.y >> 16));
        vec2 uv = sh_mat_uv(vStq.xy / vStq.z, vEmis) * vec2(sz);  // (lava, mud, quicksand: the materials' slow flow)
        int layer = wat ? int(vTex.x & 0xffffu) : int(vTex.x);
        vec4 t;
        if (lin) {
            vec2 p = uv - 0.5;
            ivec2 i0 = ivec2(floor(p));
            vec2 f = p - vec2(i0);
            vec4 t00 = texelFetch(uAtlas, ivec3(wrapc(i0, sz, rs, rt), layer), 0);
            vec4 t10 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(1, 0), sz, rs, rt), layer), 0);
            vec4 t01 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(0, 1), sz, rs, rt), layer), 0);
            vec4 t11 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(1, 1), sz, rs, rt), layer), 0);
            t = mix(mix(t00, t10, f.x), mix(t01, t11, f.x), f.y);
        } else {
            t = texelFetch(uAtlas, ivec3(wrapc(ivec2(floor(uv)), sz, rs, rt), layer), 0);
        }
        if (tfx == 0u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = tcc != 0u ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (tfx == 1u) { o.rgb = t.rgb; o.a = tcc != 0u ? t.a : c.a; }
        else if (tfx == 2u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a : c.a; }
        o.rgb = sh_emissive(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, vEmis);
        o.rgb = sh_material(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, tfx == 1u ? vec3(1.0) : c.rgb * (255.0 / 128.0), vEmis);
        if (wat) dav = (vec3(float((vTex.x >> 16) & 0xffu), float(vTex.x >> 24), float((vTex.y >> 16) & 0xffu)) / 255.0 - t.rgb) * (tfx == 1u ? vec3(1.0) : c.rgb * (255.0 / 128.0));
        if (uShade == 2) o.rgb = t.rgb;
    }
    if (uShade == 1) o.rgb = c.rgb;
    o = clamp(o, 0.0, 1.0);
    if (fge) {
        uint fc = vTex.w;
        vec3 fogcol = vec3(float(fc & 0xffu), float((fc >> 8) & 0xffu), float((fc >> 16) & 0xffu)) / 255.0;
        float fw = min(max(vFogW, vFogC.x), vFogC.y);
        float f = float(uint(max(fw, 0.0)) & 0xffu) / 255.0;
        o.rgb = o.rgb * f + fogcol * (1.0 - f);
        dav *= f;
    }
    float a = o.a * 255.0;
    if (ate) {
        bool pass = true;
        if (atst == 0u) pass = false;
        else if (atst == 2u) pass = a < float(aref);
        else if (atst == 3u) pass = a <= float(aref);
        else if (atst == 4u) pass = abs(a - float(aref)) < 0.5;
        else if (atst == 5u) pass = a >= float(aref);
        else if (atst == 6u) pass = a > float(aref);
        else if (atst == 7u) pass = abs(a - float(aref)) >= 0.5;
        if (!pass && uPass == 0 && (afail == 0u || afail == 2u)) discard;
        if (!pass && uPass == 1 && afail != 2u) discard;
    }
#ifdef RAC1_RT
    if (((uRtMode >> 6) & 3) == 1) {  // (RAC1_RT's half-resolution trace: the reflection and its distance, the water's pixels alone)
        if (sm_rt_out_d < 0.0) discard;
        FragColor = vec4(sm_rt_out, sm_rt_out_d);
        FragFactor = vec4(0.0);
        return;
    }
#endif
    float as = min(o.a * (255.0 / 128.0), 1.0), aw = as;
    uint bk = (fl >> 24) & 3u;
    // (Reactive Water, mrp_waves.h: flag 28 a sea that shows the waves, 29 one the GS blends by a fixed alpha - FOGCOL's top byte - and
    // not its texture's, 30 one of its class's several layers)
    bool wave = ((fl >> 28) & 1u) != 0u, fixa = ((fl >> 29) & 1u) != 0u;
    if (fixa) as = min(float(vTex.w >> 24) / 128.0, 1.0);
    if (wave && ((fl >> 30) & 1u) != 0u) wv_layer();
    if (bk == 1u || bk == 2u) {
        vec3 pm = o.rgb * as;
        if (bk == 2u && wat && sm_w_open > 0.0) {  /* (Surface Detail's water standing for what lies under it: over its own average) */
            pm += clamp(o.rgb + dav, 0.0, 1.0) * ((1.0 - as) * sm_w_open);
            as += (1.0 - as) * sm_w_open;
        }
        float whole = 1.0;
        if (wave && bk == 2u) wv_over(pm, as);  /* (what lies under less at a flat angle, and bent; the waves' own light) */
        else if (wave) wv_over(pm, whole);      /* (added to the picture: the light alone) */
        FragColor = vec4(pm, fixa ? aw : as);
        FragFactor = vec4(bk == 1u ? 1.0 : 1.0 - as);
    } else {
        float whole = 1.0;
        if (wave) wv_over(o.rgb, whole);
        FragColor = vec4(o.rgb, as);
        FragFactor = vec4(0.0);
    }
}
"""

# RAC1_RT=1 (testing, ray tracing: src/game/render/mrp_rt.h): the surfaces' fragment shader whose water traces its reflection
# (sm_water_rt) against the level's top level and shades the hit (set 2); GLSL 4.60 for GL_EXT_ray_query, the textures' array indexed
# per pixel (GL_EXT_nonuniform_qualifier)
MRP_VU7_FS_RT = MRP_VU7_FS.replace("#version 450\n", "#version 460\n#extension GL_EXT_ray_query : require\n#extension GL_EXT_nonuniform_qualifier : require\n#define RAC1_RT 1\n", 1)
# its half-resolution trace's variant (mrp_fx.cpp): the depth tested before the shader (the trace pass only shades the nearest sea
# surface a depth pass left - pass 3 returns at once: that depth pass)
MRP_VU7_FS_RT_HALF = MRP_VU7_FS_RT.replace("void main() {\n    sh_prepare();",
                                           "layout(early_fragment_tests) in;\nvoid main() {\n    if (((uRtMode >> 6) & 3) == 3) return;\n    sh_prepare();", 1)
assert MRP_VU7_FS_RT_HALF != MRP_VU7_FS_RT
# and the variant reading that trace (RAC1_RT_UPSAMPLE: no ray query left in it, the sea's own registers)
MRP_VU7_FS_RT_UP = MRP_VU7_FS_RT.replace("#define RAC1_RT 1\n", "#define RAC1_RT 1\n#define RAC1_RT_UPSAMPLE 1\n", 1)

# ---------------------------------------------------------------------------
# 3. mrp_shadows.cpp shaders
# ---------------------------------------------------------------------------
MRP_SHADOWS_FACE_VS = """#version 450
layout(location = 0) in vec3 aPos;
layout(push_constant) uniform Push { mat4 uVP; };
void main() {
    gl_Position = uVP * vec4(aPos, 1.0);
}
"""

MRP_SHADOWS_FACE_FS = """#version 450
void main() {}
"""

MRP_SHADOWS_DARK_VS = """#version 450
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
"""

MRP_SHADOWS_DARK_FS = """#version 450
layout(push_constant) uniform Push { vec4 uColor; };
layout(location = 0) out vec4 oCol;
void main() { oCol = uColor; }
"""

# ---------------------------------------------------------------------------
# 4. mrp_tfrag_gpu.cpp compute shader (a copy without its comments: a change there goes here too; no fma, which a Vulkan
# device may make a multiply and an add: RADV does)
# ---------------------------------------------------------------------------
MRP_TFRAG_CS = """#version 460
layout(local_size_x = 64) in;
struct Draw { uint image, nq, plan, colour, col_addr, col_count, view, consts, vbase, ibase, rbase, flags, wview, p1, p2, p3; };
layout(std430, set = 0, binding = 0) readonly buffer Draws { Draw draws[]; };
layout(std430, set = 0, binding = 1) readonly buffer Images { uvec4 images[]; };
layout(std430, set = 0, binding = 2) readonly buffer Plans { uint plans[]; };
layout(std430, set = 0, binding = 3) readonly buffer Cols { uint cols[]; };
layout(std430, set = 0, binding = 4) readonly buffer Views { double views[]; };
layout(std430, set = 0, binding = 5) readonly buffer VuViews { float vuviews[]; };
layout(std430, set = 0, binding = 6) readonly buffer Consts { uvec4 consts[]; };
layout(std430, set = 0, binding = 7) readonly buffer Runs { uvec4 runs[]; };
struct V { float wp0, wp1, wp2, wp3, vu0, vu1, vu2, vu3, s, t, q, lodq; uint rgba; float fog; uint word, layer, st0, st1; };
layout(std430, set = 0, binding = 8) writeonly buffer OutV { V outv[]; };
layout(std430, set = 0, binding = 9) writeonly buffer OutI { uint outi[]; };
#ifdef TF_NORMALS
layout(std430, set = 0, binding = 10) readonly buffer Norms { uint norms[]; };  // the vertices' normals, a word where Cols has their colour (Per-Pixel Lighting)
#endif

shared uvec4 vu[0x148];
shared uvec4 kc[14];
shared uint fl[2048];
#ifdef TF_NORMALS
shared vec3 nv[0xa4];  // the records' normals: a record's colour lies at col_addr + 2 k, k its normal's index here
uint nv_at(uint rec) { return min((rec + 1u - draws[gl_WorkGroupID.x].col_addr) >> 1, 0xa4u); }
vec3 nv_get(uint rec) { uint k = nv_at(rec); return k < 0xa4u ? nv[k] : vec3(0.0); }
#endif

float ftz(float x) {
    uint u = floatBitsToUint(x);
    return (u & 0x7f800000u) == 0u ? uintBitsToFloat(u & 0x80000000u) : x;
}
float chop(float s, float e) {
    if (e == 0.0 || s == 0.0 || isinf(s) || isnan(s)) return ftz(s);
    if ((e < 0.0) != (s < 0.0)) s = uintBitsToFloat(floatBitsToUint(s) - 1u);
    return ftz(s);
}
float addz(float a, float b) {
    precise float x = ftz(a);
    precise float y = ftz(b);
    precise float s = x + y;
    precise float bb = s - x;
    precise float e = (x - (s - bb)) + (y - bb);
    return chop(s, e);
}
float subz(float a, float b) { return addz(a, -b); }
float mulz(float a, float b) {
    uint ua = floatBitsToUint(a), ub = floatBitsToUint(b), sg = (ua ^ ub) & 0x80000000u;
    int ea = int((ua >> 23) & 0xffu), eb = int((ub >> 23) & 0xffu);
    if (ea == 255 || eb == 255) return ftz(a) * ftz(b);
    if (ea == 0 || eb == 0) return uintBitsToFloat(sg);
    uint hi, lo;
    umulExtended((ua & 0x7fffffu) | 0x800000u, (ub & 0x7fffffu) | 0x800000u, hi, lo);
    int e = ea + eb - 127;
    uint m;
    if ((hi & 0x8000u) != 0u) {
        m = (hi << 8) | (lo >> 24);
        ++e;
    } else {
        m = (hi << 9) | (lo >> 23);
    }
    if (e >= 255) return uintBitsToFloat(sg | 0x7f7fffffu);
    if (e <= 0) return uintBitsToFloat(sg);
    return uintBitsToFloat(sg | (uint(e) << 23) | (m & 0x7fffffu));
}
bool prod_le(float q, float d, float n) {
    uint uq = floatBitsToUint(q), ud = floatBitsToUint(d), un = floatBitsToUint(n);
    uint hi, lo;
    umulExtended((uq & 0x7fffffu) | 0x800000u, (ud & 0x7fffffu) | 0x800000u, hi, lo);
    int k = int(un >> 23) - int(uq >> 23) - int(ud >> 23) + 150;
    uint mn = (un & 0x7fffffu) | 0x800000u;
    uint nhi = mn >> (32 - k), nlo = mn << k;
    return hi < nhi || (hi == nhi && lo <= nlo);
}
vec4 add4(vec4 a, vec4 b) { return vec4(addz(a.x, b.x), addz(a.y, b.y), addz(a.z, b.z), addz(a.w, b.w)); }
vec4 mul4(vec4 a, vec4 b) { return vec4(mulz(a.x, b.x), mulz(a.y, b.y), mulz(a.z, b.z), mulz(a.w, b.w)); }
vec4 mul4s(vec4 a, float b) { return vec4(mulz(a.x, b), mulz(a.y, b), mulz(a.z, b), mulz(a.w, b)); }
float divz(float a, float b) {
    a = ftz(a);
    b = ftz(b);
    precise float q0 = a / b;
    if (isinf(q0) || isnan(q0) || q0 == 0.0) return ftz(q0);
    uint sg = floatBitsToUint(q0) & 0x80000000u;
    float n = abs(a), d = abs(b), q = abs(q0);
    for (int i = 0; i < 4; ++i) {
        if ((floatBitsToUint(q) & 0x7f800000u) == 0u) return uintBitsToFloat(sg);
        if (prod_le(q, d, n)) break;
        q = uintBitsToFloat(floatBitsToUint(q) - 1u);
    }
    for (int i = 0; i < 4; ++i) {
        float q1 = uintBitsToFloat(floatBitsToUint(q) + 1u);
        if (isinf(q1) || !prod_le(q1, d, n)) break;
        q = q1;
    }
    return uintBitsToFloat(floatBitsToUint(q) | sg);
}
double dstep(double s) {
    uvec2 u = unpackDouble2x32(s);
    if (u.x == 0u) { u.x = 0xffffffffu; u.y -= 1u; } else u.x -= 1u;
    return packDouble2x32(u);
}
double dchop(double s, double e) {
    if (e == 0.0LF || s == 0.0LF) return s;
    if ((e < 0.0LF) != (s < 0.0LF)) s = dstep(s);
    return s;
}
double daddz(double a, double b) {
    precise double s = a + b;
    precise double bb = s - a;
    precise double e = (a - (s - bb)) + (b - bb);
    return dchop(s, e);
}
double dmulz(double a, double b) {
    precise double p = a * b;
    precise double ca = a * 134217729.0LF, cb = b * 134217729.0LF;
    precise double ah = ca - (ca - a), bh = cb - (cb - b);
    precise double al = a - ah, bl = b - bh;
    precise double e = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
    return dchop(p, e);
}
float d2fz(double d) {
    uvec2 u = unpackDouble2x32(d);
    uint sign = u.y & 0x80000000u;
    int e = int((u.y >> 20) & 0x7ffu) - 1023 + 127;
    if (e <= 0) return uintBitsToFloat(sign);
    if (e >= 255) return uintBitsToFloat(sign | 0x7f7fffffu);
    return uintBitsToFloat(sign | uint(e) << 23 | (u.y & 0xfffffu) << 3 | u.x >> 29);
}

uvec4 at(uint a) { return a < 0x148u ? vu[a] : uvec4(0u); }
float fa(uint a, uint l) { return uintBitsToFloat(at(a)[l]); }
float kf(uint c, uint l) { return uintBitsToFloat(kc[c - 0x290u][l]); }
uint u16(uint a, uint l) { return at(a)[l] & 0xffffu; }
vec4 ld(uint a) { return uintBitsToFloat(at(a)); }
vec4 itof0(uint a) { return vec4(ivec4(at(a))); }
void st(uint a, vec4 v) { if (a < 0x148u) vu[a] = floatBitsToUint(v); }
vec4 xform(vec4 p) {
    vec4 a = ld(8u);
    a = add4(a, mul4s(ld(5u), p.x));
    a = add4(a, mul4s(ld(6u), p.y));
    return add4(a, mul4s(ld(7u), p.z));
}
float fmin_(float a, float b) { return b < a ? b : a; }
float fmax_(float a, float b) { return a < b ? b : a; }
int ftoi(float v) {
    if (isnan(v)) return 0x7fffffff;
    if (!(v < 2147483648.0)) return 0x7fffffff;
    if (!(v > -2147483648.0)) return int(0x80000000u);
    return int(v);
}

void step_iter(uint kind, uint band, uint a, uint b, uint k) {
    if (kind == 0u) {
        uint ad = a + 2u * k;
        vec4 p = xform(itof0(ad));
        vec4 c = itof0(ad + 1u);
        st(ad, p);
        st(ad + 1u, c);
    } else if (kind <= 2u) {
        float kx = kf(band, 0u), ky = kf(band, 1u), cx = kf(band + 2u, 0u), cy = kf(band + 2u, 1u), thr = kf(band, 3u);
        float mx = kf(0x291u, 0u), my = kf(0x291u, 1u);
        uint via = a + k;
        uint rec = u16(via, 3u);
        uint pvi = at(b + k / 4u)[k % 4u] & 0xffffu;
        uint r1 = u16(pvi, 3u), r2 = u16(via, 2u);
        vec4 p = xform(itof0(rec));
        vec4 c = itof0(rec + 1u);
        vec4 P1 = ld(r1), C1 = ld(r1 + 1u), P2 = ld(r2), C2 = ld(r2 + 1u);
        float fx = addz(mulz(cx, 1.0), mulz(kx, p.w));
        float fy = addz(mulz(cy, 1.0), mulz(ky, p.w));
        fx = fmax_(fmin_(fx, mx), 0.0);
        fy = fmax_(fmin_(fy, my), 0.0);
        vec4 S = add4(P1, P2);
        vec4 SC = add4(C1, C2);
        vec4 po = add4(mul4s(S, fx), mul4s(p, fy));
        vec4 co = add4(mul4s(SC, fx), mul4s(c, fy));
        float d1 = subz(P1.w, thr);
        float d2 = subz(P2.w, thr);
        if (kind == 2u && d1 < 0.0 && d2 < 0.0) {
            vu[via] = at(pvi);
            return;
        }
        st(rec, po);
        st(rec + 1u, co);
#ifdef TF_NORMALS  // (the normal goes toward the parents' as the colour does)
        uint nk = nv_at(rec);
        if (nk < 0xa4u) nv[nk] = (nv_get(r1) + nv_get(r2)) * fx + nv[nk] * fy;
#endif
    } else {
        float thr = kf(band, 3u);
        uint la = a + k;
        uint vi = at(b + k / 4u)[k % 4u] & 0xffffu;
        uint ra = u16(la, 2u), rb = u16(vi, 3u);
        float d1 = subz(fa(ra, 3u), thr);
        float d2 = subz(fa(rb, 3u), thr);
        if (d1 < 0.0 && d2 < 0.0) vu[la] = at(vi);
    }
}

void main() {
    Draw d = draws[gl_WorkGroupID.x];
    uint tid = gl_LocalInvocationID.x;
    for (uint q = tid; q < 0x148u; q += 64u) vu[q] = q < d.nq ? images[d.image + q] : uvec4(0u);
    if (tid < 14u) kc[tid] = consts[d.consts * 14u + tid];
    for (uint j = tid; j < 2048u; j += 64u) fl[j] = 0u;
    barrier();
    if (tid < 16u) vu[5u + tid / 4u][tid % 4u] = floatBitsToUint(vuviews[d.view * 16u + tid]);
    barrier();
    for (uint k = tid; k < min(d.col_count, 0x148u); k += 64u) {
        uint w = d.colour != 0xffffffffu ? cols[d.colour + k] : 0u;
        if (d.col_addr + 2u * k < 0x148u) vu[d.col_addr + 2u * k] = uvec4(w & 0xffu, (w >> 8) & 0xffu, (w >> 16) & 0xffu, w >> 24);
#ifdef TF_NORMALS
        if (k < 0xa4u) {
            int np = d.colour != 0xffffffffu && d.colour + k < uint(norms.length()) ? int(norms[d.colour + k]) : 0;
            nv[k] = vec3((ivec3(np) << ivec3(22, 12, 2)) >> 22) * (1.0 / 511.0);
        }
#endif
    }
    barrier();
    uint P = d.plan;
    uint hdr = plans[P];
    uint nsteps = min(hdr & 0xffu, 4u);
    int form = int((hdr >> 8) & 7u);
    uint nv = min(plans[P + 1u], 8192u);
    uint sp = P + 3u;
    for (uint si = 0u; si < nsteps; ++si) {
        uint w0 = plans[sp], w1 = plans[sp + 1u], n = min(plans[sp + 2u], 1312u);
        sp += 3u;
        uint kind = w0 & 0xffu, band = w0 >> 16, a = w1 & 0xffffu, b = w1 >> 16;
        if ((w0 & 0x100u) != 0u) {
            if (tid == 0u)
                for (uint k = 0u; k < n; ++k) step_iter(kind, band, a, b, k);
        } else {
            for (uint k = tid; k < n; k += 64u) step_iter(kind, band, a, b, k);
        }
        memoryBarrierShared();
        barrier();
    }
    uint vp = sp;
    bool bform = form == 4;
    if (bform) form = 3;
    bool guard = (form == 1 || form == 3) && (d.flags & 0x80000000u) == 0u;
    uint tex = u16(4u, 3u);
    float stoff = (form == 1 || bform) ? fa(tex + 1u, 3u) : kf(0x291u, 2u);
    vec4 c0 = uintBitsToFloat(kc[0]), c4 = uintBitsToFloat(kc[8]), c5 = uintBitsToFloat(kc[5]), c6 = uintBitsToFloat(kc[6]);
    if (guard) {
        for (uint j = tid; j < nv; j += 64u) {
            uint rec = u16(plans[vp + 2u * j] & 0xffffu, 3u);
            vec4 Pj = form <= 1 ? ld(rec) : xform(itof0(rec));
            vec4 g = mul4(Pj, c6);
            float w = abs(g.w);
            uint f = 0u;
            if (g.x > w) f |= 1u;
            if (g.x < -w) f |= 2u;
            if (g.y > w) f |= 4u;
            if (g.y < -w) f |= 8u;
            if (g.z > w) f |= 16u;
            if (g.z < -w) f |= 32u;
            if (f != 0u) atomicOr(fl[j >> 2], f << (8u * (j & 3u)));
        }
        memoryBarrierShared();
        barrier();
    }
    for (uint j = tid; j < nv; j += 64u) {
        uint v0 = plans[vp + 2u * j], v1 = plans[vp + 2u * j + 1u];
        uint via = v0 & 0xffffu, pos = (v0 >> 16) & 3u;
        uint rec = u16(via, 3u);
        vec4 Pj = form <= 1 ? ld(rec) : xform(itof0(rec));
        vec4 hp = Pj;
        float s0 = subz(fa(via, 0u), stoff);
        float t0 = subz(fa(via, 1u), stoff);
        float q0 = subz(addz(1.0, stoff), stoff);
        bool adc = false;
        if (guard && !bform) {
            uint h = 0u;
            if ((v0 & (1u << 18)) != 0u) h |= (fl[j >> 2] >> (8u * (j & 3u))) & 0xffu;
            if (pos >= 1u && (plans[vp + 2u * (j - 1u)] & (1u << 18)) != 0u) h |= (fl[(j - 1u) >> 2] >> (8u * ((j - 1u) & 3u))) & 0xffu;
            if (pos >= 2u && (plans[vp + 2u * (j - 2u)] & (1u << 18)) != 0u) h |= (fl[(j - 2u) >> 2] >> (8u * ((j - 2u) & 3u))) & 0xffu;
            adc = h != 0u;
        }
        float q = divz(c0.x, Pj.w);
        float qq = mulz(q0, q);
        float ss = mulz(s0, q);
        float tt = mulz(t0, q);
        float fw = addz(Pj.w, c5.w);
        if (form == 3) { fw = fmin_(fw, c0.z); fw = fmax_(fw, c0.y); }
        else { fw = fmax_(fw, c0.y); fw = fmin_(fw, c0.z); }
        if (adc) fw = addz(fw, c0.w);
        uvec4 rgba;
        if (form <= 1) {
            vec4 C = mul4(ld(rec + 1u), c4);
            rgba = uvec4(ftoi(C.x), ftoi(C.y), ftoi(C.z), ftoi(C.w));
        } else {
            rgba = at(rec + 1u);
        }
        uint xyzf3 = uint(ftoi(mulz(fw, 16.0)));
        uint wv = d.wview * 16u;
        double h0 = double(hp.x), h1 = double(hp.y), h2 = double(hp.z), h3 = double(hp.w);
        double x0 = daddz(daddz(daddz(dmulz(views[wv + 0u], h0), dmulz(views[wv + 4u], h1)), dmulz(views[wv + 8u], h2)), dmulz(views[wv + 12u], h3));
        double x1 = daddz(daddz(daddz(dmulz(views[wv + 1u], h0), dmulz(views[wv + 5u], h1)), dmulz(views[wv + 9u], h2)), dmulz(views[wv + 13u], h3));
        double x2 = daddz(daddz(daddz(dmulz(views[wv + 2u], h0), dmulz(views[wv + 6u], h1)), dmulz(views[wv + 10u], h2)), dmulz(views[wv + 14u], h3));
        double x3 = daddz(daddz(daddz(dmulz(views[wv + 3u], h0), dmulz(views[wv + 7u], h1)), dmulz(views[wv + 11u], h2)), dmulz(views[wv + 15u], h3));
        float kk = mulz(qq, hp.w);
        float sgn = kk < 0.0 ? -1.0 : 1.0;
        float Wg = mulz(hp.w, sgn);
        float ws = Wg != 0.0 ? Wg : 1.0;
        V o;
        o.wp0 = d2fz(x0); o.wp1 = d2fz(x1); o.wp2 = d2fz(x2); o.wp3 = d2fz(x3);
        o.vu0 = 0.0; o.vu1 = 0.0; o.vu2 = 0.0; o.vu3 = 0.0;
#ifdef TF_NORMALS  // (the GS's frame, which a compute vertex never has: its normal there, w 0)
        vec3 nn = nv_get(rec);
        o.vu0 = nn.x; o.vu1 = nn.y; o.vu2 = nn.z;
#endif
        o.s = mulz(ss, ws); o.t = mulz(tt, ws); o.q = mulz(qq, ws);
        o.lodq = qq;
        o.rgba = (rgba.x & 0xffu) | (rgba.y & 0xffu) << 8 | (rgba.z & 0xffu) << 16 | (rgba.w & 0xffu) << 24;
        o.fog = float((xyzf3 >> 4) & 0xffu);
        uvec4 run = runs[d.rbase + (v1 & 0xffffu)];
        o.word = run.x; o.layer = run.y; o.st0 = run.z; o.st1 = run.w;
        outv[d.vbase + j] = o;
        if (pos >= 2u) {
            uint t = d.ibase + 3u * (v1 >> 16);
            uint c = d.vbase + j;
            if (adc) { outi[t] = c; outi[t + 1u] = c; outi[t + 2u] = c; }
            else { outi[t] = c - 2u; outi[t + 1u] = c - 1u; outi[t + 2u] = c; }
        }
    }
}
"""

# ---------------------------------------------------------------------------
# 5. mrp_lighting.cpp post-process shaders: their bodies are the engine's (engine/src/rac/look/glsl.h, docs/graphics.md G1), the
# declarations here (LOOK, above)
# ---------------------------------------------------------------------------
MRP_AO_VS = """#version 450
layout(location = 0) out vec2 vUv;
void main() {
    vUv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(vUv * 2.0 - 1.0, 0.0, 1.0);
}
"""

MRP_AO_FS = """#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out float FragAo;
layout(set = 0, binding = 0) uniform sampler2D uDepth;
// (a uniform buffer, not push constants: its 176 bytes are past the 128 some drivers have - Intel's, GitHub issue #113)
layout(std140, set = 0, binding = 1) uniform AoUbo {
    mat4 uInvVP;
    mat4 uVP;
    vec4 uCam_Pad;
    vec4 uParam;
    vec4 uDMap;  // the view's place in uDepth: uv * zw + xy (the 3D's own depth sampled where it is, mrp_lighting.cpp)
};
#define uCam (uCam_Pad.xyz)
""" + LOOK["kAoBody"]

MRP_AO_BLUR_FS = """#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uAo;
layout(set = 0, binding = 1) uniform sampler2D uDepth;
layout(set = 0, binding = 2) uniform usampler2D uStencil;  // (the depth's stencil: bit 0 the mobys' pixels, mrp_lighting_ao_moby_mark)
layout(push_constant) uniform Push {
    vec2 uTexel;
    float uMoby;  // (the share of the occlusion the mobys' pixels keep; 1: all, the stencil not read)
    float _pad;
    vec4 uDMap;   // the view's place in uDepth: uv * zw + xy (mrp_lighting.cpp)
    vec4 uSMap;   // the same in uStencil
};
#define RAC_LOOK_STENCIL_UV (vUv * uSMap.zw + uSMap.xy)
""" + LOOK["kAoBlurBody"]

MRP_AO_BLUR_SEP_FS = """#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uAo;
layout(set = 0, binding = 1) uniform sampler2D uDepth;
layout(set = 0, binding = 2) uniform usampler2D uStencil;  // (the depth's stencil: bit 0 the mobys' pixels, mrp_lighting_ao_moby_mark)
layout(push_constant) uniform Push {
    vec2 uTexel;
    float uMoby;  // (the share of the occlusion the mobys' pixels keep; 1: all, the stencil not read)
    float _pad;
    vec4 uDMap;   // the view's place in uDepth: uv * zw + xy (mrp_lighting.cpp)
    vec4 uSMap;   // the same in uStencil
};
#define RAC_LOOK_STENCIL_UV (vUv * uSMap.zw + uSMap.xy)
""" + LOOK["kAoBlurSepBody"]

def map_depth_taps(src, key="texture(uDepth, "):
    """the AO shaders' depth taps through uDMap (the view's place in the sampled depth): texture(uDepth, X) -> at X * zw + xy
    (`key`: textureGather(uDepth, as well)"""
    out, k = [], 0
    while True:
        i = src.find(key, k)
        if i < 0:
            out.append(src[k:])
            return "".join(out)
        j, depth = i + len(key), 1
        while depth > 0:
            depth += {"(": 1, ")": -1}.get(src[j], 0)
            j += 1
        out.append(src[k:i] + key + "(" + src[i + len(key):j - 1] + ") * uDMap.zw + uDMap.xy)")
        k = j


MRP_AO_FS = map_depth_taps(MRP_AO_FS).replace("vec2 texel = 1.0 / vec2(textureSize(uDepth, 0));",
                                              "vec2 texel = 1.0 / (vec2(textureSize(uDepth, 0)) * uDMap.zw);")
MRP_AO_BLUR_FS = map_depth_taps(MRP_AO_BLUR_FS)
MRP_AO_BLUR_SEP_FS = map_depth_taps(MRP_AO_BLUR_SEP_FS)

# MXAO (mrp_lighting.cpp kMxaoHead / kMxaoCommon / kMxaoPyrBody / kMxaoBody, the same bodies): the pyramid's level 1 (the averages
# of level 0's normals and distances, from the depth), then the occlusion from the depth and the pyramid
MRP_MXAO_HEAD = """#version 450
layout(location = 0) in vec2 vUv;
layout(set = 0, binding = 0) uniform sampler2D uDepth;
// (a uniform buffer, as the occlusion's: 192 bytes, past the push constants' 128)
layout(std140, set = 0, binding = 1) uniform MxaoUbo {
    mat4 uVP;
    vec4 uEye;           // the camera's position (mxao_rays)
    vec4 uR0, uRx, uRy;  // the camera's rays (mxao_rays)
    vec4 uParam;   // radius (units), strength, bias (the cosine a tap must pass), mode
    vec4 uDMap;    // the view's place in uDepth: uv * zw + xy (mrp_lighting.cpp)
    vec4 uParam2;  // the bounce (0 to 1), the pyramid's last level, level 0's texel (1 / width, 1 / height)
    vec4 uLin;     // a ray's length to a depth d: 1 / (y + x * (d - 1)); zw level 0's size (width, height)
};
"""
MRP_MXAO_COMMON = LOOK["kMxaoCommon"]
MRP_MXAO_PYR_FS = MRP_MXAO_HEAD + MRP_MXAO_COMMON + """
layout(location = 0) out vec4 FragPyr;""" + LOOK["kMxaoPyrBody"]
MRP_MXAO_FS = MRP_MXAO_HEAD + """layout(set = 0, binding = 2) uniform sampler2D uPyr;  // (levels 1 to 4: rgb the normals' average, a the distances')
""" + MRP_MXAO_COMMON + """
layout(location = 0) out float FragAo;""" + LOOK["kMxaoBody"]
# (the depth's view: its rectangle in the sampled image, in whole texels)
MRP_MXAO_PYR_FS = map_depth_taps(map_depth_taps(MRP_MXAO_PYR_FS), "textureGather(uDepth, ").replace("g_dsz = vec2(textureSize(uDepth, 0));",
                                                          "g_dsz = floor(vec2(textureSize(uDepth, 0)) * uDMap.zw + 0.5);")
MRP_MXAO_FS = map_depth_taps(map_depth_taps(MRP_MXAO_FS), "textureGather(uDepth, ").replace("g_dsz = vec2(textureSize(uDepth, 0));",
                                                  "g_dsz = floor(vec2(textureSize(uDepth, 0)) * uDMap.zw + 0.5);")

MRP_RAYS_MASK_FS = """#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uDepth;
layout(set = 0, binding = 1) uniform sampler2D uColor;
layout(push_constant) uniform Push {
    vec2 uSun;
    vec2 uAspect;
    vec4 uTint_Pad;
    vec4 uSrc;  // (the view in the 3D's full buffers: offset xy, size zw, 0..1)
};
#define uTint (uTint_Pad.xyz)
#define RAC_LOOK_SRC_UV (uSrc.xy + vUv * uSrc.zw)
""" + LOOK["kRaysMaskBody"]

MRP_RAYS_BLUR_FS = """#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uMask;
layout(push_constant) uniform Push {
    vec2 uSun;
    vec2 uTaps_pad;  // (x: the taps, the step's; y: the view's width / height)
    vec4 uParam;
};
#define uTaps int(uTaps_pad.x + 0.5)
#define RAC_LOOK_ASPECT uTaps_pad.y
""" + LOOK["kRaysBlurBody"]

MRP_RAYS_SPLIT_FS = """#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uRays;
layout(push_constant) uniform Push {
    vec4 uA;  // xy the sun's place
    vec4 uB;  // x the view's width / height; the open sky's glare: y near the sun, z far from it, w its fall-off
};
""" + LOOK["kRaysSplitBody"]

MRP_RAYS_ADD_FS = """#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uRays;
layout(push_constant) uniform Push {
    float uK;
    float uCap;
};
""" + LOOK["kRaysAddBody"]

MRP_FXAA_FS = """#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uColor;
layout(push_constant) uniform Push {
    vec2 uTexel;
};
""" + LOOK["kFxaaBody"] + """
void main() { FragColor = vec4(rac_look_fxaa(vUv, uTexel), 1.0); }
"""

MRP_PROBE_FS = """#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oCol;
layout(set = 0, binding = 0) uniform sampler2D uScene;
layout(push_constant) uniform Push {
    vec4 uParams;
};
#define uStep (uParams.xy)
void main() {
    vec3 s = vec3(0.0);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            s += texture(uScene, vUv + (vec2(x, y) - 1.5) * uStep).rgb;
    oCol = vec4(s * (1.0 / 16.0), 1.0);
}
"""

# ---------------------------------------------------------------------------
# 6. mrp_moby_renderer.cpp shaders
# ---------------------------------------------------------------------------
MRP_MOBY_PUSH = """
layout(push_constant) uniform Push {
    vec4 uOffset;
    vec4 uFrame;
    vec4 uXyOff;
    vec4 uFogCol_Min;
    int uMode;
    float uProj;
    int uTme;
    int uAte;
    int uAtst;
    int uAref;
    int uAfail;
    int uMipMode;
    int uShade;
    int uFge;
    int uPass;
    int _pad;
};
#define uFogCol (uFogCol_Min.xyz)
#define uFogMin (uFogCol_Min.w)
#ifdef SH_FUR  // (the fur's shells: uMode is 0, which leaves these two free)
#define uFur uFrame     /* the shell's height 0..1, the longest hair, the lean, the hairs' spacing */
#define uFurLook uXyOff /* the colour at the root, at the tip, its variation; how much of the fur is there */
#endif
"""

MRP_MOBY_VS_BODY = """
layout(location = 0) in ivec4 aPosN;
layout(location = 1) in uvec4 aJoint;
layout(location = 2) in uvec4 aWeight;
layout(location = 3) in uvec4 aRgba;
layout(location = 4) in ivec2 aUv;
layout(location = 5) in ivec4 aQ2Pos;
layout(location = 6) in uvec4 aQ2Joint;
layout(location = 7) in uvec4 aQ2Weight;

struct Part {
    vec4 clip[4];
    vec4 rows[4];
    vec4 light[8];
    vec4 sub;
    ivec4 info;
};
layout(std430, set = 0, binding = 0) readonly buffer Joints { vec4 J[]; };
layout(std430, set = 0, binding = 1) readonly buffer Parts { Part parts[]; };
layout(std430, set = 0, binding = 2) readonly buffer Cmds { uvec4 cmds[]; };
layout(std430, set = 0, binding = 3) readonly buffer Normals { vec2 normals[]; };
""" + MRP_MOBY_PUSH + RAC1_VK_SHADOW_VS + """
layout(location = 0) noperspective out vec4 vColor;
layout(location = 1) noperspective out vec3 vStq;
layout(location = 2) noperspective out float vFog;
layout(location = 3) flat out uvec4 vCmd;
#ifdef SH_SPLIT
layout(location = 4) noperspective out vec4 vColorNoKey;
#endif
#ifdef SH_FUR
layout(location = 9) in uvec4 aFurBytes;  // the hair's direction, its length / the groom's longest (signed bytes)
layout(location = 8) smooth out vec4 vFurPosLen;
layout(location = 9) smooth out vec3 vFurFlow;
FUR_VERTEX
#endif
#ifdef SH_PIXEL
layout(location = 5) smooth out vec3 vNormal;
layout(location = 6) noperspective out vec3 vTint;
layout(location = 8) smooth out vec3 vShNormal;
#endif

vec4 joint_row(uint j, int r, int first, int count) {
    return int(j) < count ? J[(first + int(j)) * 4 + r] : vec4(0.0);
}
void matrix_of(uvec4 jt, uvec4 wt, int first, int count, out vec4 m[4]) {
    if (jt.w == 1u) {
        for (int r = 0; r < 4; ++r) m[r] = joint_row(jt.x, r, first, count);
        return;
    }
    if (jt.w == 0u) {
        for (int r = 0; r < 4; ++r) m[r] = vec4(0.0);
        return;
    }
    float w0 = float(wt.x) * (1.0 / 4096.0) * 16.0, w1 = float(wt.y) * (1.0 / 4096.0) * 16.0, w2 = float(wt.z) * (1.0 / 4096.0) * 16.0;
    for (int r = 0; r < 4; ++r) {
        precise vec4 a = joint_row(jt.x, r, first, count) * w0;
        a = a + joint_row(jt.y, r, first, count) * w1;
        if (jt.w == 3u) a = a + joint_row(jt.z, r, first, count) * w2;
        m[r] = a;
    }
}
ivec3 skin_pos(vec4 m[4], ivec3 p) {
    ivec3 q;
    for (int l = 0; l < 3; ++l) {
        precise float a = m[0][l] * float(p.x);
        a = a + m[1][l] * float(p.y);
        a = a + m[2][l] * float(p.z);
        a = a + m[3][l];
        int i = int(clamp(a, -2147483648.0, 2147483520.0));
        q[l] = (i << 16) >> 16;
    }
    return q;
}
int ftoi4(float f) {
    return int(clamp(f * 16.0, -2147483648.0, 2147483520.0));
}

void main() {
    uvec4 cmd = cmds[gl_InstanceIndex];
    Part P = parts[cmd.x];
    int first = P.info.x, count = P.info.y;
    vec4 m[4];
    matrix_of(aJoint, aWeight, first, count, m);
    ivec3 q = skin_pos(m, aPosN.xyz);

    uint nb = uint(aPosN.w) & 0xffffu;
    vec2 ta = normals[nb & 0xffu], te = normals[(nb >> 8) & 0xffu];
    precise float nx = ta.x * te.x;
    precise float ny = ta.y * te.x;
    float nw = te.y;
    precise vec4 n = m[0] * nx;
    n = n + m[1] * ny;
    n = n + m[2] * nw;
    precise float len2 = n.x * n.x + n.y * n.y;
    len2 = len2 + n.z * n.z;
    float qn = len2 > 0.0 ? 1.0 / sqrt(len2) : 3.4028235e38;
    precise vec4 d = P.light[0] * n.x;
    d = d + P.light[1] * n.y;
    d = d + P.light[2] * n.z;
    precise vec4 dk = d * (-abs(P.light[6]));
    d = max(d, dk);
    precise vec4 a = P.light[3] * d.x;
    a = a + P.light[4] * d.y;
    a = a + P.light[5] * d.z;
    ivec4 col;
    for (int l = 0; l < 4; ++l) {
        precise float c = (a[l] == 0.0 ? 0.0 : a[l] * qn) + P.light[7][l] * 1.0;
        int h = int(floatBitsToUint(c) << 16) >> 16;
        int pr = clamp(h * int(aRgba[l]), -32768, 32767);
        col[l] = (pr >> 7) & 0xff;
    }
    if ((P.info.z & 1) != 0) col = ivec4(P.sub);
#ifdef SH_SPLIT
    vColorNoKey = vec4(col) / 255.0;
    if (uShOn != 0 && (P.info.z & 1) == 0) {
        vec4 dn = P.light[0] * n.x + P.light[1] * n.y + P.light[2] * n.z;
        dn = max(dn, dn * (-abs(P.light[6])));
        vec4 an = P.light[4] * dn.y + P.light[5] * dn.z;
        ivec4 cn;
        for (int l = 0; l < 4; ++l) {
            precise float c = (an[l] == 0.0 ? 0.0 : an[l] * qn) + P.light[7][l] * 1.0;
            int h = int(floatBitsToUint(c) << 16) >> 16;
            int pr = clamp(h * int(aRgba[l]), -32768, 32767);
            cn[l] = (pr >> 7) & 0xff;
        }
        vColorNoKey = vec4(cn) / 255.0;
    }
#endif
#ifdef SH_PIXEL
    vNormal = len2 > 0.0 ? n.xyz * qn : vec3(0.0);
    vec4 nc = mat4(P.clip[0], P.clip[1], P.clip[2], P.clip[3]) * vec4(vNormal, 0.0);
    vShNormal = uShOn != 0 ? (uShInvView * vec4(nc.x / uShProj.x, nc.y / uShProj.y, -nc.w, 0.0)).xyz : vec3(0.0);  // (as sh_clip's point, a direction)
    vTint = vec3(aRgba.rgb) / 128.0;
#endif

    precise vec4 p = P.rows[3];
    p = p + P.rows[0] * float(q.x);
    p = p + P.rows[1] * float(q.y);
    p = p + P.rows[2] * float(q.z);
    float Q = uProj / p.w;
    float qq = Q;
    if ((aWeight.w & 1u) != 0u) {
        vec4 m2[4];
        matrix_of(aQ2Joint, aQ2Weight, first, count, m2);
        ivec3 q2 = skin_pos(m2, aQ2Pos.xyz);
        precise float w2 = P.rows[3].w;
        w2 = w2 + P.rows[0].w * float(q2.x);
        w2 = w2 + P.rows[1].w * float(q2.y);
        w2 = w2 + P.rows[2].w * float(q2.z);
        qq = Q * (uProj / w2);
    }
    vec3 stq = vec3(float(aUv.x) * (1.0 / 4096.0) * qq, float(aUv.y) * (1.0 / 4096.0) * qq, 1.0 * qq);
    precise float X = p.x * Q + uOffset.x;
    precise float Y = p.y * Q + uOffset.y;
    precise float Z = p.z * Q + uOffset.z;
    int xi = ftoi4(X), yi = ftoi4(Y), zi = ftoi4(Z);

    if (uMode == 0) {
        gl_Position = sh_clip(mat4(P.clip[0], P.clip[1], P.clip[2], P.clip[3]) * vec4(vec3(q), 1.0));
#ifdef SH_FUR
        vec4 fur = max(vec4((ivec4(aFurBytes) << 24) >> 24) / 127.0, vec4(-1.0));
        vec3 fd = m[0].xyz * fur.x + m[1].xyz * fur.y + m[2].xyz * fur.z;
        float fl = length(fd);
        vec3 fo = fur_offset(n.xyz * qn, fl > 1e-6 ? fd / fl : vec3(0.0), max(fur.w, 0.0) * uFur.y, uFur.x, uFur.z);
        gl_Position = sh_clip(mat4(P.clip[0], P.clip[1], P.clip[2], P.clip[3]) * vec4(vec3(q) + fo, 1.0));
        vFurPosLen = vec4(vec3(aPosN.xyz), max(fur.w, 0.0) * uFur.y);
        vFurFlow = fur.xyz;
#endif
    } else {
        vShWorld = vec3(0.0);
        gl_ClipDistance[0] = 1.0;
        float wq = p.w / uProj;
        float X1 = uFrame.x * 0.5;
        float sx = uFrame.z / X1, sy = 1.0 / (uFrame.y * 0.5);
        vec2 c = vec2(uXyOff.x / 16.0 + X1, uXyOff.y / 16.0 + uFrame.y * 0.5);
        vec2 xy = wq > 0.0 ? vec2(float(xi), float(yi)) / 16.0 * wq : vec2(p.x + uOffset.x * wq, p.y + uOffset.y * wq);
        float zc = (2.0 * (uXyOff.z + uXyOff.w * uOffset.z) - 1.0) * wq + 2.0 * uXyOff.w * p.z;
        gl_Position = vec4((xy.x - c.x * wq) * sx, (uFrame.w != 0.0 ? 1.0 : -1.0) * (xy.y - c.y * wq) * sy, zc, wq);
    }
    vFog = floor(min(max(((P.info.w & 1) != 0 ? p.w : P.rows[3].w) + uOffset.w, uFogMin), 255.0));
    vColor = vec4(col) / 255.0;
    vStq = stq;
    vCmd = cmd;
}
"""

MRP_MOBY_FS_BODY = """
layout(set = 0, binding = 4) uniform sampler2DArray uTex;
""" + MRP_MOBY_PUSH + RAC1_VK_SHADOW_FS + """
layout(location = 0) noperspective in vec4 vColor;
layout(location = 1) noperspective in vec3 vStq;
layout(location = 2) noperspective in float vFog;
layout(location = 3) flat in uvec4 vCmd;
#ifdef SH_SPLIT
layout(location = 4) noperspective in vec4 vColorNoKey;
#endif
#ifdef SH_FUR
layout(location = 8) smooth in vec4 vFurPosLen;
layout(location = 9) smooth in vec3 vFurFlow;
layout(set = 0, binding = 5) uniform sampler2DArray uFurVol;  // (the hairs, rac::fur::hair_volume: a layer a slice)
#define FUR_ARRAY 1
FUR_FRAGMENT
#endif
#ifdef SH_PIXEL
layout(location = 5) smooth in vec3 vNormal;
layout(location = 6) noperspective in vec3 vTint;
layout(location = 8) smooth in vec3 vShNormal;
struct Part {
    vec4 clip[4];
    vec4 rows[4];
    vec4 light[8];
    vec4 sub;
    ivec4 info;
};
layout(std430, set = 0, binding = 1) readonly buffer Parts { Part parts[]; };
""" + PIXEL_LIGHT_GLSL + """
#endif
layout(location = 0) out vec4 FragColor;
void main() {
#ifdef SH_FUR
    vec2 hair = fur_coverage(uFurVol, vFurPosLen.xyz, vFurFlow, vFurPosLen.w, uFur.w, uFur.x);
    if (hair.x < 0.04) discard;  // (a demote: the derivatives below stand)
#endif
    sh_prepare();
    vec4 c = vColor;
#ifdef SH_SPLIT
#ifdef SH_PIXEL
    vec3 c_nokey = vColorNoKey.rgb;
    px_light(c.rgb, c_nokey);
    vec3 c_game = c.rgb;
    c.rgb = sh_apply_split(c.rgb, c_nokey);
#else
    vec3 c_game = c.rgb;
    c.rgb = sh_apply_split(c.rgb, vColorNoKey.rgb);
#endif
    c.rgb = sh_points_moby(c.rgb);  // (ours per pixel, the game's left to the record: #110)
#else
    c.rgb = sh_apply(c.rgb);
#endif
    vec4 o = c;
    uint w = vCmd.y;
    if (uTme != 0) {
        vec2 st = vStq.xy / vStq.z;
        vec2 st_dx = dFdx(st), st_dy = dFdy(st);  // (in uniform control flow: the texture level below)
#ifdef SH_SPLIT
        st = sh_mat_uv(st, vCmd.w & 255u);
#endif
        vec4 t;
        if ((w & 1u) != 0u) {
            t = vec4(128.0 / 255.0);
        } else {
            int mips = int((w >> 22) & 7u) + 1;
            float layer = float(vCmd.z);
            if (uMipMode == 0) {
                int mxl = int((w >> 4) & 7u), lcm = int((w >> 7) & 1u), L = int((w >> 8) & 3u);
                float K = float((int(w >> 10) << 20) >> 20) / 16.0;
                float lod = lcm != 0 ? K : log2(1.0 / max(abs(vStq.z), 1e-20)) * float(1 << L) + K;
                int level = lod <= 0.0 ? 0 : min(int(floor(lod + 0.5)), mxl);
                level = min(level, mips - 1);
                t = textureLod(uTex, vec3(st, layer), float(level));
                if (level == 0 && (w & (1u << 25)) != 0u) { FragColor = vec4(1.0, 0.0, 1.0, 1.0); return; }
                if (level == 1 && (w & (1u << 26)) != 0u) { FragColor = vec4(0.0, 1.0, 1.0, 1.0); return; }
            } else {
                // (the isotropic level, as the OpenGL path's textureQueryLod gives it on radeonsi; Vulkan drivers may fold the sampler's
                // anisotropy into it - RADV does -, which picked sharper levels than OpenGL: Aridia's and Hoven's Gadgetron signs)
                vec2 tsz = vec2(textureSize(uTex, 0).xy);
                vec2 ddx = st_dx * tsz, ddy = st_dy * tsz;
                float lod = clamp(0.5 * log2(max(dot(ddx, ddx), dot(ddy, ddy))), 0.0, float(mips - 1));
                t = textureLod(uTex, vec3(st, layer), lod);
            }
        }
        uint tfx = (w >> 1) & 3u, tcc = (w >> 3) & 1u;
        if (tfx == 0u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = tcc != 0u ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (tfx == 1u) { o.rgb = t.rgb; o.a = tcc != 0u ? t.a : c.a; }
        else if (tfx == 2u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a : c.a; }
#ifdef SH_SPLIT
        o.rgb = sh_emissive(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, vCmd.w & 255u);
        o.rgb = sh_material(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, tfx == 1u ? vec3(1.0) : c.rgb * (255.0 / 128.0), vCmd.w & 255u);
        o = sh_glass(o, vCmd.w & 255u);
#endif
        if (uShade == 2) o.rgb = t.rgb;
    }
    if (uShade == 1) o.rgb = c.rgb;
    else if (uShade == 3) o.rgb = vec3(0.8);
#ifdef SH_FUR
    o.rgb = fur_tint(o.rgb, uFur.x, hair.y, uFurLook);
#endif
    o = clamp(o, 0.0, 1.0);
    if (uFge != 0) {
        float f = vFog / 255.0;
        o.rgb = o.rgb * f + uFogCol * (1.0 - f);
    }
    float a = o.a * 255.0;
    if (uAte != 0) {
        bool pass = true;
        if (uAtst == 0) pass = false;
        else if (uAtst == 2) pass = a < float(uAref);
        else if (uAtst == 3) pass = a <= float(uAref);
        else if (uAtst == 4) pass = abs(a - float(uAref)) < 0.5;
        else if (uAtst == 5) pass = a >= float(uAref);
        else if (uAtst == 6) pass = a > float(uAref);
        else if (uAtst == 7) pass = abs(a - float(uAref)) >= 0.5;
        if (!pass && uShPass == 1) discard;
        if (!pass && uPass == 0 && (uAfail == 0 || uAfail == 2)) discard;
        if (!pass && uPass == 1 && uAfail != 2) discard;
    }
    FragColor = vec4(o.rgb, min(o.a * (255.0 / 128.0), 1.0));
#ifdef SH_FUR
    FragColor.a *= hair.x * uFurLook.w;
#endif
}
"""

MRP_MOBY_VS = "#version 450\n" + MRP_MOBY_VS_BODY
MRP_MOBY_FS = "#version 450\n" + MRP_MOBY_FS_BODY
MRP_MOBY_SPLIT_VS = "#version 450\n#define SH_SPLIT 1\n" + MRP_MOBY_VS_BODY
MRP_MOBY_SPLIT_FS = "#version 450\n#define SH_SPLIT 1\n#define SH_MOBY 1\n" + MRP_MOBY_FS_BODY
MRP_MOBY_PIXEL_VS = "#version 450\n#define SH_SPLIT 1\n#define SH_PIXEL 1\n" + MRP_MOBY_VS_BODY
MRP_MOBY_PIXEL_FS = "#version 450\n#define SH_SPLIT 1\n#define SH_MOBY 1\n#define SH_PIXEL 1\n" + MRP_MOBY_FS_BODY


def fur_glsl(name):
    """The GLSL of the engine's src/rac/fur/shells.h (its raw string `name`), the same text as the OpenGL shaders'. RAC_ENGINE_DIR:
    another checkout of the engine than the submodule (the build's option of that name)."""
    root = os.environ.get("RAC_ENGINE_DIR") or os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "engine")
    text = open(os.path.join(root, "src", "rac", "fur", "shells.h"), encoding="utf-8").read()
    start = text.index('R"(', text.index(name)) + 3
    return text[start:text.index(')";', start)]


# the fur's shells (docs/env-vars.md RAC1_FUR, the engine's docs/fur.md): the mobys' shaders with a shell's offset and its hairs
MRP_MOBY_FUR_VS, MRP_MOBY_FUR_SPLIT_VS = (
    s.replace("#version 450\n", "#version 450\n#define SH_FUR 1\n").replace("FUR_VERTEX\n", fur_glsl("kVertexGlsl"))
    for s in (MRP_MOBY_VS, MRP_MOBY_SPLIT_VS))
MRP_MOBY_FUR_FS, MRP_MOBY_FUR_SPLIT_FS = (
    s.replace("#version 450\n", "#version 450\n#define SH_FUR 1\n").replace("FUR_FRAGMENT\n", fur_glsl("kFragmentGlsl"))
    for s in (MRP_MOBY_FS, MRP_MOBY_SPLIT_FS))

# ---------------------------------------------------------------------------
# 7. mrp_world_renderer.cpp shaders
# ---------------------------------------------------------------------------
MRP_WORLD_PUSH = """
layout(push_constant) uniform Push {
    mat4 uVP;
    vec4 uFrame;
    vec4 uXyOff;
    vec4 uFogCol_Pad;
    int uMode;
    int uMipMode;
    int uShade;
    int uFge;
};
// (128 bytes, the least maxPushConstantsSize there is - Intel's: the alpha test's pass in the fog colour's spare w, #113)
#define uFogCol (uFogCol_Pad.xyz)
#define uAtPass floatBitsToInt(uFogCol_Pad.w)
#define uShell floatBitsToInt(uFrame.w)  /* (Options > Graphics > Grass: the shell drawn, k + 256 n; a probe < 0; 0 the ground - the frame's spare w) */
"""

MRP_WORLD_VS_BODY = """
layout(location = 0) in vec4 aWorld;
layout(location = 1) in vec4 aVu;
layout(location = 2) in vec3 aStq;
layout(location = 3) in float aLodQ;
layout(location = 4) in uvec4 aRgba;
layout(location = 5) in float aFog;
layout(location = 6) in uvec2 aTex;
layout(location = 7) in uvec2 aState;
""" + MRP_WORLD_PUSH + RAC1_VK_SHADOW_VS + NATURE_VS_GLSL + """
layout(location = 0) smooth out vec3 vStq;
layout(location = 1) noperspective out float vLodQ;
layout(location = 2) noperspective out vec4 vColor;
layout(location = 3) flat out vec4 vFlat;
layout(location = 4) noperspective out float vFog;
layout(location = 5) flat out uvec2 vTex;
layout(location = 6) flat out uvec2 vState;
#ifdef SH_PIXEL
layout(location = 9) smooth out vec3 vShNormal;  // the vertex's normal in the world, 0: none known (Per-Pixel Lighting)
layout(location = 10) noperspective out vec3 vShNormalG;  // the same as the game's colour goes between the vertices: for its own light in that colour
#endif
void main() {
    vTex = aTex;
    vState = aState;
#ifdef SH_PIXEL
    vShNormal = aVu.w == 0.0 ? aVu.xyz : vec3(0.0);  // (the tfrag compute program's; a CPU vertex has the GS's frame there)
    vShNormalG = vShNormal;
#endif
#ifdef SH_POINTS
    if (uShell != 0) {
        vec4 wp = aWorld;
        if (!sh_shell(wp, aTex.x, uShell)) {
            vShWorld = vec3(0.0);
            gl_ClipDistance[0] = 1.0;
            gl_Position = vec4(0.0, 0.0, -2.0, 1.0);
            return;
        }
        gl_Position = sh_clip(uVP * wp);
    } else
#endif
    if (uMode == 0) {
        gl_Position = sh_clip(uVP * aWorld);
    } else {
        vShWorld = vec3(0.0);
        gl_ClipDistance[0] = 1.0;
        float w = aVu.w;
        float X1 = uFrame.x * 0.5;
        float sx = uFrame.z / X1, sy = 1.0 / (uFrame.y * 0.5);
        vec2 c = vec2(uXyOff.x / 16.0 + X1, uXyOff.y / 16.0 + uFrame.y * 0.5);
        float zc = 2.0 * (uXyOff.z * w + uXyOff.w * aVu.z) - w;
        gl_Position = vec4((aVu.x - c.x * w) * sx, -(aVu.y - c.y * w) * sy, zc, w);
    }
    vStq = aStq;
    vLodQ = aLodQ;
    vColor = vec4(aRgba) / 255.0;
    vFlat = vColor;
    vFog = aFog;
}
"""

MRP_WORLD_GPU_VS_BODY = """
layout(location = 0) in ivec4 aPos;
layout(location = 1) in ivec4 aDelta;
layout(location = 2) in ivec4 aUv;
layout(location = 3) in uvec4 aCol;

struct Inst {
    mat4 clip;
    vec4 rows[4];
    vec4 morph;
    uvec4 info;
};
layout(std430, set = 0, binding = 0) readonly buffer Insts { Inst insts[]; };
layout(std430, set = 0, binding = 1) readonly buffer Cols { uvec4 cols[]; };
layout(std430, set = 0, binding = 2) readonly buffer Cmds { uvec4 cmds[]; };
layout(std430, set = 0, binding = 3) readonly buffer RCols { uint rcols[]; };
#ifdef SH_PIXEL
layout(std430, set = 0, binding = 5) readonly buffer RNorms { uint rnorms[]; };  // the resident colours' normals, in the world
vec3 rnorm(uint i) { return i < uint(rnorms.length()) ? vec3((ivec3(int(rnorms[i])) << ivec3(22, 12, 2)) >> 22) * (1.0 / 511.0) : vec3(0.0); }
#endif
""" + MRP_WORLD_PUSH + RAC1_VK_SHADOW_VS + NATURE_VS_GLSL + """
layout(location = 0) smooth out vec3 vStq;
layout(location = 1) noperspective out float vLodQ;
layout(location = 2) noperspective out vec4 vColor;
layout(location = 3) flat out vec4 vFlat;
layout(location = 4) noperspective out float vFog;
layout(location = 5) flat out uvec2 vTex;
layout(location = 6) flat out uvec2 vState;
#ifdef SH_PIXEL
layout(location = 9) smooth out vec3 vShNormal;  // the vertex's normal in the world, 0: none known (Per-Pixel Lighting)
layout(location = 10) noperspective out vec3 vShNormalG;  // the same as the game's colour goes between the vertices: for its own light in that colour
#endif

int ftoi4(float f) { return int(clamp(f * 16.0, -2147483648.0, 2147483520.0)); }

void main() {
    uvec4 cmd = cmds[2 * gl_InstanceIndex];
    vState = uvec2(cmd.w, cmds[2 * gl_InstanceIndex + 1].x);
    Inst I = insts[cmd.x];
    vTex = cmd.yz;
    vec3 P = vec3(aPos.xyz);
    if ((aPos.w & 1) != 0) {
        precise vec3 d = vec3(aDelta.xyz) * I.morph.x;
        P = d + vec3(aPos.xyz);
    }
    precise vec4 p = I.rows[3];
    p = p + I.rows[0] * P.x;
    p = p + I.rows[1] * P.y;
    p = p + I.rows[2] * P.z;
    float Q = 1.0 / p.w;
    vec3 uv = vec3(aUv.xyz) * (1.0 / 4096.0);
    uvec4 c;
    uint first = I.info.x;
    uint kind = I.info.w & 1u;
    bool resident = (I.info.w & 2u) != 0u;
    if (kind == 0u) {
        uvec4 c0 = resident ? (uvec4(rcols[first + aCol.x]) >> uvec4(0u, 8u, 16u, 24u) & 0xffu) | 0x4b000000u : cols[first + aCol.x];
        if ((aPos.w & 2) != 0) {
            uvec4 c1 = resident ? (uvec4(rcols[first + aCol.y]) >> uvec4(0u, 8u, 16u, 24u) & 0xffu) | 0x4b000000u : cols[first + aCol.y];
            uvec4 c2 = resident ? (uvec4(rcols[first + aCol.z]) >> uvec4(0u, 8u, 16u, 24u) & 0xffu) | 0x4b000000u : cols[first + aCol.z];
            for (int l = 0; l < 4; ++l) {
                precise float a = uintBitsToFloat(c1[l]) * 0.5;
                a = a + uintBitsToFloat(c2[l]) * 0.5;
                precise float b = uintBitsToFloat(c0[l]) * I.morph.z;
                precise float r = a * I.morph.w;
                r = r + b;
                c[l] = floatBitsToUint(r) & 0xffu;
            }
        } else {
            c = c0 & 0xffu;
        }
    } else if (resident) {
        c = uvec4(uvec3(rcols[first + aCol.x]) >> uvec3(0u, 8u, 16u) & 0xffu, I.info.z);
    } else {
        c = uvec4(cols[first + aCol.x].xyz & 0xffu, I.info.z);
    }
#ifdef SH_PIXEL
    vShNormal = vec3(0.0);
    if (resident) {
        vShNormal = rnorm(first + aCol.x);
        if (kind == 0u && (aPos.w & 2) != 0) vShNormal = ((rnorm(first + aCol.y) + rnorm(first + aCol.z)) * (0.5 * I.morph.w) + vShNormal * I.morph.z) / 256.0;  // (the weights: of 256)
    }
    vShNormalG = vShNormal;
#endif
    vColor = vec4(c) / 255.0;
    vFlat = vColor;
    vFog = float(I.info.y);
    vStq = uv;
    vLodQ = uv.z * Q;
    if (uMode == 0) {
        gl_Position = sh_clip(I.clip * vec4(P, 1.0));
    } else {
        vShWorld = vec3(0.0);
        gl_ClipDistance[0] = 1.0;
        float w = p.w;
        float X = float(ftoi4(p.x * Q) & 0xffff) / 16.0, Y = float(ftoi4(p.y * Q) & 0xffff) / 16.0;
        float Z = float((ftoi4(p.z * Q) >> 4) & 0xffffff);
        float X1 = uFrame.x * 0.5;
        float sx = uFrame.z / X1, sy = 1.0 / (uFrame.y * 0.5);
        vec2 cc = vec2(uXyOff.x / 16.0 + X1, uXyOff.y / 16.0 + uFrame.y * 0.5);
        float zc = (2.0 * (uXyOff.z + uXyOff.w * Z) - 1.0) * w;
        gl_Position = vec4((X - cc.x) * w * sx, -(Y - cc.y) * w * sy, zc, w);
    }
}
"""

MRP_WORLD_FS_HEADER = """
#extension GL_KHR_shader_subgroup_ballot : require
layout(set = 0, binding = 4) uniform sampler2DArray uTexs[16];
""" + MRP_WORLD_PUSH + RAC1_VK_SHADOW_FS

MRP_WORLD_FS_BODY = """
layout(location = 0) smooth in vec3 vStq;
layout(location = 1) noperspective in float vLodQ;
layout(location = 2) noperspective in vec4 vColor;
layout(location = 3) flat in vec4 vFlat;
layout(location = 4) noperspective in float vFog;
layout(location = 5) flat in uvec2 vTex;
layout(location = 6) flat in uvec2 vState;
#ifdef SH_PIXEL
layout(location = 9) smooth in vec3 vShNormal;
layout(location = 10) noperspective in vec3 vShNormalG;
""" + WORLD_PIXEL_GLSL + """
#endif
layout(location = 0) out vec4 FragColor;
void main() {
    sh_prepare();
#ifdef SH_PIXEL
    px_world();
#endif
    uint fl = vState.x;
    int uTme = int(fl & 1u), uIip = int((fl >> 1) & 1u), uAte = int((fl >> 3) & 1u), uAtst = int((fl >> 4) & 7u), uAref = int((fl >> 8) & 0xffu);
    uint unit = (fl >> 16) & 15u;
#ifdef SH_POINTS
    if (uShPass == 1 && uAte == 0) return;
#endif
    vec4 c = uIip != 0 ? vColor : vFlat;
#ifdef SH_POINTS
    vec3 c_game = c.rgb;
    float gk = uShell > 0 ? sm_grass((vTex.x >> 24) & 255u, uShell & 255, uShell >> 8) : 1.0;  // (Grass: a shell's blade, -1 none)
    if (uShell >= 0 && gk >= 0.0) {
        c.rgb = sh_apply(c.rgb);
        c.rgb = sh_points(c.rgb);
    }
#else
    c.rgb = sh_apply(c.rgb);
#endif
    vec4 o = c;
    uint w = vTex.x;
    float uLayer = float(vTex.y);
    if (uTme != 0) {
        vec2 st = vStq.xy / vStq.z;
        vec2 st_dx = dFdx(st), st_dy = dFdy(st);  // (in uniform control flow: the texture level below)
#ifdef SH_POINTS
        st = sh_mat_uv(st, (w >> 24) & 255u);
#endif
        vec4 t;
        if ((w & 1u) != 0u) {
            t = vec4(128.0 / 255.0);
        } else {
            int mips = int((w >> 22) & 3u) + 1;
            t = vec4(0.0);
            for (uint wl = 0u; wl < 16u; ++wl) {  // (16 units at most: bounded, a driver that runs it wrong cannot hang the GPU, #113)
                uint u = subgroupBroadcastFirst(unit);
                if (u != unit) continue;
                if (uMipMode == 0) {
                    int mxl = int((w >> 4) & 7u), lcm = int((w >> 7) & 1u), L = int((w >> 8) & 3u);
                    float K = float((int(w >> 10) << 20) >> 20) / 16.0;
                    float lod = lcm != 0 ? K : log2(1.0 / max(abs(vLodQ), 1e-20)) * float(1 << L) + K;
                    int level = lod <= 0.0 ? 0 : min(int(floor(lod + 0.5)), mxl);
                    level = min(level, mips - 1);
                    t = textureLod(uTexs[u], vec3(st, uLayer), float(level));
                } else {
                    vec2 tsz = vec2(textureSize(uTexs[u], 0).xy);  // (the isotropic level: see the mobys' shader)
                    vec2 ddx = st_dx * tsz, ddy = st_dy * tsz;
                    float lod = clamp(0.5 * log2(max(dot(ddx, ddx), dot(ddy, ddy))), 0.0, float(mips - 1));
                    t = textureLod(uTexs[u], vec3(st, uLayer), lod);
                }
                break;
            }
        }
        uint tfx = (w >> 1) & 3u, tcc = (w >> 3) & 1u;
        if (tfx == 0u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = tcc != 0u ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (tfx == 1u) { o.rgb = t.rgb; o.a = tcc != 0u ? t.a : c.a; }
        else if (tfx == 2u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a : c.a; }
#ifdef SH_POINTS
        if (uShell >= 0) {
            o.rgb = sh_emissive(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, (w >> 24) & 255u);
            o.rgb = sh_material(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, tfx == 1u ? vec3(1.0) : c.rgb * (255.0 / 128.0), (w >> 24) & 255u);
        }
        if (uShell > 0) {
            if (gk < 0.0) discard;
            o.rgb *= gk;
        }
#endif
        if (uShade == 2) o.rgb = t.rgb;
    }
#ifdef SH_POINTS
    if (uShell < 0 && !sm_grass_probe((w >> 24) & 255u, min(o.a * (255.0 / 128.0), 1.0), uShell)) discard;  // (the grass's stencil)
#endif
    if (uShade == 1) o.rgb = c.rgb;
    else if (uShade == 3) o.rgb = vec3(0.8);
    o = clamp(o, 0.0, 1.0);
    if (uFge != 0) {
        float f = vFog / 255.0;
        o.rgb = o.rgb * f + uFogCol * (1.0 - f);
    }
    float a = o.a * 255.0;
    if (uAte != 0) {
        bool pass = true;
        if (uAtst == 0) pass = false;
        else if (uAtst == 2) pass = a < float(uAref);
        else if (uAtst == 3) pass = a <= float(uAref);
        else if (uAtst == 4) pass = abs(a - float(uAref)) < 0.5;
        else if (uAtst == 5) pass = a >= float(uAref);
        else if (uAtst == 6) pass = a > float(uAref);
        else if (uAtst == 7) pass = abs(a - float(uAref)) >= 0.5;
        if (uShPass == 1 && !pass) discard;
        if (uAtPass == 1 && !pass) discard;
        if (uAtPass == 2 && pass) discard;
    }
    FragColor = vec4(o.rgb, min(o.a * (255.0 / 128.0), 1.0));
}
"""

# ---------------------------------------------------------------------------
# The ambient particles (src/game/render/mrp_particles.cpp: the same bodies as its OpenGL shaders - keep them in step)
MRP_PART_UBO = """layout(std140, set = 0, binding = 0) uniform PartUbo {
    mat4 uVP; mat4 uInvVP; vec4 uCam; vec4 uBox; vec4 uVel; vec4 uCol; vec4 uSize; vec4 uCamVel; vec4 uSun;
    vec4 uVp; vec4 uProj; vec4 uLimLo; vec4 uLimHi; vec4 uMisc; vec4 uMisc2; vec4 uIntLo[4]; vec4 uIntHi[4];
    vec4 uSrc; vec4 uMove; vec4 uSky; vec4 uEmit[512];
};
layout(set = 0, binding = 1) uniform sampler2D uDepth;
layout(set = 0, binding = 2) uniform sampler2D uSkyMap;
// (the sky: 1 under the open sky, 0 under the topmost face of the level's collision at the place - a roof -, blended over the
// grid's squares)
float sky_open(vec3 p) {
    if (uSky.w < 0.5) return 1.0;
    vec2 g = (p.xy - uSky.xy) / uSky.z - 0.5;
    ivec2 i0 = ivec2(floor(g));
    vec2 f = g - vec2(i0);
    ivec2 n = textureSize(uSkyMap, 0) - ivec2(0, 1);  // (the last row: the window's place, for the materials)
    vec4 o;
    for (int k = 0; k < 4; ++k) {
        ivec2 c = i0 + ivec2(k & 1, k >> 1);
        float h = (any(lessThan(c, ivec2(0))) || any(greaterThanEqual(c, n))) ? -1.0e6 : texelFetch(uSkyMap, c, 0).r;
        o[k] = smoothstep(h - 0.25, h + 0.25, p.z);
    }
    return mix(mix(o.x, o.y, f.x), mix(o.z, o.w, f.x), f.y);
}
"""

MRP_PART_VS = "#version 450\n" + MRP_PART_UBO + """
#define VID gl_VertexIndex
layout(location = 0) out vec2 vQ;
layout(location = 1) out float vA;
layout(location = 2) out float vZ;
uint pcg(uint v) {
    uint s = v * 747796405u + 2891336453u;
    uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
    return (w >> 22u) ^ w;
}
float rnd(inout uint s) {
    s = pcg(s);
    return float(s) * (1.0 / 4294967296.0);
}
void main() {
    int id = VID;
    int pi = id / 6, c = id - pi * 6;
    vec2 q = vec2((c == 1 || c == 2 || c == 4) ? 1.0 : -1.0, (c == 2 || c == 4 || c == 5) ? 1.0 : -1.0);
    vQ = q;
    vA = 0.0;
    vZ = 1.0;
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);  // (culled)
    int kind = int(uVel.w + 0.5);
    uint s = uint(pi) * 9781u + uint(uMisc.w);
    vec3 r0 = vec3(rnd(s), rnd(s), rnd(s));
    float r3 = rnd(s), r4 = rnd(s), r5 = rnd(s);
    float t = uCam.w;
    vec3 vel = uVel.xyz * (0.75 + 0.5 * r3);
    float ph = r4 * 6.2832;
    float tw = t * uMove.x;  // (the drift's pace: slower for a calm kind)
    vec3 drift = uMisc.x * vec3(sin(tw * (0.31 + 0.4 * r5) + ph), cos(tw * (0.27 + 0.35 * r3) + ph * 1.7), 0.5 * sin(tw * (0.23 + 0.3 * r4) + ph * 2.3));
    vec3 rel, wp;
    float a;
    bool src = uSrc.x > 0.5;
    if (src) {
        // from the lava: each life starts at one of the lava's points near the camera (uEmit: xyz the point, w the time its slot got
        // it, < 0 none) and rises slowly, carried by the air's slow currents, fading as it goes
        float rate = 0.07 + 0.06 * r5;  // (a life of 8 to 14 s)
        float lt = t * rate + r4;
        float life = fract(lt);
        uint s2 = pcg(uint(pi) * 2654435761u + uint(int(floor(lt))) * 40503u + uint(uMisc.w));
        vec4 em = uEmit[min(int(rnd(s2) * 512.0), 511)];
        if (em.w > -1.5 && em.w < 0.0) return;  // (an empty slot)
        float ang = rnd(s2) * 6.2832, rad = sqrt(rnd(s2)) * uSrc.w;
        float age = life / rate;  // (seconds since it left the lava)
        vec2 cur = uMove.y * vec2(sin(em.y * 0.07 + t * 0.031 + 1.3) + 0.6 * sin(em.x * 0.05 - t * 0.021),
                                  cos(em.x * 0.06 - t * 0.026) + 0.6 * cos(em.y * 0.045 + t * 0.017));
        vec3 wander = uMisc.x * min(age * 0.25, 1.0) * vec3(sin(age * (0.35 + 0.3 * r5) + ph), cos(age * (0.3 + 0.3 * r3) + ph * 1.7), 0.0);
        wp = em.xyz + vec3(cos(ang) * rad, sin(ang) * rad, 0.05) + vec3((cur + uVel.xy) * age, uVel.z * (0.7 + 0.6 * r3) * age) + wander;
        rel = wp - uCam.xyz;
        float since = t - (em.w >= 0.0 ? em.w : -2.0 - em.w);  // (the slot's point taken - or let go - this long ago)
        float slot_a = since < 0.0 ? 1.0 : (em.w >= 0.0 ? clamp(since / 1.5, 0.0, 1.0) : clamp(1.0 - since / 1.5, 0.0, 1.0));
        a = uCol.a * smoothstep(0.0, 0.06, life) * (1.0 - smoothstep(0.5, 1.0, life)) * smoothstep(uSrc.z, uSrc.z * 0.75, length(rel)) *
            slot_a;  // (born bright, fading as it rises; faded far off, and as its slot takes or lets go of its point)
    } else {
        // the particle's place in the world, wrapped into the volume around the camera
        rel = r0 * uBox.xyz + vel * t + drift - uCam.xyz;
        rel = (fract(rel / uBox.xyz) - 0.5) * uBox.xyz;
        wp = uCam.xyz + rel;
        vec3 e = abs(rel) / (0.5 * uBox.xyz);
        a = uCol.a * smoothstep(1.0, 0.75, max(max(e.x, e.y), e.z));  // (faded toward the volume's faces: no popping where it wraps)
    }
    if (uLimLo.w > 0.5) {  // the line's box
        vec3 d = min(wp - uLimLo.xyz, uLimHi.xyz - wp);
        a *= clamp(min(min(d.x, d.y), d.z), 0.0, 1.0);
    }
    if (uMisc2.y > 0.5) {  // (from the sky: none under a roof, none inside the level's interiors)
        a *= sky_open(wp);
        for (int i = 0; i < int(uMisc2.x); ++i)
            if (all(greaterThan(wp, uIntLo[i].xyz)) && all(lessThan(wp, uIntHi[i].xyz))) a = 0.0;
    }
    if (kind == 2) {  // embers: a life (rising, fading), flickering
        float life = fract(t * (0.18 + 0.2 * r5) + r4);
        a *= (src ? 1.0 : sin(life * 3.14159)) * (0.6 + 0.4 * sin(t * (9.0 + 6.0 * r3) + ph));  // (from the lava: its own life above)
    } else if (kind == 3) {  // fireflies: blinking
        a *= smoothstep(0.35, 1.0, 0.5 + 0.5 * sin(t * (1.1 + 1.4 * r5) + ph * 3.0));
    } else if (kind == 4) {  // motes: bright looking toward the sun (forward scatter), twinkling
        vec3 vd = normalize(rel);
        float sc = pow(max(dot(vd, uSun.xyz), 0.0), 3.0);
        a *= mix(1.0, 0.6 + 2.4 * sc, uSun.w) * (0.7 + 0.3 * sin(t * (2.0 + 3.0 * r5) + ph));
    }
    if (a <= 0.003) return;
    vec4 c0 = uVP * vec4(wp, 1.0);
    if (c0.w < 0.3) return;
    a *= smoothstep(0.4, kind == 5 ? 1.0 : 2.0, c0.w);  // (none right at the lens: a speck there would be a blot)
    float size = uSize.x * (1.0 + uSize.y * (r5 * 2.0 - 1.0));
    float half_px = size * uProj.z * uVp.z * 0.5 / c0.w;  // (half the size in pixels)
    float k = max(uMisc2.z * 0.5 / max(half_px, 1e-4), 1.0);  // (at least the smallest size: its alpha lowered instead)
    if (kind == 5) {  // rain: a streak along its motion as the camera sees it (the camera's own taken off)
        vec3 v = vel - uCamVel.xyz;
        vec4 c1 = uVP * vec4(wp - v * uSize.z, 1.0);
        if (c1.w < 0.3) return;
        vec2 px = uVp.zw * 0.5;
        vec2 dir = c1.xy / c1.w * px - c0.xy / c0.w * px;
        float len = length(dir);
        dir = len > 1e-3 ? dir / len : vec2(0.0, 1.0);
        vec2 nrm = vec2(-dir.y, dir.x);
        float along = q.y * 0.5 + 0.5;
        vec4 cc = mix(c0, c1, along);
        gl_Position = vec4(cc.xy + nrm * (q.x * half_px * k) / px * cc.w, cc.zw);
        vZ = cc.w;
        a /= k;
        a *= clamp(len / 3.0, 0.25, 1.0) * 1.0;  // (a short streak - seen along its fall - lighter)
    } else {
        gl_Position = vec4(c0.xy + q * vec2(uProj.z, uProj.w) * size * k, c0.zw);
        vZ = c0.w;
        a /= k;  // (far: drawn at the smallest size, fainter - between the area's k * k and nothing, so that they still read)
    }
    vA = a;
}
"""

MRP_PART_FS = "#version 450\n" + MRP_PART_UBO + """
layout(location = 0) in vec2 vQ;
layout(location = 1) in float vA;
layout(location = 2) in float vZ;
layout(location = 0) out vec4 FragColor;
void main() {
    int kind = int(uVel.w + 0.5);
    float r2 = dot(vQ, vQ);
    float shape;
    if (kind == 5) {
        shape = (1.0 - abs(vQ.x)) * smoothstep(-1.0, -0.4, vQ.y) * (0.45 + 0.55 * (vQ.y * 0.5 + 0.5));  // (a streak: its head brighter)
    } else {
        if (r2 >= 1.0) discard;
        shape = (kind == 2 || kind == 3 || kind == 4) ? exp(-r2 * 3.5) : smoothstep(1.0, 0.25, r2);  // (glows; soft discs)
    }
    float a = vA * shape;
    // soft against the scene: faded in front of the surface behind it, hidden behind it
    float d = texelFetch(uDepth, ivec2(gl_FragCoord.xy - uMisc.yz), 0).r;
    float zs = uProj.y / ((d * 2.0 - 1.0) + uProj.x);
    a *= clamp((zs - vZ) / uSize.w, 0.0, 1.0);
    if (a <= 0.002) discard;
    FragColor = vec4(uCol.rgb, min(a, 1.0));
}
"""

MRP_PART_SPLASH_VS = """#version 450
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
"""

MRP_PART_SPLASH_FS = "#version 450\n" + MRP_PART_UBO + """
layout(location = 0) out vec4 FragColor;
uint pcg(uint v) {
    uint s = v * 747796405u + 2891336453u;
    uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
    return (w >> 22u) ^ w;
}
float rnd(inout uint s) {
    s = pcg(s);
    return float(s) * (1.0 / 4294967296.0);
}
void main() {
    float d = texelFetch(uDepth, ivec2(gl_FragCoord.xy - uMisc.yz), 0).r;
    vec2 ndc = (gl_FragCoord.xy - uVp.xy) / uVp.zw * 2.0 - 1.0;
    vec4 w = uInvVP * vec4(ndc, d * 2.0 - 1.0, 1.0);
    vec3 p = w.xyz / w.w;
    vec3 n = cross(dFdx(p), dFdy(p));
    float nl = length(n);
    if (d >= 0.99999 || nl <= 0.0) discard;
    if (dot(n, uCam.xyz - p) < 0.0) n = -n;  // (the side the camera sees: a roof's underside is no ground)
    float up = n.z / nl;
    float dist = length(p - uCam.xyz);
    if (up < 0.85 || dist > uSize.w) discard;
    if (uLimLo.w > 0.5 && (any(lessThan(p, uLimLo.xyz)) || any(greaterThan(p, uLimHi.xyz)))) discard;
    for (int i = 0; i < int(uMisc2.x); ++i)
        if (all(greaterThan(p, uIntLo[i].xyz - vec3(0.0, 0.0, 0.5))) && all(lessThan(p, uIntHi[i].xyz))) discard;
    float open = sky_open(p + vec3(0.0, 0.0, 0.75));  // (the ground the topmost face there: under the sky)
    if (open <= 0.0) discard;
    const float cell = 0.55;
    vec2 gi = floor(p.xy / cell);
    uint s = uint(int(gi.x) * 73856093) ^ uint(int(gi.y) * 19349663);
    float rate = 1.4 + rnd(s) * 1.2;
    float tt = uCam.w * rate + rnd(s);
    float cyc = floor(tt), ph = fract(tt);
    uint s2 = s ^ (uint(int(cyc)) * 83492791u);
    if (rnd(s2) > uMisc2.w) discard;
    vec2 ctr = (gi + 0.25 + 0.5 * vec2(rnd(s2), rnd(s2))) * cell;
    float r = length(p.xy - ctr), rad = 0.02 + ph * 0.12;
    float ring = smoothstep(0.014, 0.0, abs(r - rad)) * (1.0 - ph) + smoothstep(0.025, 0.0, r) * max(1.0 - ph * 5.0, 0.0);
    float a = ring * uCol.a * smoothstep(uSize.w, uSize.w * 0.5, dist) * up * open;
    if (a <= 0.003) discard;
    FragColor = vec4(uCol.rgb, min(a, 1.0));
}
"""

MRP_WORLD_VS = "#version 460\n" + MRP_WORLD_VS_BODY
MRP_WORLD_GPU_VS = "#version 460\n" + MRP_WORLD_GPU_VS_BODY
MRP_WORLD_FS = "#version 460\n" + MRP_WORLD_FS_HEADER + MRP_WORLD_FS_BODY
MRP_WORLD_LIT_VS = "#version 460\n#define SH_POINTS 1\n" + MRP_WORLD_VS_BODY
MRP_WORLD_GPU_LIT_VS = "#version 460\n#define SH_POINTS 1\n" + MRP_WORLD_GPU_VS_BODY
MRP_WORLD_LIT_FS = "#version 460\n#define SH_POINTS 1\n" + MRP_WORLD_FS_HEADER + MRP_WORLD_FS_BODY
MRP_WORLD_EARLY_FS = "#version 460\n#define SH_POINTS 1\n" + MRP_WORLD_FS_HEADER + "\nlayout(early_fragment_tests) in;\n" + MRP_WORLD_FS_BODY
# the base program's first pass of the draws no pixel of which fails the alpha test (RAC1_PERF_OPAQUE, mrp_world_renderer.cpp)
MRP_WORLD_EARLY_BASE_FS = "#version 460\n" + MRP_WORLD_FS_HEADER + "\nlayout(early_fragment_tests) in;\n" + MRP_WORLD_FS_BODY
# (the modern lighting's with the lights per pixel, SH_PIXEL: Per-Pixel Lighting)
_LIT, _LIT_PX = "#define SH_POINTS 1\n", "#define SH_POINTS 1\n#define SH_PIXEL 1\n"
MRP_WORLD_PIXEL_VS = MRP_WORLD_LIT_VS.replace(_LIT, _LIT_PX, 1)
MRP_WORLD_GPU_PIXEL_VS = MRP_WORLD_GPU_LIT_VS.replace(_LIT, _LIT_PX, 1)
MRP_WORLD_PIXEL_FS = MRP_WORLD_LIT_FS.replace(_LIT, _LIT_PX, 1)
MRP_WORLD_PIXEL_EARLY_FS = MRP_WORLD_EARLY_FS.replace(_LIT, _LIT_PX, 1)
MRP_TFRAG_NORMALS_CS = MRP_TFRAG_CS.replace("#version 460\n", "#version 460\n#define TF_NORMALS 1\n", 1)

# the MRP's 2D (src/game/render/mrp_2d.cpp): the same pixel arithmetic as the GS replica's drawing (the GS's texture functions,
# alpha test, fogging, the render targets' alpha), the same push block
MRP_2D_VS = GS_DRAW_VS
MRP_2D_FS = GS_DRAW_FS

# ---------------------------------------------------------------------------
# mrp_rt.cpp: the ray tracing's moby pass (Water Reflections High (RT)): the frame's moby draws skinned as the moby vertex shader skins
# them (mrp_moby_renderer.cpp kVs: the VU0 matrix of <= 3 weighted joints, the s16 truncation, the record's lighting and the EE's
# colour step), each triangle written in world space (the part's model -> world matrix) for its bottom-level structure, with its
# shading record (mrp_rt.h RtTri: the corners' texture coordinates, the texture, its density, the corners' lit colours, the word)
# ---------------------------------------------------------------------------
MRP_RT_MOBY_CS = """#version 460
layout(local_size_x = 64) in;
struct Part {
    vec4 clip[4];
    vec4 rows[4];
    vec4 light[8];
    vec4 sub;
    ivec4 info;
};
layout(std430, set = 0, binding = 0) readonly buffer Joints { vec4 J[]; };
layout(std430, set = 0, binding = 1) readonly buffer Parts { Part parts[]; };
layout(std430, set = 0, binding = 2) readonly buffer Cmds { uvec4 cmds[]; };
layout(std430, set = 0, binding = 3) readonly buffer Normals { vec2 normals[]; };
layout(std430, set = 0, binding = 4) readonly buffer Verts { uint V[]; };    /* GpuVertex, 10 words */
layout(std430, set = 0, binding = 5) readonly buffer Indices { uint I[]; };
layout(std430, set = 0, binding = 6) readonly buffer Runs { uvec4 runs[]; };  /* first index, triangles, draw command | texture array << 24, first triangle out */
layout(std430, set = 0, binding = 7) readonly buffer World { mat4 world[]; };
layout(std430, set = 0, binding = 8) writeonly buffer OutPos { float opos[]; };
layout(std430, set = 0, binding = 9) writeonly buffer OutTri { uvec4 otri[]; };
layout(push_constant) uniform Push { uint uTris; uint uRuns; };

vec4 joint_row(uint j, int r, int first, int count) {
    return int(j) < count ? J[(first + int(j)) * 4 + r] : vec4(0.0);
}
void matrix_of(uvec4 jt, uvec4 wt, int first, int count, out vec4 m[4]) {
    if (jt.w == 1u) {
        for (int r = 0; r < 4; ++r) m[r] = joint_row(jt.x, r, first, count);
        return;
    }
    if (jt.w == 0u) {
        for (int r = 0; r < 4; ++r) m[r] = vec4(0.0);
        return;
    }
    float w0 = float(wt.x) * (1.0 / 4096.0) * 16.0, w1 = float(wt.y) * (1.0 / 4096.0) * 16.0, w2 = float(wt.z) * (1.0 / 4096.0) * 16.0;
    for (int r = 0; r < 4; ++r) {
        precise vec4 a = joint_row(jt.x, r, first, count) * w0;
        a = a + joint_row(jt.y, r, first, count) * w1;
        if (jt.w == 3u) a = a + joint_row(jt.z, r, first, count) * w2;
        m[r] = a;
    }
}
ivec3 skin_pos(vec4 m[4], ivec3 p) {
    ivec3 q;
    for (int l = 0; l < 3; ++l) {
        precise float a = m[0][l] * float(p.x);
        a = a + m[1][l] * float(p.y);
        a = a + m[2][l] * float(p.z);
        a = a + m[3][l];
        int i = int(clamp(a, -2147483648.0, 2147483520.0));
        q[l] = (i << 16) >> 16;
    }
    return q;
}
int s16(uint w, int hi) { return hi != 0 ? int(w) >> 16 : (int(w << 16) >> 16); }
/* one vertex: its world position, its lit colour (RGBA8), its texture coordinates */
void vertex(uint vi, Part P, mat4 W, out vec3 wp, out uint rgba, out vec2 uv) {
    uint b = vi * 10u;
    uint w0 = V[b], w1 = V[b + 1u], w2 = V[b + 2u], w3 = V[b + 3u], w4 = V[b + 4u], w5 = V[b + 5u];
    ivec3 pos = ivec3(s16(w0, 0), s16(w0, 1), s16(w1, 0));
    uint nb = w1 >> 16;
    uvec4 jt = uvec4(w2 & 255u, (w2 >> 8) & 255u, (w2 >> 16) & 255u, w2 >> 24);
    uvec4 wt = uvec4(w3 & 255u, (w3 >> 8) & 255u, (w3 >> 16) & 255u, w3 >> 24);
    uvec4 rgb = uvec4(w4 & 255u, (w4 >> 8) & 255u, (w4 >> 16) & 255u, w4 >> 24);
    int first = P.info.x, count = P.info.y;
    vec4 m[4];
    matrix_of(jt, wt, first, count, m);
    ivec3 q = skin_pos(m, pos);
    vec2 ta = normals[nb & 0xffu], te = normals[(nb >> 8) & 0xffu];
    precise float nx = ta.x * te.x;
    precise float ny = ta.y * te.x;
    float nw = te.y;
    precise vec4 n = m[0] * nx;
    n = n + m[1] * ny;
    n = n + m[2] * nw;
    precise float len2 = n.x * n.x + n.y * n.y;
    len2 = len2 + n.z * n.z;
    float qn = len2 > 0.0 ? 1.0 / sqrt(len2) : 3.4028235e38;
    precise vec4 d = P.light[0] * n.x;
    d = d + P.light[1] * n.y;
    d = d + P.light[2] * n.z;
    precise vec4 dk = d * (-abs(P.light[6]));
    d = max(d, dk);
    precise vec4 a = P.light[3] * d.x;
    a = a + P.light[4] * d.y;
    a = a + P.light[5] * d.z;
    ivec4 col;
    for (int l = 0; l < 4; ++l) {
        precise float c = (a[l] == 0.0 ? 0.0 : a[l] * qn) + P.light[7][l] * 1.0;
        int h = int(floatBitsToUint(c) << 16) >> 16;
        int pr = clamp(h * int(rgb[l]), -32768, 32767);
        col[l] = (pr >> 7) & 0xff;
    }
    if ((P.info.z & 1) != 0) col = ivec4(P.sub);
    rgba = uint(col.x & 255) | uint(col.y & 255) << 8 | uint(col.z & 255) << 16 | uint(col.w & 255) << 24;
    wp = (W * vec4(vec3(q), 1.0)).xyz;
    uv = vec2(float(s16(w5, 0)), float(s16(w5, 1))) * (1.0 / 4096.0);
}
void main() {
    uint t = gl_GlobalInvocationID.x;
    if (t >= uTris) return;
    /* the draw this triangle is of: the last whose first triangle out is <= t */
    uint lo = 0u, hi = uRuns - 1u;
    while (lo < hi) {
        uint mid = (lo + hi + 1u) >> 1;
        if (runs[mid].w <= t) lo = mid; else hi = mid - 1u;
    }
    uvec4 R = runs[lo];
    uint k = t - R.w;
    uvec4 cmd = cmds[R.z & 0xffffffu];
    Part P = parts[cmd.x];
    mat4 W = world[cmd.x];
    vec3 p[3];
    uint c[3];
    vec2 uv[3];
    for (int i = 0; i < 3; ++i) vertex(I[R.x + 3u * k + uint(i)], P, W, p[i], c[i], uv[i]);
    for (int i = 0; i < 3; ++i) {
        opos[9u * t + 3u * uint(i)] = p[i].x;
        opos[9u * t + 3u * uint(i) + 1u] = p[i].y;
        opos[9u * t + 3u * uint(i) + 2u] = p[i].z;
    }
    /* the texture's density: log2 sqrt(texture area / area) (the hit's texture level by a ray cone, as the world's clusters' RtTri) */
    float ta = abs((uv[1].x - uv[0].x) * (uv[2].y - uv[0].y) - (uv[2].x - uv[0].x) * (uv[1].y - uv[0].y));
    float wa = length(cross(p[1] - p[0], p[2] - p[0]));
    float dens = ta > 0.0 && wa > 0.0 ? 0.5 * log2(ta / wa) : 0.0;
    uint bucket = R.z >> 24, w = cmd.y;
    /* the word in RtTri's form: no texture (bit 0), TFX, TCC; the mip levels - 1 at 22..24 (a moby texture's three bits) */
    uint word = (w & 15u) | (w & (7u << 22)) | (bucket == 255u ? 1u : 0u);
    otri[3u * t] = uvec4(floatBitsToUint(uv[0].x), floatBitsToUint(uv[0].y), floatBitsToUint(uv[1].x), floatBitsToUint(uv[1].y));
    otri[3u * t + 1u] = uvec4(floatBitsToUint(uv[2].x), floatBitsToUint(uv[2].y), bucket | (cmd.z << 8), floatBitsToUint(dens));
    otri[3u * t + 2u] = uvec4(c[0], c[1], c[2], word);
}
"""

SHADERS = [
    ("kGsDrawVs", "vert", GS_DRAW_VS),
    ("kGsDrawFs", "frag", GS_DRAW_FS),
    ("kMrp2dVs", "vert", MRP_2D_VS),
    ("kMrp2dFs", "frag", MRP_2D_FS),
    ("kMrpFxVs", "vert", MRP_FX_VS),
    ("kMrpFxFs", "frag", MRP_FX_FS),
    ("kMrpVu7Vs", "vert", MRP_VU7_VS),
    ("kMrpVu7Fs", "frag", MRP_VU7_FS),
    ("kMrpVu7FsRt", "frag", MRP_VU7_FS_RT),
    ("kMrpVu7FsRtHalf", "frag", MRP_VU7_FS_RT_HALF),
    ("kMrpVu7FsRtUp", "frag", MRP_VU7_FS_RT_UP),
    ("kMrpShadowsFaceVs", "vert", MRP_SHADOWS_FACE_VS),
    ("kMrpShadowsFaceFs", "frag", MRP_SHADOWS_FACE_FS),
    ("kMrpShadowsDarkVs", "vert", MRP_SHADOWS_DARK_VS),
    ("kMrpShadowsDarkFs", "frag", MRP_SHADOWS_DARK_FS),
    ("kMrpTfragCs", "comp", MRP_TFRAG_CS),
    ("kMrpTfragNormalsCs", "comp", MRP_TFRAG_NORMALS_CS),
    ("kMrpRtMobyCs", "comp", MRP_RT_MOBY_CS),
    ("kMrpAoVs", "vert", MRP_AO_VS),
    ("kMrpAoFs", "frag", MRP_AO_FS),
    ("kMrpAoBlurFs", "frag", MRP_AO_BLUR_FS),
    ("kMrpAoBlurSepFs", "frag", MRP_AO_BLUR_SEP_FS),
    ("kMrpMxaoPyrFs", "frag", MRP_MXAO_PYR_FS),
    ("kMrpMxaoFs", "frag", MRP_MXAO_FS),
    ("kMrpRaysMaskFs", "frag", MRP_RAYS_MASK_FS),
    ("kMrpRaysBlurFs", "frag", MRP_RAYS_BLUR_FS),
    ("kMrpRaysSplitFs", "frag", MRP_RAYS_SPLIT_FS),
    ("kMrpRaysAddFs", "frag", MRP_RAYS_ADD_FS),
    ("kMrpFxaaFs", "frag", MRP_FXAA_FS),
    ("kMrpProbeFs", "frag", MRP_PROBE_FS),
    ("kMrpPartVs", "vert", MRP_PART_VS),
    ("kMrpPartFs", "frag", MRP_PART_FS),
    ("kMrpPartSplashVs", "vert", MRP_PART_SPLASH_VS),
    ("kMrpPartSplashFs", "frag", MRP_PART_SPLASH_FS),
    ("kMrpMobyVs", "vert", MRP_MOBY_VS),
    ("kMrpMobyFs", "frag", MRP_MOBY_FS),
    ("kMrpMobySplitVs", "vert", MRP_MOBY_SPLIT_VS),
    ("kMrpMobySplitFs", "frag", MRP_MOBY_SPLIT_FS),
    ("kMrpMobyFurVs", "vert", MRP_MOBY_FUR_VS),
    ("kMrpMobyFurFs", "frag", MRP_MOBY_FUR_FS),
    ("kMrpMobyFurSplitVs", "vert", MRP_MOBY_FUR_SPLIT_VS),
    ("kMrpMobyFurSplitFs", "frag", MRP_MOBY_FUR_SPLIT_FS),
    ("kMrpMobyPixelVs", "vert", MRP_MOBY_PIXEL_VS),
    ("kMrpMobyPixelFs", "frag", MRP_MOBY_PIXEL_FS),
    ("kMrpWorldVs", "vert", MRP_WORLD_VS),
    ("kMrpWorldGpuVs", "vert", MRP_WORLD_GPU_VS),
    ("kMrpWorldFs", "frag", MRP_WORLD_FS),
    ("kMrpWorldLitVs", "vert", MRP_WORLD_LIT_VS),
    ("kMrpWorldGpuLitVs", "vert", MRP_WORLD_GPU_LIT_VS),
    ("kMrpWorldLitFs", "frag", MRP_WORLD_LIT_FS),
    ("kMrpWorldEarlyFs", "frag", MRP_WORLD_EARLY_FS),
    ("kMrpWorldEarlyBaseFs", "frag", MRP_WORLD_EARLY_BASE_FS),
    ("kMrpWorldPixelVs", "vert", MRP_WORLD_PIXEL_VS),
    ("kMrpWorldGpuPixelVs", "vert", MRP_WORLD_GPU_PIXEL_VS),
    ("kMrpWorldPixelFs", "frag", MRP_WORLD_PIXEL_FS),
    ("kMrpWorldPixelEarlyFs", "frag", MRP_WORLD_PIXEL_EARLY_FS),
]

# Fullscreen-triangle swapchain present pass (Vulkan only, for Android preTransform rotation & COLOR_ATTACHMENT_BIT present)
PRESENT_SWAP_VS = """#version 450
layout(push_constant) uniform Push { uint uRot; } pc;
layout(location = 0) out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.5, 1.0);
    if (pc.uRot == 1u)      vUv = vec2(1.0 - p.y, 1.0 - p.x);  // ROTATE_90
    else if (pc.uRot == 2u) vUv = vec2(1.0 - p.x, p.y);        // ROTATE_180
    else if (pc.uRot == 3u) vUv = vec2(p.y, p.x);              // ROTATE_270
    else                    vUv = vec2(p.x, 1.0 - p.y);        // IDENTITY
}
"""

PRESENT_SWAP_FS = """#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uTex;
void main() {
    FragColor = vec4(texture(uTex, vUv).rgb, 1.0);
}
"""


def make_z01_vs(src: str) -> str:
    """Remaps OpenGL clip-space Z [-w, w] to Vulkan [0, w] when VK_EXT_depth_clip_control is absent."""
    assert "void main()" in src
    return (
        src.replace("void main()", "void _rac1_vs_main()", 1)
        + "\nvoid main() {\n    _rac1_vs_main();\n    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n}\n"
    )


def make_noclip_vs(src: str) -> str:
    """Removes gl_ClipDistance writes so SPIR-V needs no ClipDistance capability."""
    return re.sub(r"^[ \t]*gl_ClipDistance\[0\]\s*=[^;]*;\n?", "", src, flags=re.MULTILINE)


def make_noclip_fs(src: str) -> str:
    """Moves uShCut plane clipping into fragment discard when shaderClipDistance is unavailable."""
    out = src.replace("layout(early_fragment_tests) in;\n", "")
    clip_stmt = "    if (uShPass != 0 && uShPass != 3 && dot(vShWorld, uShCut.xyz) > uShCut.w) discard;\n"
    if "void sh_prepare() {\n" in out:
        out = out.replace("void sh_prepare() {\n", "void sh_prepare() {\n" + clip_stmt, 1)
    return out


def make_nodual_fs(src: str) -> str:
    """Removes dual-source blend output FragFactor so SPIR-V works when dualSrcBlend is absent."""
    out = src.replace("layout(location = 0, index = 0) out vec4 FragColor;", "layout(location = 0) out vec4 FragColor;")
    out = re.sub(r"^[ \t]*layout\(location = 0, index = 1\) out vec4 FragFactor;\n?", "", out, flags=re.MULTILINE)
    out = re.sub(r"^[ \t]*FragFactor\s*=[^;]*;\n?", "", out, flags=re.MULTILINE)
    return out


def compile_shader(compiler: str, name: str, stage: str, src: str) -> bytes:
    with tempfile.TemporaryDirectory() as td:
        in_path = os.path.join(td, f"{name}.{stage}")
        out_path = os.path.join(td, f"{name}.spv")
        with open(in_path, "w", encoding="utf-8") as f:
            f.write(src)
        if os.path.basename(compiler).lower().startswith("glslangvalidator"):
            cmd = [compiler, "-V", "--target-env", "vulkan1.3", "-S", stage, in_path, "-o", out_path]
        else:
            cmd = [compiler, "--target-env=vulkan1.3", "-O", f"-fshader-stage={stage}", in_path, "-o", out_path]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            print(f"ERROR compiling {name} ({stage}):\n{res.stdout}{res.stderr}", file=sys.stderr)
            for idx, line in enumerate(src.splitlines(), 1):
                print(f"{idx:4d}: {line}", file=sys.stderr)
            sys.exit(1)
        with open(out_path, "rb") as f:
            return f.read()


def write_if_changed(path: str, text: str) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    try:
        with open(path, "r", encoding="utf-8") as f:
            if f.read() == text:
                return
    except OSError:
        pass
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def main():
    # Usage: gen_vk_shaders.py <out_dir> [<glslc or glslangValidator>]
    # Writes <out_dir>/runtime/vk/vk_shaders.h (the arrays' declarations, with their sizes) and <out_dir>/vk_shaders.cpp
    # (their SPIR-V). Without a compiler the arrays are one word each and kAvailable is false: the renderer then does not
    # start (vk::init fails, the game stays on OpenGL). With "metal" for the compiler (macOS, docs/metal.md): the arrays are
    # one word each and kAvailable is true - the Metal renderer runs the same code, its shaders known by these arrays'
    # addresses (runtime/mtl/vk_on_metal.mm), their MSL made by tools/gen_metal_shaders.py.
    if len(sys.argv) < 2:
        print("usage: gen_vk_shaders.py <out_dir> [glslc|glslangValidator]", file=sys.stderr)
        sys.exit(2)
    out_dir = sys.argv[1]
    compiler = sys.argv[2] if len(sys.argv) > 2 and sys.argv[2] and not sys.argv[2].endswith("NOTFOUND") else ""
    metal = compiler == "metal"
    header = [
        "// Generated by tools/gen_vk_shaders.py at build time - not in the repository",
        "#pragma once",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        "namespace rac1::vk::shaders {",
        "",
        f"inline constexpr bool kAvailable = {'true' if compiler else 'false'};",  # (metal: true)
        "",
    ]
    body = [
        "// Generated by tools/gen_vk_shaders.py at build time - not in the repository",
        "#include \"runtime/vk/vk_shaders.h\"",
        "",
        "namespace rac1::vk::shaders {",
        "",
    ]

    shader_count = 0

    def emit(name: str, stage: str, src: str):
        nonlocal shader_count
        shader_count += 1
        if compiler and not metal:
            spv = compile_shader(compiler, name, stage, src)
            assert len(spv) % 4 == 0
            words = struct.unpack(f"<{len(spv) // 4}I", spv)
        else:
            words = (0,)
        header.append(f"extern const uint32_t {name}[{len(words)}];  // {stage}")
        body.append(f"const uint32_t {name}[{len(words)}] = {{")
        for i in range(0, len(words), 8):
            body.append("    " + ", ".join(f"0x{w:08x}u" for w in words[i:i + 8]) + ",")
        body.append("};")

    mobile = os.environ.get("RAC_ANDROID_SHADERS") == "1"
    select_cases = []
    for name, stage, src in SHADERS:
        emit(name, stage, src)
        if not mobile:
            continue
        if stage == "vert":
            has_clip = "gl_ClipDistance" in src
            zname = name + "Z01"
            emit(zname, stage, make_z01_vs(src))
            ncname = None
            zncname = None
            if has_clip:
                ncname = name + "NoClip"
                zncname = name + "Z01NoClip"
                emit(ncname, stage, make_noclip_vs(src))
                emit(zncname, stage, make_noclip_vs(make_z01_vs(src)))
            select_cases.append((name, stage, zname, ncname, zncname, None, None, None))
        elif stage == "frag":
            has_clip = "void sh_prepare()" in src
            has_dual = "index = 1" in src
            ncname = name + "NoClip" if has_clip else None
            ndname = name + "NoDual" if has_dual else None
            ncndname = name + "NoClipNoDual" if (has_clip and has_dual) else None
            if ncname:
                emit(ncname, stage, make_noclip_fs(src))
            if ndname:
                emit(ndname, stage, make_nodual_fs(src))
            if ncndname:
                emit(ncndname, stage, make_nodual_fs(make_noclip_fs(src)))
            if ncname or ndname:
                select_cases.append((name, stage, None, ncname, None, ndname, ncndname, None))

    if mobile:
        emit("kPresentSwapVs", "vert", PRESENT_SWAP_VS)
        emit("kPresentSwapFs", "frag", PRESENT_SWAP_FS)

        header.append("")
        header.append("const uint32_t* select_variant(const uint32_t* spv, std::size_t& size_in_bytes, bool z01, bool noclip, bool nodual);")
        body += [
            "",
            "const uint32_t* select_variant(const uint32_t* spv, std::size_t& size_in_bytes, bool z01, bool noclip, bool nodual) {",
        ]
        for name, stage, zname, ncname, zncname, ndname, ncndname, _ in select_cases:
            if stage == "vert":
                body.append(f"    if (spv == {name}) {{")
                if zncname:
                    body.append(f"        if (z01 && noclip) {{ size_in_bytes = sizeof({zncname}); return {zncname}; }}")
                if ncname:
                    body.append(f"        if (noclip) {{ size_in_bytes = sizeof({ncname}); return {ncname}; }}")
                body.append(f"        if (z01) {{ size_in_bytes = sizeof({zname}); return {zname}; }}")
                body.append("        return spv;")
                body.append("    }")
            else:
                body.append(f"    if (spv == {name}) {{")
                if ncndname:
                    body.append(f"        if (noclip && nodual) {{ size_in_bytes = sizeof({ncndname}); return {ncndname}; }}")
                if ncname:
                    body.append(f"        if (noclip) {{ size_in_bytes = sizeof({ncname}); return {ncname}; }}")
                if ndname:
                    body.append(f"        if (nodual) {{ size_in_bytes = sizeof({ndname}); return {ndname}; }}")
                body.append("        return spv;")
                body.append("    }")
        body += [
            "    return spv;",
            "}",
        ]

    header += ["", "}  // namespace rac1::vk::shaders", ""]
    body += ["", "}  // namespace rac1::vk::shaders", ""]
    write_if_changed(os.path.join(out_dir, "runtime", "vk", "vk_shaders.h"), "\n".join(header))
    write_if_changed(os.path.join(out_dir, "vk_shaders.cpp"), "\n".join(body))
    if metal:
        print(f"[vk] {len(SHADERS)} shaders: the Metal renderer's (tools/gen_metal_shaders.py)")
        return
    print(f"[vk] {shader_count} shaders {'compiled with ' + compiler if compiler else 'left out (no glslc / glslangValidator found): the Vulkan renderer will not start'}")


if __name__ == "__main__":
    main()
