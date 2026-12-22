# Direct3D 12: the plan

Status: **accepted** (2026-11-13). Since 2026-12-15 the code is in the shared engine, for every game: the engine's `docs/d3d12.md`
says how it is built and where it stands. This page keeps the plan, its reasons and the measurements. When the backend lands it becomes `docs/d3d12.md`,
written like [Vulkan](vulkan.md) and [Metal](metal.md).

## Progress

**2026-12-15: in the shared engine.** `runtime/d3d12/` and the dispatcher are now the engine's `src/rac/vk/`; the paths below are the old
ones. RAC1 keeps `tools/gen_d3d12_shaders.py` (what its own shaders need changed), the `RAC1_D3D12` option (AUTO, REQUIRED, OFF) and the
start in `src/host/orig_main.cpp`. Checked again after the move, with the numbers: the engine's `docs/d3d12.md`, section 5. The window's
picture has now been looked at (movies, title, play: as Vulkan's). Built without dxc, the game starts Vulkan and says why.

Found on the way, not Direct3D 12's: at level 6 with Surface Detail on, OpenGL, Vulkan and Direct3D 12 all differ from each other by 3.6 to
3.8 % of the pixels, a speckle on evenly coloured walls (a threshold in the shader falling on the walls' own value).


- **M0 done.** `tools/gen_d3d12_shaders.py` takes every shader of `gen_vk_shaders.py` (44) to signed DXIL with DXC v1.9.2609
  (fetched by `toolchain.ps1`, pinned and checked), plus the layer's own blit shaders. The open points of §2:
  - **Ray queries:** SPIRV-Cross translates `GL_EXT_ray_query` to `RayQuery<>` as it is; only the RT variants' texture array
    needed a register space of its own (every array gets one: `100 + 16·set + binding`).
  - **The tfrag shader's doubles:** done with 64-bit integers, as on Metal (`gen_metal_shaders.metal_tfrag`, bit for bit the
    CPU's), so no device needs doubles; its triangles stay in Vulkan's order.
  - **The AO blur's stencil read:** `texelFetch` instead of sampling an unsigned texture (shader model 6.7 would allow it).
  - **The provoking vertex**, differently from §3: each fragment shader reads its `nointerpolation` inputs from the triangle's
    third vertex (`GetAttributeAtVertex(x, 2)`, SM 6.1 barycentrics, required). The draws and their indices are untouched,
    so nothing is rotated as on Metal.
  - **The base instance (§3):** SPIRV-Cross's `SPIRV_Cross_BaseInstance` / `BaseVertex` are root constants (b1, space 30).
    The indirect draws are read from the frame's ring, where the CPU wrote them, and drawn one by one, with that constant
    set for each. `ExecuteIndirect` is a later optimisation.
  - **DXIL from the Linux cross job:** not yet checked.
- **M1 done (headless), the window not yet seen.** The dispatcher (`runtime/vk/vk_dispatch.cpp`; the API's types moved to
  `rac1::vk_types`, so that argument-dependent lookup finds no backend's functions), the layer (`runtime/d3d12/`:
  `d3d12_context.cpp` the device, frames, fence, rings, retire queue, states, heaps; `d3d12_commands.cpp` the Vulkan commands,
  root signatures, PSOs, descriptor tables, blits; `d3d12_rt.cpp` DXR), `RAC1_RENDERER=d3d12` (Vulkan when it cannot start),
  ImGui's DX12 backend, the profiler's GPU side (timestamps, VRAM, allocations by use), `RAC1_PIX=1` (PIX's capturer loaded
  first), DRED on a removed device, `RAC1_D3D12_DEBUG=1|2`. A windowed run draws and presents without errors (900+ frames);
  the picture in the window still has to be looked at.
- **M2 done:** the original graphics. On the 19-level tour (two pictures each, headless), Direct3D 12 against Vulkan: mean
  difference 0.004 to 0.6 / 255, 0 to 1.4 % of pixels off by more than 8 (Vulkan against OpenGL: 0.01 to 0.3 and under
  0.5 %). The one real bug the tour found: Vulkan's `CONSTANT_ALPHA` blend factors take the constants' alpha for every
  channel, Direct3D 12's `BLEND_FACTOR` each channel's own. The seas (program 7, blended by the GS's FIX) vanished until the
  layer gave such pipelines (a, a, a, a).
- **M3 done (headless):** the 19-level tour with Daino's settings (`RAC1_ADVANCED=1`: Enhanced, modern lighting, Surface
  Detail, Water Reflections Medium): 0.006 to 0.33 / 255 and under 1 % of pixels from Vulkan, except one picture at Pokitaru's
  dock (1.3 / 255) where every renderer differs (OpenGL, the reference, is 1.1 from Vulkan and 0.96 from Direct3D 12). A second
  bug found by it: a stencil read through a view comes in G on Direct3D 12, in R on Vulkan (the AO's mask of the mobys' pixels).
- **Performance** (headless, unpaced, Daino's settings, frames 1201-1800; Vulkan / Direct3D 12): Veldin 244 / 207 fps, Rilgar
  154 / 120 fps; GPU busy 2.6 / 3.3 and 3.7 / 4.1 ms. What it took to get there from 57 fps at Rilgar: the frame ring in cached
  system memory (the indirect draws' commands are read back from it: from write-combined memory that cost 6 ms a frame),
  `ExecuteIndirect` with a command signature that also writes the base vertex and instance, a whole resource's state checked
  once rather than per subresource, the descriptor tables cached by their contents within a command list (Rilgar: 5,000
  views made a frame down to 425), the meshes in video memory. `RAC1_D3D12_STATS=1` prints where the draws' preparation goes.
  The rest of the gap is CPU in the draws' preparation (Rilgar's 1,400 draws a frame) and the frame ring read by the GPU from
  system memory (Vulkan's is in device-local, host-visible memory; Direct3D 12's equivalent, the GPU upload heap, needs the
  Agility SDK).
- **M4 under way** (`runtime/d3d12/d3d12_rt.cpp`; the 2x2 shading rate is `RSSetShadingRate`): with the trace (`RAC1_RT=1`), the
  acceleration structures come out
  the same size as Vulkan's after compaction (Rilgar 4.2 MB), built in 2.7 ms instead of 5.1. `RAC1_RT_DEBUG=3` (what each
  reflection ray hit) gives the same picture as Vulkan's (0.13 / 255).
- Debugging aids kept for testing: `RAC1_D3D12_TRACE=<shader>` prints that shader's draws (`RAC1_D3D12_TRACE_FROM=<frame>`),
  `RAC1_D3D12_DBG=1|2|3` turns off its depth test / blending, and the generator's `RAC1_D3D12_DBGOUT=<shader>:<HLSL>`
  (+ `RAC1_D3D12_DBGSKIP=1`) replaces a fragment shader's colour.

A third backend for Windows, Direct3D 12 (feature level 12_0 or later, shader model 6, DXR 1.1 where the device has it),
beside OpenGL 4.6 and Vulkan 1.3. It is chosen at Options > Display > Renderer or with `RAC1_RENDERER=d3d12`. It draws exactly
what the other two draw, from the same scene that the game's render code decides.

Why we want it (none of these is the Vulkan RT device loss fixed in cb8735e):

- **Drivers.** On Windows, NVIDIA's, AMD's and Intel's Direct3D 12 drivers carry far more games than their Vulkan drivers do.
- **Tools.** PIX (GPU captures, timing, the shader debugger), the debug layer with GPU-based validation, and DRED (what the GPU
  was doing when the device was removed). The Vulkan equivalents are thinner on Windows laptops.
- **DXR.** Ray queries, compaction and updates map one to one onto what `mrp_rt.cpp` does now. DirectX's clustered geometry
  (CLAS / PTLAS) is what our acceleration structures were already shaped after (see
  [Ray tracing, phase 0](rendering.md#ray-tracing-phase-0)).

## 1. The abstraction: Vulkan's calls, implemented on Direct3D 12 (as Metal does)

**What the code has today.** No graphics API is hidden behind an interface. Each rendering module keeps its OpenGL code and has
a Vulkan branch beside it (`vk::is_active()`, about 145 places). Those branches call two things:

- the `rac1::vk` API (`runtime/vk/vk_context.h`, about 70 functions): frames, targets, the per-frame ring, images, buffers,
  samplers, pipelines and transfers;
- about 110 raw Vulkan entry points through volk's global function pointers (`vkCmdBindPipeline`, `vkCmdBindDescriptorSets`,
  `vkUpdateDescriptorSets`, `vkCmdDrawIndexedIndirect`, `vkCmdPipelineBarrier2`, the `*AccelerationStructureKHR` calls...).

**The precedent.** Metal is not a third copy of the renderer. `runtime/mtl/vk_on_metal.mm` implements the `rac1::vk` API and
points volk's function pointers at Metal versions, and the modules' Vulkan branches run unchanged (`docs/metal.md`). With 658
lines for the shim and 1,987 for `mtl_context.mm`, it draws the whole game, the modern lighting included.

**The proposal: do the same for Direct3D 12.**

- `runtime/d3d12/d3d12_context.{h,cpp}`: the device, the queue, the swapchain, fences, heaps, the ring, root signatures, PSOs,
  the retire queue (section 5), and the utility shaders (blits, scaled and flipped copies, depth copies).
- `runtime/d3d12/vk_on_d3d12.cpp`: the `rac1::vk` API and volk's pointers, implemented on `rac1::d3d12`. As in the Metal shim,
  Vulkan handles become tokens or pointers to our own objects: a `VkImage` is a resource with its views, a `VkPipeline` is a
  PSO (or a family of PSOs keyed by the target's formats), and a `VkDescriptorSet` is the descriptors written to it.

**What differs from Metal: one executable, two backends at run time.** On macOS, `vk_on_metal.mm` replaces `vk_context.cpp` at
build time. On Windows, Vulkan and Direct3D 12 must both be in the game, picked when the window is made:

- `vk_context.cpp` defines its functions in an inner namespace (`rac1::vk::native`), and so does `vk_on_d3d12.cpp`
  (`rac1::vk::d3d12`). A small dispatcher (`vk_dispatch.cpp`) defines the public `rac1::vk::*` and forwards each call to the
  backend that `init` chose. One X-macro list (`vk_api.inc`) declares the functions once for all three. Linux keeps the direct
  build, with no dispatcher.
- volk's globals are overwritten by the D3D12 layer at its `init`, as Metal's are. Vulkan's `init` never runs in that process.

**Rejected:** (a) a native D3D12 branch in each module beside the GL and VK branches. That would be a third copy of 10 files
(`mrp_lighting.cpp` alone is 6,300 lines), to keep in step forever. (b) Mesa's Dozen (Vulkan on D3D12). It is not shipped on
Windows, it has no ray queries, and it would hand driver quality back to a translation layer we do not control.

**What the layer costs us.** The renderer stays Vulkan-shaped. Something that only Direct3D can express (work graphs, DXR 1.2's
opacity micromaps, real CLAS / PTLAS) needs a targeted `d3d12::is_active()` branch in the one module that wants it, as Metal's
flat-input rotation lives in its generator. PIX still sees every real D3D12 call, so captures and timings lose nothing.

**Size.** About 3,000 to 4,000 lines for the layer, 400 for the shader generator, and a few dozen lines in `orig_main.cpp`
(the selection, the markers and the Renderer row). The rendering modules should not change, except where section 3's
instance-index rule needs it.

## 2. Shaders: GLSL → SPIR-V → HLSL → DXIL, at build time

The shaders stay the GLSL of `tools/gen_vk_shaders.py`, the one source for Vulkan and Metal. A new
`tools/gen_d3d12_shaders.py`, modelled on `gen_metal_shaders.py`, runs:

1. `glslc` → SPIR-V (already done for Vulkan; shaderc is in the private MSYS2);
2. `spirv-cross --hlsl --shader-model 66 --flip-vert-y --fixup-clipspace` → HLSL. `spirv-cross` is **already installed** in the
   toolchain as a shaderc dependency (1.4.363). These are the same two clip-space options that Metal uses: the pictures stay in
   OpenGL's orientation (row 0 at the bottom) and the depth goes from -1..1 to 0..1. Descriptor set *n* becomes register space
   *n*. Combined image samplers become a `Texture` + `SamplerState` pair. Push constants become `cbuffer` b0 in a space of their
   own, bound as root constants;
3. DXC → DXIL (signed), embedded in the game like the SPIR-V. The generator also writes `d3d12_shader_table.inc`: for each
   shader, its resources by (set, binding), each one's kind (CBV, SRV, UAV, sampler) and whether a storage buffer is written
   (from `spirv-cross --reflect`). The layer builds the root signatures from that table.

**DXC is not in MSYS2.** Microsoft publishes it on GitHub (`microsoft/DirectXShaderCompiler`, MIT / LLVM licence) as a zip
with `dxc.exe`, `dxcompiler.dll` and `dxil.dll` for Windows, and a Linux build.

- **Setup (Windows):** `tools/windows/toolchain.ps1` downloads one pinned release into `.toolchain/dxc/` and checks its
  SHA-256. This happens automatically, like the MSYS2 bundle; nothing is installed by hand.
- **CMake:** `RAC1_D3D12=AUTO|REQUIRED|OFF`, like `RAC1_VULKAN`. Under AUTO, no DXC means the backend is built without shaders
  and never starts. The setup configures with REQUIRED.
- **CI:** the MSYS2 job takes the same pinned zip. The Linux `windows-cross` job uses DXC's Linux build to compile every shader,
  which checks them, and links the layer against `mingw-w64`'s D3D12 headers (or DirectX-Headers fetched by
  `cmake/dependencies.cmake`, as Vulkan-Headers is). **To check in M0:** whether DXIL signed on Linux is accepted by the Windows
  runtime. Newer DXC releases build the validator from source. If it is not, the cross job only compiles the shaders, and the
  released Windows build is the MSYS2 job's.

**Also to check in M0:**

- **The ray-query variants** (`kMrpVu7FsRt`, `kMrpVu7FsRtHalf`, the moby RT ones): does SPIRV-Cross translate
  `GL_EXT_ray_query` to HLSL `RayQuery<>`? If not, those few variants are written by hand in HLSL, in the generator, beside
  their GLSL.
- **The tfrag compute shader's doubles** (the EE's rounding): DXIL has `double` with
  `D3D12_FEATURE_DATA_D3D12_OPTIONS.DoublePrecisionFloatShaderOps`. A check like `tests/metal/tfrag_double_check.mm`
  compares them bit for bit with the CPU. As on Vulkan, a device without doubles makes the tfrags on the CPU.

## 3. Descriptors and root signatures, in place of descriptor sets

What the renderer uses (counted in the sources): combined image samplers (34), storage buffers (19), uniform buffers (8), one
separate sampled image and sampler, acceleration structures (3). It uses no dynamic offsets and no storage images. Sets come
from transient pools reset each frame (`alloc_descriptor_set`), plus a few allocated once.

- **Heaps:**
  - one shader-visible CBV/SRV/UAV heap (about 500 k descriptors), used as a ring split per frame in flight;
  - one shader-visible sampler heap (2,048), filled once from the sampler cache (`get_sampler` already de-duplicates them);
  - non-visible CPU heaps for the views each image and buffer keeps (SRV, UAV, RTV, DSV).
- **A `VkDescriptorSet`** is a CPU-side array of descriptor handles, filled by `vkUpdateDescriptorSets`. At
  `vkCmdBindDescriptorSets` the layer copies the array into the frame's ring (`CopyDescriptorsSimple`) and sets the root
  descriptor table. Transient and long-lived sets work alike. Copying a set again only when it changed since its last bind
  this frame is an optimisation for later.
- **A `VkPipelineLayout`** becomes a root signature: up to 32 DWORDs of root constants for the push constants (every pass
  keeps to 128 bytes), then, for each set, one CBV/SRV/UAV table and one sampler table when the set has samplers. With up to 4
  sets that is at most 40 of the 64 DWORDs. Uniform buffers are CBVs: the ring's default alignment is already 256 bytes, as
  D3D12 requires. Storage buffers are raw (`ByteAddressBuffer`) SRVs, or UAVs where the shader writes them.
- **Requirements checked at start:** resource binding tier 2 or higher (tier 3 for the RT texture array indexed non-uniformly),
  shader model 6.0 (wave ops for the world shader's ballot loop), dual-source blending, Int64 and double shader ops.

**The instance index (the one rule that needs care).** In Vulkan, `gl_InstanceIndex` includes the draw's `firstInstance`. In
HLSL, `SV_InstanceID` starts at 0. The world's and the mobys' indirect draws use `cmds[gl_InstanceIndex]` (in
`gen_vk_shaders.py`). The layer draws `vkCmdDrawIndexedIndirect` with a command signature `{root constant: first instance;
DrawIndexed}`. SPIRV-Cross reads that constant as `SPIRV_Cross_BaseInstance`, and likewise `SPIRV_Cross_BaseVertex`.

- Indirect commands that the CPU wrote are repacked into the frame's ring. The Metal shim already repacks CPU-written indices.
- Commands that the GPU writes (the tfrag compute shader) are written in the D3D12 layout by that shader's D3D12 variant, the
  way Metal's tfrag writes its triangles pre-rotated.
- Shader model 6.8's `SV_StartInstanceLocation` would avoid all of this, but it needs the Agility SDK (section 9). It is a
  later simplification, not the MVP.

**The provoking vertex.** D3D takes flat inputs from the first vertex, as Metal does. We reuse Metal's solution: shaders marked
`// rac1: flat inputs` get their indices rotated (a, b, c) → (c, a, b).

## 4. The frame, synchronisation and barriers

- **One direct queue.** The renderer has one Vulkan queue, and async compute is not needed for parity. 2 frames in flight
  (`kFramesInFlight`), each with a command allocator, a list, a fence value, a 32 MB slice of the upload ring (an UPLOAD heap,
  mapped persistently) and a slice of the descriptor ring.
- **Fences.** One `ID3D12Fence` with a value that only increases. Each frame signals its value. `begin_frame` waits for the
  value of the slot it reuses and times the wait (`last_fence_wait_ms`, which the frame extrapolation reads).
- **Barriers.** Images already carry a tracked `VkImageLayout` (`GpuImage::layout`, `transition_image`). The layer maps each
  layout to a `D3D12_RESOURCE_STATES` and issues legacy transition barriers. The buffer barriers in `vkCmdPipelineBarrier(2)`
  (9 sites) become UAV barriers or state transitions. Enhanced barriers (closer to synchronization2) need a newer runtime
  (`OPTIONS12`) and are a later option, not a dependency.
- **The upload batch** between frames (a level's load: one command list submitted at the next `begin_frame` without a wait)
  keeps its semantics: a list of its own, signalled before the frame's.
- **Memory.** MVP: committed resources (the renderer makes few, large objects), a DEFAULT heap for GPU data, UPLOAD for the
  ring and staging, READBACK for screenshots and the debug crosshair's depth. D3D12 Memory Allocator (MIT) only if
  measurements ask for it.
- **The gaps between the APIs, handled in the layer:**
  - no blit: scaled copies are a utility shader, as Metal's are;
  - a depth-and-stencil copy must cover a whole subresource: partial depth copies go through a shader;
  - `vkCmdClearAttachments` with rectangles becomes `ClearRenderTargetView` / `ClearDepthStencilView` with rects;
  - depth clamp becomes `DepthClipEnable = FALSE`;
  - `fillModeNonSolid` becomes `D3D12_FILL_MODE_WIREFRAME`;
  - D32S8 becomes `D32_FLOAT_S8X24_UINT`, with typeless views for sampling the depth or the stencil;
  - pipelines created inside a frame take the current target's formats (`formats_from_desc == false`), so a `VkPipeline` is a
    small map from (RTV format, DSV format) to PSO.

## 5. Resource lifetimes: deferred destruction from day one

The bug fixed in cb8735e: `mrp_rt_level` destroyed acceleration structures while a frame that used them was still being
recorded. D3D12 makes that class of bug worse: `Release()` frees memory immediately, the debug layer catches only some of it,
and the symptom is a removed device. So in the layer:

- **One retire queue.** Every destroy (`destroy_buffer`, `destroy_image`, `vkDestroy*`, the RT structures, a set's
  descriptors, PSOs) pushes `{object, fence value of the frame being recorded}`. The release happens in `begin_frame`, once the
  fence has passed that value. Destroying something used earlier in the same frame is therefore safe by construction.
- **`destroy_*_now`** keeps its meaning only where it is safe. Between frames, it flushes, waits, and releases. Inside an open
  frame, it retires the object like `destroy_*` instead of freeing it under the list being recorded. With
  `RAC1_D3D12_DEBUG=1` it also logs the call site, which would have pointed at the cb8735e bug the first time it ran.
- **Ownership:** raw pointers with explicit release through the queue. No `ComPtr` destructors that free at a scope's end in
  the middle of a frame.
- **Rings** (upload and descriptors) are reset only when their frame's fence has passed. That is the same rule, by
  construction.
- **On a removed device** (`DXGI_ERROR_DEVICE_REMOVED` / `HUNG`), the log gets the reason
  (`GetDeviceRemovedReason`) and DRED's breadcrumbs and page-fault address. The renderer stays black while the game runs on,
  and the next start falls back, as `VK_ERROR_DEVICE_LOST` does today (section 8).

## 6. DXR for Water Reflections Medium (RT)

The RT path uses **inline ray queries** in fragment shaders (`GL_EXT_ray_query`), not ray-tracing pipelines. DXR 1.1's
`RayQuery` (shader model 6.5) is the same model, so no shader tables or hit groups are needed.

| Vulkan (what `mrp_rt.cpp` calls) | Direct3D 12 |
|---|---|
| `vkGetAccelerationStructureBuildSizesKHR` | `GetRaytracingAccelerationStructurePrebuildInfo` |
| `vkCmdBuildAccelerationStructuresKHR` (build, update) | `BuildRaytracingAccelerationStructure` (`PERFORM_UPDATE` for updates) |
| `vkCmdWriteAccelerationStructuresPropertiesKHR` + query pool (compacted size) | `EmitRaytracingAccelerationStructurePostbuildInfo` into a buffer, read back |
| `vkCmdCopyAccelerationStructureKHR` (compact) | `CopyRaytracingAccelerationStructure(COMPACT)` |
| `VkAccelerationStructureInstanceKHR` (64 bytes) | `D3D12_RAYTRACING_INSTANCE_DESC`: **the same 64-byte layout**, so the instance buffers are reused unchanged |
| `vkGetBufferDeviceAddress` / `buffer_address` | `GetGPUVirtualAddress` |
| the AS descriptor | an SRV with `RAYTRACING_ACCELERATION_STRUCTURE` view dimension in the set's table |
| `VK_KHR_fragment_shading_rate` (`RAC1_RT_RES=2`) | Variable rate shading tier 1 or higher, `RSSetShadingRate(2X2)` |

- The structures are buffers in `RAYTRACING_ACCELERATION_STRUCTURE` state, with UAV barriers between a build and its use. They
  are retired through section 5's queue. The top level's switch at the frame's start (cb8735e) stays as it is.
- `rt_enabled()` on D3D12: `OPTIONS5.RaytracingTier >= 1_1`, plus resource binding tier 3 (the texture array is indexed
  non-uniformly with `NonUniformResourceIndex`).
- `RtAccel` (the interface `mrp_rt.cpp` already keeps for another backend) is the place where real CLAS / PTLAS could arrive
  later, as a D3D12-only implementation. That is not part of this plan.

## 7. Swapchain, present and frame pacing

- **Window:** GLFW with `GLFW_NO_API` (as for Vulkan), and `glfwGetWin32Window` for the HWND.
- **Adapter:** `IDXGIFactory6::EnumAdapterByGpuPreference(HIGH_PERFORMANCE)`, then the same best-first check as Vulkan
  (discrete, integrated, others), with WARP last and only when asked (`RAC1_D3D12_WARP=1`, for tests).
- **Swapchain:** flip model (`FLIP_DISCARD`), 3 buffers, BGRA8 or RGBA8, `FRAME_LATENCY_WAITABLE_OBJECT` with
  `SetMaximumFrameLatency(1)`. With V-Sync off: `ALLOW_TEARING` and `Present(0, DXGI_PRESENT_ALLOW_TEARING)`, which G-Sync and
  FreeSync need.
- **Frame pacing:** the waitable object replaces the fence wait as the place where the main thread blocks. `set_force_fifo`,
  present feedback and `take_present_times` are fed by `IDXGISwapChain::GetFrameStatistics` (present counts and their
  QPC times), which the frame extrapolation (`frame_extrap.inc`) already consumes in Vulkan's form.
- **Optimus without a MUX** (the XPS 15 9520): the dGPU renders, and frames reach a display attached to the iGPU through a
  cross-adapter copy that DWM composes. We check with PresentMon which present mode we get on each output
  ("Hardware: Independent Flip" or "Composed: Copy with GPU"), on the laptop panel and on the external 1440p@120. We log it,
  as the Windows FPS-cap work did for Vulkan.
- **Headless:** no swapchain. We render to the offscreen image and read it back, as Vulkan does, so the tours' pictures can be
  compared with OpenGL's.

## 8. Choosing it, falling back, the markers

- Renderer row: **Direct3D 12** appears on Windows only, beside Vulkan and OpenGL. `RAC1_RENDERER=d3d12` works for one run.
  `auto` stays **Vulkan** until milestone M6 decides otherwise.
- **Fallback:** Direct3D 12 → Vulkan → OpenGL. A start that fails says why (`[renderer] Vulkan instead of Direct3D 12: ...`),
  in the log and in the row's help, in the game's language.
- **Markers:** like Vulkan's (`d3d12_start_pending`, `d3d12_failed`), with the same testing switches (`RAC1_D3D12_FAIL=...`).

## 9. Debug layer, PIX and the profiler

- `RAC1_D3D12_DEBUG=1`: `ID3D12Debug::EnableDebugLayer`, the info queue's messages in the log (break on corruption in debug
  builds), DRED on. `=2` also turns on GPU-based validation (slow). The debug layer comes with Windows' optional "Graphics
  Tools" feature: a developer's tool, never needed by a player.
- **PIX:** a debug marker at each profiler stage. The profiler already brackets the GPU's stages with timestamps, and the same
  points call `BeginEvent` / `EndEvent` with PIX's event format, with no WinPixEventRuntime dependency. With `RAC1_PIX=1` the
  game loads `WinPixGpuCapturer.dll` from PIX's install folder before the device is made, for captures at launch and
  programmatic ones.
- **Debug names:** `SetName` on every resource and PSO, from the names the modules already give their pipelines and images.
- **Profiler:** GPU times from a timestamp query heap (`ResolveQueryData` into a READBACK buffer, read frames later, never
  waited for) and `GetTimestampFrequency`. VRAM comes from `IDXGIAdapter3::QueryVideoMemoryInfo`, in place of
  `VK_EXT_memory_budget`.
- **ImGui:** `imgui_impl_dx12`, with its SRVs taken from a reserved part of the shader-visible heap.
- **Pipeline cache:** at first we rely on the driver's own shader cache. `ID3D12PipelineLibrary` (in the settings folder, like
  `vk_pipeline_cache.bin`) comes in M5 if first starts hitch.

**The Agility SDK** (a `D3D12Core.dll` placed next to the game) is **not** in the MVP. We use the runtime that ships with
Windows 10 2004+ and Windows 11, which has DXR 1.1 and shader model 6.5–6.6. It would bring SM 6.8
(`SV_StartInstanceLocation`), enhanced barriers and DXR 1.2. We take it only if a milestone needs it, and then it is fetched
by the setup like DXC.

## 10. Milestones

Each milestone ends with a build on the MSYS2 toolchain and on the cross CI, and a run on Daino's XPS (RTX 3050 Ti, Optimus,
1440p@120).

| | What | Done when |
|---|---|---|
| **M0** | Shaders: `gen_d3d12_shaders.py`, DXC fetched by `toolchain.ps1`, `RAC1_D3D12` in CMake, the shader table, the CI jobs | Every shader in `gen_vk_shaders.py` reaches DXIL. The open points of §2 are answered (ray queries, DXIL signing on Linux, doubles) |
| **M1** | Device and frame: the dispatcher, adapter choice, swapchain, fences, rings, the retire queue, the debug layer, DRED, ImGui | `RAC1_RENDERER=d3d12` opens a window that clears, draws the debug menu, presents with and without V-Sync, and reads back a headless frame. No debug-layer errors |
| **M2** | **MVP: the original graphics.** Graphics Original: the 2D, the world (tfrag compute, ties, shrubs, sky), the mobys, drop shadows (stencil), particles and effects, program 7's seas, Water Reflections Low / Medium, render scale, the movies, frozen frames, screenshots | The 19-level tour (two pictures each) against OpenGL is within Vulkan's tolerance (mean difference ≤ 0.3 / 255, under 0.5 % of pixels off by more than 8). A full playthrough of one level shows no debug-layer errors |
| **M3** | Graphics Enhanced: the modern lighting (sun cascades, point-light cubes, tiles), SSAO, sun rays, emissive surfaces, Surface Detail, ambient particles | The same tour with Daino's settings, against OpenGL |
| **M4** | DXR: Water Reflections Medium (RT), half resolution, 2×2 shading rate, the mobys in the RT scene (phase 3) | Rilgar, Pokitaru and Novalis against Vulkan's RT pictures, the GPU times in the table of [Ray tracing, phase 2](rendering.md#ray-tracing-phase-2) measured on D3D12 as well. No removed device over a full tour with level changes |
| **M5** | Polish: tearing / VRR, the waitable swapchain and present statistics in the frame extrapolation, the Renderer row and its fallback and markers, PIX markers, the profiler's GPU stages and VRAM, the pipeline library if needed, a headless smoke test on WARP in the Windows CI, `docs/d3d12.md` | A player can choose it, and a failure falls back by itself with a reason |
| **M6** | Decide: Vulkan against Direct3D 12 on the XPS and on whatever Windows machines testers have (frame time, pacing, first-start hitches) | We decide whether `auto` picks Direct3D 12 on Windows |

M0 and M1 are mostly independent of the rendering modules. M2 is where most of the shim's breadth is exercised: by the end of
M2 all ~110 entry points, except the acceleration-structure ones, have to work.

## 11. Risks and open questions

1. **The instance index (§3)** is the one change that reaches a shader's output layout (the tfrag compute's indirect
   commands). Everything else is contained in the layer.
2. **SPIRV-Cross and ray queries:** if it cannot translate them, a few RT variants are written by hand in HLSL.
3. **DXIL signing on the Linux cross job:** if the cross job cannot make shaders the Windows runtime accepts, the release build
   is the MSYS2 job's.
4. **PSO hitches:** D3D12 PSOs are compiled when they are created. Pipelines made lazily in the middle of a frame (`mrp_2d`'s
   blend-keyed ones, the targets' format variants) may hitch the first time they appear. The driver cache helps after the
   first run; `ID3D12PipelineLibrary` in M5 if not.
5. **Optimus present path:** pacing on a display attached to the iGPU may differ from Vulkan's. We measure it before M6
   decides anything.

**For Daino to decide:**

- (a) the Vulkan-on-D3D12 layer (§1) rather than D3D12 branches in each module;
- (b) the setup downloading DXC (about 25 MB, Microsoft's official release, pinned and checked);
- (c) no Agility SDK until a milestone needs it;
- (d) the fallback order Direct3D 12 → Vulkan → OpenGL, with `auto` staying Vulkan until M6.
