#!/usr/bin/env python3
"""The Direct3D 12 renderer's shaders, made from the Vulkan renderer's GLSL (tools/gen_vk_shaders.py) on Windows when the game is built.

Run by the engine's rac_vk_d3d12_shaders (CMakeLists.txt), as

    gen_d3d12_shaders.py <out_dir> <engine>/tools/d3d12 <glslc> <spirv-cross> <dxc>

The work is the engine's, tools/d3d12/gen_shaders.py (GLSL, SPIR-V, HLSL, DXIL; its text says what differs from Vulkan). Here only
what RAC1's shaders need changed first:
- The tfrag compute shader's doubles are done with 64-bit integers, as the Metal renderer's (gen_metal_shaders.metal_tfrag:
  the same bits, checked against the CPU's), its triangles in the Vulkan renderer's order.
- The ambient occlusion's blur reads the stencil (an unsigned texture) with texelFetch: Direct3D samples only float textures
  before shader model 6.7.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
if len(sys.argv) == 6:
    # (gen_vk_shaders.py reads the engine's GLSL when imported: from the engine this build is made with, not always engine/)
    os.environ["RAC_ENGINE_DIR"] = os.path.dirname(os.path.dirname(os.path.abspath(sys.argv[2])))
import gen_metal_shaders as mtl  # noqa: E402
import gen_vk_shaders as vk  # noqa: E402

AO_STENCIL = re.compile(r"texture\(uStencil, ([^()]*)\)")
TFRAG_TRI_VK = "else { outi[t] = c - 2u; outi[t + 1u] = c - 1u; outi[t + 2u] = c; }"
TFRAG_TRI_MTL = "else { outi[t] = c; outi[t + 1u] = c - 2u; outi[t + 2u] = c - 1u; }"
UMUL_EXT = re.compile(r"\bumulExtended\((.+), (.+), hi, lo\);")


def d3d_source(name: str, stage: str, src: str) -> str:
    if name in ("kMrpTfragCs", "kMrpTfragNormalsCs"):
        out = mtl.metal_tfrag(src)
        if TFRAG_TRI_MTL not in out:
            raise SystemExit("gen_d3d12_shaders: the tfrag shader's triangle write not found (gen_metal_shaders.py changed?)")
        # (SPIRV-Cross writes umulExtended into the HLSL as it is, which HLSL does not have: the same 64-bit product)
        out = UMUL_EXT.sub(r"{ uint64_t p64 = uint64_t(\1) * uint64_t(\2); hi = uint(p64 >> 32); lo = uint(p64); }", out)
        if "umulExtended" in out:
            raise SystemExit("gen_d3d12_shaders: an umulExtended left in the tfrag shader (gen_vk_shaders.py changed?)")
        return out.replace(TFRAG_TRI_MTL, TFRAG_TRI_VK)
    if "usampler2D uStencil" in src:
        # (nearest sampling of an unsigned texture: the texel under the point, the edge's texel outside)
        src = AO_STENCIL.sub(
            lambda m: f"texelFetch(uStencil, clamp(ivec2(({m.group(1)}) * vec2(textureSize(uStencil, 0))), ivec2(0), "
                      f"textureSize(uStencil, 0) - ivec2(1)), 0)", src)
    return src


def main():
    if len(sys.argv) != 6:
        print("usage: gen_d3d12_shaders.py <out_dir> <the engine's tools/d3d12> <glslc> <spirv-cross> <dxc>", file=sys.stderr)
        sys.exit(2)
    out_dir, engine_tools = sys.argv[1:3]
    sys.path.insert(0, engine_tools)
    import gen_shaders

    gen_shaders.generate(out_dir, vk.SHADERS, spirv_header="runtime/vk/vk_shaders.h", spirv_namespace="rac1::vk::shaders",
                         namespace="rac1", source=d3d_source, wide={"kMrpTfragCs", "kMrpTfragNormalsCs"}, tools=sys.argv[3:6])


if __name__ == "__main__":
    main()
