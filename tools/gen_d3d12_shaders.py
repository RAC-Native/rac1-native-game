#!/usr/bin/env python3
"""The Direct3D 12 renderer's shaders (docs/d3d12-plan.md), made from the Vulkan renderer's GLSL (tools/gen_vk_shaders.py).

Run by the build on Windows (CMakeLists.txt), as gen_vk_shaders.py is: nothing it writes is kept in the repository. Each GLSL
shader of gen_vk_shaders.SHADERS is compiled to SPIR-V by glslc, translated to HLSL (shader model 6.6) by SPIRV-Cross and
compiled to DXIL by DXC (Microsoft's DirectXShaderCompiler, fetched by tools/windows/toolchain.ps1), then embedded in the
game. Each shader's HLSL is also left in <out_dir>/shaders/<name>.hlsl, to read.

    python3 tools/gen_d3d12_shaders.py <out_dir> [<glslc> <spirv-cross> <dxc>]

Without DXC (or with "" for it) the arrays are left empty and kAvailable is false: the renderer then does not start.

What differs from the Vulkan shaders:
- The vertex shaders flip Y and map the depth from OpenGL's -1..1 to Direct3D's 0..1 at their end (--flip-vert-y,
  --fixup-clipspace): the pictures are kept in OpenGL's orientation (row 0 at the bottom), as the Vulkan and Metal renderers'.
- A descriptor set n is register space n, a binding b register b (t, s, b or u by its kind). An array (the world's texture
  units, the ray tracing's textures) takes a space of its own (100 + 16 n + b), so that its registers do not run into the next
  bindings'. The push constants are cbuffer b0 in space 30 (the root constants), SPIRV-Cross's base vertex / instance b1 in
  space 30: Direct3D's SV_InstanceID starts at 0 where Vulkan's gl_InstanceIndex starts at the draw's first instance.
- The tfrag compute shader's doubles are done with 64-bit integers, as the Metal renderer's (gen_metal_shaders.metal_tfrag:
  the same bits, checked against the CPU's), its triangles in the Vulkan renderer's order.
- Flat inputs: the Vulkan renderer takes a triangle's flat values from its last vertex (the rendering modules write them on
  that vertex alone), Direct3D from its first. Each fragment shader reads its `nointerpolation` inputs from the triangle's
  third vertex (GetAttributeAtVertex(x, 2), shader model 6.1's barycentrics: the device must have them), so the draws are
  the Vulkan renderer's, their indices untouched (Metal turns them instead).
- The ambient occlusion's blur reads the stencil (an unsigned texture) with texelFetch: Direct3D samples only float textures
  before shader model 6.7.

Beside the shaders it writes <out_dir>/d3d12_shader_table.inc: for each shader, each of its Vulkan resources (descriptor set,
binding) with its kind (CBV, SRV, UAV, sampler), its HLSL view (a texture's dimension, a raw buffer, an acceleration
structure), its register, space and count; whether it reads the root constants and the base instance; and, for a fragment
shader, whether it has flat inputs. And a few shaders of the layer's own (UTIL below, HLSL): the blits.
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_vk_shaders as vk  # noqa: E402
import gen_metal_shaders as mtl  # noqa: E402

GLSLC = "glslc"
SPIRV_CROSS = "spirv-cross"
DXC = ""

PUSH_SPACE = 30
ARRAY_SPACE_BASE = 100
PROFILE = {"vert": "vs_6_6", "frag": "ps_6_6", "comp": "cs_6_6"}

AO_STENCIL = re.compile(r"texture\(uStencil, ([^()]*)\)")


TFRAG_TRI_VK = "else { outi[t] = c - 2u; outi[t + 1u] = c - 1u; outi[t + 2u] = c; }"
TFRAG_TRI_MTL = "else { outi[t] = c; outi[t + 1u] = c - 2u; outi[t + 2u] = c - 1u; }"


def d3d_source(name: str, stage: str, src: str) -> str:
    if name == "kMrpTfragCs":
        out = mtl.metal_tfrag(src)  # (its doubles as 64-bit integers; its triangles back in the Vulkan renderer's order)
        if TFRAG_TRI_MTL not in out:
            raise SystemExit("gen_d3d12_shaders: the tfrag shader's triangle write not found (gen_metal_shaders.py changed?)")
        return out.replace(TFRAG_TRI_MTL, TFRAG_TRI_VK)
    if "usampler2D uStencil" in src:
        # (nearest sampling of an unsigned texture: the texel under the point, the edge's texel outside)
        src = AO_STENCIL.sub(
            lambda m: f"texelFetch(uStencil, clamp(ivec2(({m.group(1)}) * vec2(textureSize(uStencil, 0))), ivec2(0), "
                      f"textureSize(uStencil, 0) - ivec2(1)), 0)", src)
    return src


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit(f"gen_d3d12_shaders: {' '.join(cmd)}\n{r.stdout}{r.stderr}")
    return r.stdout


# ---- the resources of the HLSL SPIRV-Cross wrote ----
RES = re.compile(r"^(?:uniform\s+)?(\w+(?:<[^>]*>)?)\s+(\w+)(\[(\d+)\])?\s*:\s*register\(([tsbu])(\d+),\s*space(\d+)\);", re.M)
CBUF = re.compile(r"^cbuffer\s+(\w+)\s*:\s*register\(b(\d+),\s*space(\d+)\)", re.M)

KIND = {"t": "kSrv", "u": "kUav", "b": "kCbv", "s": "kSampler"}


def view_of(htype: str) -> str:
    t = htype.split("<")[0]
    return {
        "Texture2D": "kTex2D",
        "Texture2DArray": "kTex2DArray",
        "TextureCube": "kTexCube",
        "TextureCubeArray": "kTexCubeArray",
        "Texture3D": "kTex3D",
        "ByteAddressBuffer": "kRawBuffer",
        "RWByteAddressBuffer": "kRawBuffer",
        "RaytracingAccelerationStructure": "kAccel",
        "SamplerState": "kSamplerPlain",
        "SamplerComparisonState": "kSamplerCompare",
    }.get(t, "kOther")


def remap(hlsl: str):
    """The arrays moved to spaces of their own, the push constants to b0 space 30; the resources as a list of
    (set, binding, kind, view, register, space, count)."""
    res = []

    def sub(m):
        htype, ident, arr, count, rk, reg, space = m.groups()
        s, b = int(space), int(reg)
        n = int(count) if count else 1
        nreg, nspace = b, s
        if arr:
            nreg, nspace = 0, ARRAY_SPACE_BASE + 16 * s + b
        res.append((s, b, KIND[rk], view_of(htype), nreg, nspace, n))
        return m.group(0).replace(f"register({rk}{reg}, space{space})", f"register({rk}{nreg}, space{nspace})")

    hlsl = RES.sub(sub, hlsl)
    for m in CBUF.finditer(hlsl):
        if int(m.group(3)) == PUSH_SPACE:
            continue
        res.append((int(m.group(3)), int(m.group(2)), "kCbv", "kOther", int(m.group(2)), int(m.group(3)), 1))
    uses_push = re.search(r"^cbuffer Push\b", hlsl, re.M) is not None
    hlsl = re.sub(r"^cbuffer Push\s*$", f"cbuffer Push : register(b0, space{PUSH_SPACE})", hlsl, flags=re.M)
    if re.search(r"^cbuffer Push\s*$", hlsl, re.M):
        raise SystemExit("gen_d3d12_shaders: a push constant block left without a register")
    return hlsl, res, uses_push


def flat_from_last_vertex(hlsl: str):
    """A fragment shader's `nointerpolation` inputs read from the triangle's third vertex; (the HLSL, whether it had any)."""
    m = re.search(r"struct SPIRV_Cross_Input\s*\{(.*?)\n\};", hlsl, re.S)
    if m is None:
        return hlsl, False
    names = re.findall(r"nointerpolation\s+\w+\s+(\w+)\s*:", m.group(1))
    for n in names:
        pat = f"    {n} = stage_input.{n};"
        if pat not in hlsl:
            raise SystemExit(f"gen_d3d12_shaders: the flat input {n} is not copied from stage_input as expected")
        hlsl = hlsl.replace(pat, f"    {n} = GetAttributeAtVertex(stage_input.{n}, 2);")
    return hlsl, bool(names)


def translate(name: str, stage: str, src: str, td: str):
    glsl = os.path.join(td, f"{name}.{stage}")
    spv = os.path.join(td, f"{name}.spv")
    hlsl_path = os.path.join(td, f"{name}.hlsl")
    with open(glsl, "w", encoding="utf-8") as f:
        f.write(src)
    run([GLSLC, "--target-env=vulkan1.3", f"-fshader-stage={stage}", glsl, "-o", spv])
    cmd = [SPIRV_CROSS, "--hlsl", "--shader-model", "66", "--hlsl-support-nonzero-basevertex-baseinstance",
           "--hlsl-basevertex-baseinstance-binding", "1", str(PUSH_SPACE)]
    if stage == "vert":
        cmd += ["--flip-vert-y", "--fixup-clipspace"]
    if name == "kMrpTfragCs":  # (its 64-bit integers read from a buffer: Load<uint64_t>, shader model 6.2's templated loads)
        cmd += ["--hlsl-enable-16bit-types"]
    cmd += ["--output", hlsl_path, spv]
    run(cmd)
    with open(hlsl_path, encoding="utf-8") as f:
        hlsl = f.read()
    hlsl, res, uses_push = remap(hlsl)
    base_instance = "SPIRV_Cross_BaseInstance" in hlsl or "SPIRV_Cross_BaseVertex" in hlsl
    flat = False
    if stage == "frag":
        hlsl, flat = flat_from_last_vertex(hlsl)
        # (debugging: RAC1_D3D12_DBGOUT=<shader>:<expression> - that fragment shader's colour replaced by the HLSL expression)
        dbg = os.environ.get("RAC1_D3D12_DBGOUT", "")
        if dbg.startswith(name + ":"):
            hlsl = hlsl.replace("    stage_output.FragColor = FragColor;", f"    stage_output.FragColor = {dbg[len(name) + 1:]};")
            hlsl = hlsl.replace("    stage_output.FragFactor = FragFactor;", "    stage_output.FragFactor = 0.0f.xxxx;")
            if os.environ.get("RAC1_D3D12_DBGSKIP"):  # (and its own code skipped: no discard)
                hlsl = hlsl.replace("    frag_main();\n", "")
    with open(hlsl_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(hlsl)
    dxil = b""
    if DXC:
        out = os.path.join(td, f"{name}.dxil")
        dxil = dxc(hlsl_path, PROFILE[stage], "main", out, ["-enable-16bit-types"] if name == "kMrpTfragCs" else [])
    return hlsl, dxil, res, uses_push, base_instance, flat


def dxc(hlsl_path: str, profile: str, entry: str, out: str, extra) -> bytes:
    run([DXC, "-nologo", "-T", profile, "-E", entry, "-O3", "-Qstrip_debug", "-Qstrip_reflect"] + extra + ["-Fo", out, hlsl_path])
    with open(out, "rb") as f:
        return f.read()


# ---- the layer's own shaders (runtime/d3d12): the blits (vkCmdBlitImage, vk::blit_image, the present's flip) ----
# A quad over the viewport (the destination rectangle), its corners' texture coordinates uv0 (the rectangle's left and top
# row) and uv1 (right, bottom); the source one level and layer of a Texture2DArray (its view holds just those).
BLIT_HLSL = r"""
cbuffer Blit : register(b0) { float4 uv0; float4 uv1; uint use_linear; uint3 pad; };
Texture2DArray<float4> src : register(t0);
Texture2DArray<float> src_depth : register(t0);
SamplerState s_point : register(s0);
SamplerState s_linear : register(s1);
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
V vs(uint id : SV_VertexID) {
    float2 t = float2(id & 1, id >> 1);
    V o;
    o.pos = float4(t.x * 2.0 - 1.0, 1.0 - t.y * 2.0, 0.0, 1.0);
    o.uv = lerp(uv0.xy, uv1.xy, t);
    return o;
}
float4 ps(V i) : SV_Target {
    return use_linear != 0 ? src.SampleLevel(s_linear, float3(i.uv, 0.0), 0.0) : src.SampleLevel(s_point, float3(i.uv, 0.0), 0.0);
}
float ps_depth(V i) : SV_Depth { return src_depth.SampleLevel(s_point, float3(i.uv, 0.0), 0.0); }
"""
UTIL = [
    ("kD3d12BlitVs", "vs_6_6", "vs", BLIT_HLSL),
    ("kD3d12BlitPs", "ps_6_6", "ps", BLIT_HLSL),
    ("kD3d12BlitDepthPs", "ps_6_6", "ps_depth", BLIT_HLSL),
]


def write_if_changed(path: str, text: str) -> None:
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            if f.read() == text:
                return
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def main():
    global GLSLC, SPIRV_CROSS, DXC
    if len(sys.argv) < 2:
        print("usage: gen_d3d12_shaders.py <out_dir> [<glslc> <spirv-cross> <dxc>]", file=sys.stderr)
        sys.exit(2)
    out_dir = sys.argv[1]
    if len(sys.argv) > 4:
        GLSLC, SPIRV_CROSS = sys.argv[2], sys.argv[3]
        DXC = sys.argv[4] if sys.argv[4] and not sys.argv[4].endswith("NOTFOUND") else ""
        if not GLSLC or not SPIRV_CROSS or GLSLC.endswith("NOTFOUND") or SPIRV_CROSS.endswith("NOTFOUND"):
            DXC = ""
    shaders_dir = os.path.join(out_dir, "shaders")
    os.makedirs(shaders_dir, exist_ok=True)
    head = "// Made by tools/gen_d3d12_shaders.py from tools/gen_vk_shaders.py at build time - not in the repository."
    body = [head, '#include "d3d12_shaders.h"', "", "namespace rac1::d3d12::shaders {", ""]
    table = [
        head,
        "// RAC1_D3D12_SHADER(name, stage, root constants, base instance, flat inputs, {{set, binding, kind, view, register, space, count}...})",
        "",
    ]
    decl = [head, "#pragma once", "#include <cstdint>", "", "namespace rac1::d3d12::shaders {", "",
            f"inline constexpr bool kAvailable = {'true' if DXC else 'false'};", ""]
    with tempfile.TemporaryDirectory() as td:
        for name, stage, src in vk.SHADERS:
            if DXC:
                hlsl, dxil, res, uses_push, base_instance, flat = translate(name, stage, d3d_source(name, stage, src), td)
                write_if_changed(os.path.join(shaders_dir, f"{name}.hlsl"),
                                 f"// {name} ({stage}): made by tools/gen_d3d12_shaders.py - do not edit.\n" + hlsl)
            else:  # (no DXC - nor perhaps SPIRV-Cross: the arrays empty, the renderer never starts)
                dxil, res, uses_push, base_instance, flat = b"", [], False, False, False
            data = dxil if dxil else b"\0"
            decl.append(f"extern const unsigned char {name}[{len(data)}];")
            body.append(f"const unsigned char {name}[{len(data)}] = {{")
            for i in range(0, len(data), 32):
                body.append("    " + ",".join(str(x) for x in data[i:i + 32]) + ",")
            body.append("};")
            ent = ", ".join(f"{{{s}, {b}, {k}, {v}, {r}, {sp}, {n}}}" for s, b, k, v, r, sp, n in sorted(res))
            table.append(f"RAC1_D3D12_SHADER({name}, \"{stage}\", {str(uses_push).lower()}, {str(base_instance).lower()}, "
                         f"{str(flat).lower()}, {{{ent}}})")
        for name, profile, entry, src in UTIL:
            path = os.path.join(td, f"{name}.hlsl")
            with open(path, "w", encoding="utf-8") as f:
                f.write(src)
            data = dxc(path, profile, entry, os.path.join(td, f"{name}.dxil"), []) if DXC else bytes(1)
            decl.append(f"extern const unsigned char {name}[{len(data)}];")
            body.append(f"const unsigned char {name}[{len(data)}] = {{")
            for i in range(0, len(data), 32):
                body.append("    " + ",".join(str(x) for x in data[i:i + 32]) + ",")
            body.append("};")
    decl += ["", "}  // namespace rac1::d3d12::shaders", ""]
    body += ["", "}  // namespace rac1::d3d12::shaders", ""]
    table.append("")
    write_if_changed(os.path.join(out_dir, "d3d12_shaders.h"), "\n".join(decl))
    write_if_changed(os.path.join(out_dir, "d3d12_shaders.cpp"), "\n".join(body))
    write_if_changed(os.path.join(out_dir, "d3d12_shader_table.inc"), "\n".join(table))
    if DXC:
        print(f"[d3d12] {len(vk.SHADERS)} shaders compiled with {os.path.basename(DXC)}")
    else:
        print(f"[d3d12] {len(vk.SHADERS)} shaders left out (no dxc): the Direct3D 12 renderer will not start")


if __name__ == "__main__":
    main()
