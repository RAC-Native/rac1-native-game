cmake_minimum_required(VERSION 3.20)
# the release's version (semantic): bumped at each release, with its tag vX.Y.Z (the in-game update check compares
# it with the latest release's: docs/settings.md)
project(rac1-native VERSION 0.9.2 LANGUAGES C CXX)
if(APPLE)
    enable_language(OBJC OBJCXX)  # (the Metal renderer: docs/metal.md; OBJC too, else GLFW's .m files build as C++)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# (a Debug build runs many times slower than the game needs)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
    message(FATAL_ERROR "rac1-native builds with GCC or clang (on Windows: clang or GCC for MinGW-w64, see docs/platforms.md); "
                        "this is ${CMAKE_CXX_COMPILER_ID}.")
endif()

add_compile_options(-Wall -Wextra -Wpedantic)
# the game's code runs with the host FPU rounding toward zero (runtime/ee/ps2_fpu.h): no folding or
# moving of float operations that assumes round-to-nearest, and no a * b + c fused into one rounding
# (the same float operations from GCC and clang, on Linux and Windows: docs/platforms.md)
add_compile_options(-frounding-math -ffp-contract=off)
# the emulated memory is read and written through several types (Vec4 floats, 32-bit words, bytes): no type-based
# alias analysis, which lets the optimizer reorder or drop those accesses (clang's -O2 did, in ovl_24_25.cpp: the moby
# grid stayed empty, the mobys' state went wrong; GCC's happened not to)
add_compile_options(-fno-strict-aliasing)
# The game is always compiled on the player's own machine (./setup.sh): RAC1_NATIVE_ARCH=ON compiles it for that machine's
# CPU (-march=native: AVX2 / AVX-512 where it has them), which the release build cannot assume. The float rules above stay:
# -ffp-contract=off keeps a * b + c two roundings even where the CPU has FMA (the PS2 has none: a fused multiply-add
# changes the last bit, and the game's state), and nothing like -ffast-math: the game's state stays bit for bit the same
# (checked with RAC1_RAMHASH, the oracle and the reference images: docs/architecture.md). Off by default (a build for
# this CPU runs on no older one); ./setup.sh --native-arch on.
option(RAC1_NATIVE_ARCH "Compile for this machine's CPU (-march=native), the float rules kept" OFF)
if(RAC1_NATIVE_ARCH)
    add_compile_options(-march=native)
    # (Windows with GCC: GCC aligns AVX spills to 32 bytes on a stack Windows aligns to 16 only, GCC bug 54412; the
    # assembler makes its aligned vector moves unaligned ones, binutils 2.38 or newer. clang has no such problem)
    if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options(-Wa,-muse-unaligned-vector-move)
    endif()
    message(STATUS "RAC1_NATIVE_ARCH: compiled for this machine's CPU (-march=native)")
endif()

# The memory accessors (ee_read / ee_write and the routines' lw_ / sw_ / lq / sq...), the VU0 macro ops (vu0_nf.h, vu0_regs.h's
# lane helpers) and the FPU helpers are small functions called millions of times a frame by the ported and generated code. At -O2
# GCC kept them out of line (each a call, its operands through memory); RAC1_INLINE_HELPERS=ON forces their fast paths inline
# (always_inline) and keeps the rare paths (a null address, a flagged VU0 op, a DMA register) out of line and cold. The same C++,
# so the same game state; faster world passes, but the game code as a whole about the same, a binary 2.5 times bigger and a
# build twice as long (docs/performance.md), so OFF by default for now.
option(RAC1_INLINE_HELPERS "Force the memory accessors' and the VU0 ops' fast paths inline" OFF)
if(RAC1_INLINE_HELPERS)
    add_compile_definitions(RAC1_INLINE_HELPERS=1)
endif()

# Short of that: the same accessors declared inline without forcing them (the compiler's own choice per call site), their
# null-address error out of line and cold - their body is then the pointer and the copy - and a quadword's load / store as one
# access. The same C++ and the same game state; the game's code 9 to 15 % faster for 4 % more code and the same build time
# (docs/performance.md), so ON; OFF gives the accessors as they were (to compare). RAC1_INLINE_HELPERS=ON overrides it.
option(RAC1_ACCESSORS_INLINE "The memory accessors declared inline (not forced), a quadword in one access" ON)
if(RAC1_ACCESSORS_INLINE)
    add_compile_definitions(RAC1_ACCESSORS_INLINE=1)
endif()

# Windows (MinGW-w64, with clang or GCC): see docs/platforms.md
if(WIN32)
    enable_language(RC)  # (the program's manifest: src/platform/win32/)
    # (the Win32 headers without their min / max macros and rarely used parts)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
    # (GCC's assembler needs the large object format for the biggest generated sources; clang picks it itself)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options(-Wa,-mbig-obj)
    endif()
endif()

find_package(OpenGL REQUIRED)

# ---- third-party libraries (THIRD_PARTY_NOTICES.md) ----
# kept in third_party/: glad (a generated loader), 989snd (OpenGOAL's, adapted), gamecontrollerdb (data), stb_vorbis
# (the level composer's Ogg Vorbis decoder)
# (testing, 2026-12-20) the Wii U port's view of the chain reader and of program 7's port compiled on the PC (src/game/render/wiiu_view.h):
# RAC1_WIIU_VU7_HOST, RAC1_MRP_CHAIN_HASH and RAC1_VU1_FAST checked headless. OFF (the default) leaves the PC's objects as dev's.
option(RAC1_WIIU_VIEW_PC "compile the Wii U view of the chain reader and program 7's port on the PC (testing)" OFF)
if(RAC1_WIIU_VIEW_PC)
    add_compile_definitions(RAC1_WIIU_VIEW_PC=1)
endif()
add_subdirectory(third_party/glad EXCLUDE_FROM_ALL)
add_subdirectory(third_party/stb_vorbis EXCLUDE_FROM_ALL)
add_subdirectory(third_party/989snd)
# downloaded at configure time: GLFW, GLM, Dear ImGui, TinyGLTF, miniaudio
include(cmake/dependencies.cmake)

# ---- engine/ : rac-engine, the engine the native ports share (a git submodule, pinned; its docs/DESIGN.md). It is added
# after the compile options and the third-party targets above (the profiler draws on glad's and glfw's), so its targets get
# those options (it adds none of its own). Its modules are linked PRIVATE by the
# program and the tests only, never by the game's units (rac1_game, rac1_runtime: their flags stay as they were; the
# forwarding headers at the old paths reach the engine's headers by their place in the submodule). RAC1's description: ----
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME rac1)
set(RAC_GAME_APP_NAME rac1-native)  # (the settings' and data's folders: ~/.config/rac1-native, ~/.local/share/rac1-native)
set(RAC_GAME_ENV_PREFIX RAC1_)      # (every variable the engine reads keeps its RAC1_ name: RAC_ENV("DUALSENSE_OUT"))
set(RAC_GAME_NAMESPACE rac1)
set(RAC_GAME_ENGINE_API 0)
# the engine release engine/ is pinned to (the tag v0.1.32, engine/CHANGELOG.md): the configure stops when they differ
set(RAC_GAME_ENGINE_VERSION 0.1.33)
set(RAC_GAME_TRACE_ID 0)            # (the behaviour trace's header word: the goldens hold 0)
set(RAC_GAME_REQUIRED_OPTIONS -frounding-math -ffp-contract=off -fno-strict-aliasing)  # (checked by the engine)
# (the modules taken from the engine so far; the rest of the description comes with each later module)
set(RAC_GAME_MODULES pad platform io audio profiler jobs vk verify ps2 content edit skin fur control input ui look water mods progress ps2_card crash safe_start games formats borrow)  # (look: the occlusion's and the sun's rays' GLSL, engine docs/graphics.md; control: game/enhance/advanced.cpp; fur: game/render/fur.h; skin: game/render/skins.h; input: host/host_input.h; ui: src/host/menu_pointer.h; water: game/render/mrp_waves.h; mods: runtime/kernel/mods.cpp, game/enhance/mods_menu.cpp; progress: the launcher's progress.json, src/host/progress.cpp; ps2_card: the PS2 memory cards of save_cli; games, formats, borrow: runtime/kernel/mods_borrow.cpp)
# (the multiplayer, on the main menu and in the pause menu: src/game/net/ over the engine's net module. OFF leaves it out)
option(RAC1_NET_LOBBY "the multiplayer: online and split screen (the engine's net module)" ON)
if(RAC1_NET_LOBBY)
    list(APPEND RAC_GAME_MODULES net world)  # (world: the levels' flags as facts, shared between planets: progress_map.cpp)
endif()
# (the Wii U port's world renderer, the engine's, beside the PC's own: src/native/world_adapter.h. OFF, the default, the PC builds what dev has)
option(RAC1_NATIVE_WORLD_PC "the engine's native world renderer on the PC too (testing: RAC1_NATIVE_WORLD=check or draw)" OFF)
if(RAC1_NATIVE_WORLD_PC)
    if(APPLE)
        message(FATAL_ERROR "RAC1_NATIVE_WORLD_PC: not on macOS")
    endif()
    list(APPEND RAC_GAME_MODULES scene)
    set(RAC_KNOB_VK_GPU_DEVICE 1)
    add_compile_definitions(RAC1_HAS_NATIVE_WORLD=1)
endif()
# (the profiler's stages, workers, parts and options: R&C1's file, also on the game's include path as <rac_game/...>)
set(RAC_GAME_PROFILER_ZONES ${CMAKE_CURRENT_SOURCE_DIR}/src/rac_game/profiler_zones.def)
# (the knobs, RAC1's behaviour where rac3-native-game's differs: the engine's src/rac/<module>/CMakeLists.txt)
set(RAC_KNOB_COROUTINE 1)           # (the coroutine: the hand-written switch, coroutine_*.S; Windows: the fiber resumed from any thread)
set(RAC_KNOB_WIN32_THREAD_LIST 1)   # (Windows: the profiler's thread list a snapshot kept, taken again at most every 5 s)
set(RAC_KNOB_JOBS_ONE_CALLER 1)     # (the job pool: two threads calling parallel_for at once run one after the other)
set(RAC_KNOB_JOBS_PLACED 0)         # (the job pool: the workers never placed on cores)
set(RAC_KNOB_VK_RAY_TRACING 1)      # (Vulkan: ray queries turned on when the device has them, unless RAC1_RT=0: Water Reflections' RT values)
set(RAC_KNOB_VK_GPU_CHOICE 1)       # (Vulkan: the GPU row, Options > Display > GPU, RAC1_GPU)
set(RAC_KNOB_VK_PERF 0)             # (Vulkan: none of rac3-native-game's extra device features; its frame switches off unless set to 1)
# (Windows: the Direct3D 12 renderer beside Vulkan, RAC1_RENDERER=d3d12, the engine's docs/d3d12.md. RAC1_D3D12: AUTO, without dxc
# built without its shaders and never starting; REQUIRED, no dxc an error; OFF, left out)
if(WIN32)
    set(RAC1_D3D12 AUTO CACHE STRING "the Direct3D 12 renderer: AUTO (no shaders without dxc), REQUIRED (no dxc: an error) or OFF")
    set_property(CACHE RAC1_D3D12 PROPERTY STRINGS AUTO REQUIRED OFF)
    if(NOT RAC1_D3D12 STREQUAL "OFF")
        # (what the layer and ImGui's DX12 backend use that an old MinGW-w64's headers have not: Ubuntu 24.04's, 11)
        include(CheckCXXSourceCompiles)
        check_cxx_source_compiles("
            #include <windows.h>
            #include <d3d12.h>
            #include <dxgi1_6.h>
            int main() {
                PFN_D3D12_SERIALIZE_ROOT_SIGNATURE serialize = nullptr;
                ID3D12GraphicsCommandList5* list = nullptr;
                ID3D12DeviceRemovedExtendedData* dred = nullptr;
                ID3D12InfoQueue* queue = nullptr;
                IDXGIFactory6* factory = nullptr;
                D3D12_FEATURE_DATA_D3D12_OPTIONS6 options = {};
                D3D12_RAYTRACING_INSTANCE_DESC instance = {};
                (void)serialize; (void)list; (void)dred; (void)queue; (void)factory; (void)options; (void)instance;
                return D3D12_RAYTRACING_TIER_1_1 + D3D_SHADER_MODEL_6_6 + D3D12_SHADING_RATE_2X2;
            }" RAC1_D3D12_HEADERS)
        if(RAC1_D3D12_HEADERS)
            set(RAC_KNOB_VK_D3D12 1)
        elseif(RAC1_D3D12 STREQUAL "REQUIRED")
            message(FATAL_ERROR "RAC1_D3D12=REQUIRED: this compiler's Direct3D 12 headers are too old (MinGW-w64 12 or later).")
        else()
            message(STATUS "Direct3D 12: this compiler's headers are too old - left out")
        endif()
    endif()
endif()
set(RAC_GAME_RENDERER_ROW "Options > Display > Renderer")  # (the log's line when the GPU is lost)
set(RAC_KNOB_GUARD_FULL 1)          # (the bridge guard: the engine's core with what RAC1's has beyond it, and RAC1's log lines)
set(RAC_KNOB_TRACE_FLUSH 0)         # (the behaviour trace: not flushed at each frame, RAC1's log lines)
# (the PS2 runtime, rac::ps2, stage A5: the EE's memory, the interpreters, VU0, the SIF; runtime/{kernel,ee,vu,iop,sif}'s
# headers forward to <rac/ps2/...>)
# The movies' MPEG-2 pictures (the engine's ps2 group movie, its form rac1: engine docs/a5-gs-movie.md): FFmpeg's libavcodec
# when pkg-config finds it (optional), the target ffmpeg_avcodec the engine links (RAC_KNOB_MOVIE_DECODER: 1 when it exists). Without it the game runs and its movies are skipped (logged).
option(RAC1_MOVIES "Decode the game's movies with libavcodec when found" ON)
option(RAC1_MOVIES_REQUIRED "Stop the configuration when libavcodec is not found (a package to hand out: its movies must play)" OFF)
if(RAC1_MOVIES)
    find_package(PkgConfig QUIET)
    # (Windows, an ' in the folder's path (C:/Users/O'Neil): pkg-config does not escape it, and its flags come out empty)
    if(PkgConfig_FOUND AND NOT (WIN32 AND "${CMAKE_SOURCE_DIR}${CMAKE_CXX_COMPILER}" MATCHES "'"))
        pkg_check_modules(RAC1_AVCODEC QUIET IMPORTED_TARGET libavcodec libavutil)
        # (a Homebrew FFmpeg when the system has no development files for it)
        if(NOT RAC1_AVCODEC_FOUND AND NOT CMAKE_CROSSCOMPILING AND EXISTS "/home/linuxbrew/.linuxbrew/lib/pkgconfig/libavcodec.pc")
            set(ENV{PKG_CONFIG_PATH} "/home/linuxbrew/.linuxbrew/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
            pkg_check_modules(RAC1_AVCODEC QUIET IMPORTED_TARGET libavcodec libavutil)
        endif()
    endif()
    if(RAC1_AVCODEC_FOUND)
        message(STATUS "Movies: libavcodec ${RAC1_AVCODEC_libavcodec_VERSION}")
        add_library(ffmpeg_avcodec INTERFACE)
        target_link_libraries(ffmpeg_avcodec INTERFACE PkgConfig::RAC1_AVCODEC)
    elseif(WIN32 AND NOT CMAKE_CROSSCOMPILING)
        # (without pkg-config: FFmpeg's headers and libraries where the compiler looks for its own)
        find_path(RAC1_AVCODEC_INCLUDE_DIR libavcodec/avcodec.h)
        find_library(RAC1_AVCODEC_LIBRARY avcodec)
        find_library(RAC1_AVUTIL_LIBRARY avutil)
        if(RAC1_AVCODEC_INCLUDE_DIR AND RAC1_AVCODEC_LIBRARY AND RAC1_AVUTIL_LIBRARY)
            message(STATUS "Movies: libavcodec (${RAC1_AVCODEC_LIBRARY})")
            set(RAC1_AVCODEC_FOUND 1)
            add_library(ffmpeg_avcodec INTERFACE)
            target_include_directories(ffmpeg_avcodec SYSTEM INTERFACE ${RAC1_AVCODEC_INCLUDE_DIR})
            target_link_libraries(ffmpeg_avcodec INTERFACE ${RAC1_AVCODEC_LIBRARY} ${RAC1_AVUTIL_LIBRARY})
        else()
            message(STATUS "Movies: libavcodec not found: the game's movies are skipped")
        endif()
    elseif(APPLE)
        # (macOS without pkg-config: Homebrew's FFmpeg found by its headers and libraries)
        find_path(RAC1_AVCODEC_INCLUDE_DIR libavcodec/avcodec.h HINTS /opt/homebrew/include /usr/local/include)
        find_library(RAC1_AVCODEC_LIBRARY avcodec HINTS /opt/homebrew/lib /usr/local/lib)
        find_library(RAC1_AVUTIL_LIBRARY avutil HINTS /opt/homebrew/lib /usr/local/lib)
        if(RAC1_AVCODEC_INCLUDE_DIR AND RAC1_AVCODEC_LIBRARY AND RAC1_AVUTIL_LIBRARY)
            message(STATUS "Movies: libavcodec (${RAC1_AVCODEC_LIBRARY})")
            add_library(ffmpeg_avcodec INTERFACE)
            target_include_directories(ffmpeg_avcodec SYSTEM INTERFACE ${RAC1_AVCODEC_INCLUDE_DIR})
            target_link_libraries(ffmpeg_avcodec INTERFACE ${RAC1_AVCODEC_LIBRARY} ${RAC1_AVUTIL_LIBRARY})
        else()
            message(STATUS "Movies: libavcodec not found (brew install ffmpeg): the game's movies are skipped")
        endif()
    else()
        message(STATUS "Movies: libavcodec not found (pkg-config): the game's movies are skipped")
    endif()
    if(RAC1_MOVIES_REQUIRED AND NOT TARGET ffmpeg_avcodec)
        message(FATAL_ERROR "Movies: libavcodec not found, and RAC1_MOVIES_REQUIRED is on")
    endif()
endif()
set(RAC_GAME_PS2_GROUPS xgkick ee_memory ee_interp vu_interp vu0 sif vu1=rac1 iop=rac1 movie=rac1 gs_emu=rac1 disc=rac1)  # (the engine's definitions RAC1 takes: engine docs/a5.md, Groups)
set(RAC_KNOB_EE_SESSION 1)          # (the custom-level session RAM, the bridge guard's scratchpad switch, ee_journal_unsaved)
if(RAC1_INLINE_HELPERS)             # (the accessors: 2 forced inline, 1 declared inline, 0 as they were; RAC1_INLINE_HELPERS /
    set(RAC_KNOB_EE_ACCESSORS 2)    # RAC1_ACCESSORS_INLINE choose, as before)
elseif(RAC1_ACCESSORS_INLINE)
    set(RAC_KNOB_EE_ACCESSORS 1)
else()
    set(RAC_KNOB_EE_ACCESSORS 0)
endif()
set(RAC_KNOB_FPU_ARM_FZ 1)          # (the FPU: the FZ bit on AArch64)
set(RAC_KNOB_FPU_RAW 1)             # (the FPU helpers' raw forms switched by the environment)
set(RAC_KNOB_EE_INTERP 1)           # (RAC1's R5900 interpreter, the oracle's)
set(RAC_KNOB_VU_INTERP 1)           # (RAC1's VU interpreter)
set(RAC_KNOB_VU0_INTERLOCK 0)       # (VU0: no vif0_send / run_to_mbit of its own)
set(RAC_KNOB_SIF_FULL 0)            # (the SIF: RAC1's form, no end function called back, no state save / restore)
# (macOS: the Vulkan API is the Metal renderer's, compiled in the engine's rac::vk in place of its vk_context.cpp; what it
# needs is added to rac_vk with the Metal renderer below)
set(RAC_GAME_VK_APPLE_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/runtime/mtl/vk_on_metal.mm)
# (the coroutine's .S files, in the engine's platform: the language enabled here, where the program that links them is.
# RAC1_UCONTEXT=ON compiles only the ucontext switch, to compare: the engine's RAC_PLATFORM_FORCE_UCONTEXT; at run time
# RAC1_COROUTINE=ucontext picks it on Linux without a rebuild)
if(NOT WIN32)
    enable_language(ASM)
    option(RAC1_UCONTEXT "The coroutine switches with ucontext, not the hand-written switch (to compare)" OFF)
    set(RAC_PLATFORM_FORCE_UCONTEXT ${RAC1_UCONTEXT} CACHE BOOL "set from RAC1_UCONTEXT (CMakeLists.txt)" FORCE)
endif()
# (local engine work: -DRAC_ENGINE_DIR=<a rac-engine checkout> instead of the submodule)
set(RAC_ENGINE_DIR "" CACHE PATH "a rac-engine checkout to build instead of the submodule engine/ (local engine work only)")
if(RAC_ENGINE_DIR)
    add_subdirectory(${RAC_ENGINE_DIR} engine)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/engine/CMakeLists.txt)
    add_subdirectory(engine)
else()
    message(FATAL_ERROR "engine/ (the submodule rac-engine) is empty: git submodule update --init (./setup.sh does it)")
endif()
# (the engine's shader text RAC1's renderer splices into its own, OpenGL's and Vulkan's: a C++ string made of the file)
set(RAC1_ENGINE_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/engine)
if(RAC_ENGINE_DIR)
    set(RAC1_ENGINE_ROOT ${RAC_ENGINE_DIR})
endif()
set(RAC1_MODEL_LIGHT_GLSL ${RAC1_ENGINE_ROOT}/src/rac/scene/shaders/model_light.glsl)
# (and the bodies of its module look, read by the same scripts: the occlusion, the sun's rays, the point lights, the materials)
set(RAC1_LOOK_GLSL ${RAC1_ENGINE_ROOT}/src/rac/look/glsl.h ${RAC1_ENGINE_ROOT}/src/rac/look/light_glsl.h
    ${RAC1_ENGINE_ROOT}/src/rac/look/material_glsl.h ${RAC1_ENGINE_ROOT}/src/rac/look/water_glsl.h ${RAC1_ENGINE_ROOT}/src/rac/look/look_glsl.py)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${RAC1_MODEL_LIGHT_GLSL})
file(READ ${RAC1_MODEL_LIGHT_GLSL} _rac1_model_light)
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated_glsl/model_light_glsl.inc CONTENT "R\"GLSL(@_rac1_model_light@)GLSL\"\n" @ONLY)
if(RAC1_NET_LOBBY AND NOT TARGET rac::net)
    message(FATAL_ERROR "RAC1_NET_LOBBY needs an engine with the module net: -DRAC_ENGINE_DIR=<rac-engine checkout of branch net>")
endif()

# ---- the operating system's calls, behind one interface (Linux, macOS: POSIX; Windows: Win32): the engine's rac::platform
# (engine/src/rac/platform; the coroutine's hand-written switch with RAC_KNOB_COROUTINE 1). rac1_platform keeps the name for
# the targets that link it: src/ on their include path (src/platform/platform.h forwards to the engine's header by its place
# in the submodule) and the engine's library at the link only ($<LINK_ONLY:>), so the engine's include path never reaches
# the game's units (rac1_game, rac1_runtime and the others keep their flags). The GPU row's src/platform/gpu_select.h and the
# Windows manifest (src/platform/win32/) stay here. ----
add_library(rac1_platform INTERFACE)
target_include_directories(rac1_platform INTERFACE src)
target_link_libraries(rac1_platform INTERFACE $<LINK_ONLY:rac::platform>)

# ---- src/formats/ : the game's file formats (our own decoders) ----
# (rac1_io: files and bytes, the engine's header-only rac::io - src/io/byte_reader.h, mapped_file.h forward to it by its place
# in the submodule, as platform.h does - and RAC1's own src/io/asset_paths.*, compiled in rac1_runtime)
add_library(rac1_io INTERFACE)
target_include_directories(rac1_io INTERFACE src)
target_link_libraries(rac1_io INTERFACE rac1_platform $<LINK_ONLY:rac::io>)

add_library(rac1_formats STATIC
    src/formats/scene_wad.cpp
    src/formats/level_textures.cpp
    src/formats/level_mesh.cpp
    src/formats/ratchet_executable.cpp
    src/formats/iso_toc.cpp
    src/formats/level_gameplay.cpp
    src/formats/level_collision.cpp
    src/formats/level_core.cpp
    src/formats/moby_model.cpp
    src/formats/moby_mrp.cpp
    src/formats/world_mrp.cpp
    src/formats/tie_model.cpp
    src/formats/shrub_model.cpp
    src/formats/sky_model.cpp
    src/formats/vag.cpp
    src/formats/sound_bank.cpp
    src/formats/animation.cpp
    src/formats/vif_stream.cpp
    src/formats/tie_packet.cpp
    src/formats/wad_encode.cpp
    src/formats/host_meshes.cpp
    src/formats/level_cache.cpp
    src/formats/overlay_tables.cpp
    src/formats/save_r1s.cpp
)
target_link_libraries(rac1_formats PUBLIC rac1_io)
target_include_directories(rac1_formats PUBLIC src)
target_link_libraries(rac1_formats PUBLIC tinygltf_headers)

# ---- PS2 memory cards (raw card images with their ECC, product directories on the host, an emulator's folder cards): the
#      engine's rac::ps2_card, for src/setup/save_cli.cpp ----
target_link_libraries(rac1_formats PUBLIC rac::ps2_card)

# ---- the host's frame profiler (the debug menu's Profiler tab, RAC1_PROFILER_*; openly invented tooling): the engine's
# rac::profiler (engine/src/rac/profiler; R&C1's zones src/rac_game/profiler_zones.def). rac1_profiler keeps the name for the
# targets that link it: src/profiler/host_profiler.h forwards, and the engine's header reads the zones by <rac/profiler/...>,
# so these targets get the engine's src/ on their include path (their only new flag; src/profiler/perf_switch.h stays). ----
add_library(rac1_profiler INTERFACE)
target_include_directories(rac1_profiler INTERFACE src)
target_link_libraries(rac1_profiler INTERFACE rac1_platform rac::profiler glad glfw)

# ---- the host's job pool (the renderer's scene building spread over the cores; deterministic; openly invented tooling): the
# engine's rac::jobs (RAC_KNOB_JOBS_ONE_CALLER 1, RAC_KNOB_JOBS_PLACED 0); src/jobs/job_pool.h forwards ----
add_library(rac1_jobs INTERFACE)
target_include_directories(rac1_jobs INTERFACE src)
target_link_libraries(rac1_jobs INTERFACE rac1_profiler rac::jobs)

# ---- the Vulkan renderer's shaders (docs/vulkan.md): GLSL in tools/gen_vk_shaders.py, compiled to SPIR-V here, at build
# time, by glslc (shaderc, the Vulkan SDK) or glslangValidator, with Python (as the setup). RAC1_VULKAN: AUTO (a bare cmake)
# builds without the shaders when there is no compiler - the renderer then does not start and the game stays on OpenGL;
# REQUIRED (the setup passes it) stops at the configuration with the package to install. Nothing of it is kept in the
# repository. (macOS: the Metal renderer, its own shaders, tools/gen_metal_shaders.py; RAC1_VULKAN does not apply.)
set(RAC1_VULKAN AUTO CACHE STRING "the Vulkan renderer's shaders: AUTO (left out without glslc) or REQUIRED (no glslc: an error)")
set_property(CACHE RAC1_VULKAN PROPERTY STRINGS AUTO REQUIRED)
find_program(RAC1_GLSLC NAMES glslc glslangValidator DOC "the GLSL to SPIR-V compiler for the Vulkan renderer")
find_package(Python3 COMPONENTS Interpreter QUIET)
set(RAC1_VK_SHADERS_DIR ${CMAKE_BINARY_DIR}/generated_vk)
# (the fur's GLSL is in the engine's src/rac/fur/shells.h: the scripts read it from the engine being built)
set(_rac1_engine_root ${CMAKE_SOURCE_DIR}/engine)
if(RAC_ENGINE_DIR)
    set(_rac1_engine_root ${RAC_ENGINE_DIR})
endif()
set(RAC1_VK_SHADERS_CPP ${RAC1_VK_SHADERS_DIR}/vk_shaders.cpp)
if(Python3_Interpreter_FOUND)
    set(_rac1_vk_compiler "")
    if(APPLE)  # (the Metal renderer's: runtime/mtl/vk_on_metal.mm, no SPIR-V)
        set(_rac1_vk_compiler metal)
    elseif(RAC1_GLSLC)
        set(_rac1_vk_compiler ${RAC1_GLSLC})
    endif()
    # (the compiler chosen, in a stamp the shaders depend on: a build configured without glslc, then configured again
    # once it is installed, makes the shaders again - Make does not re-run a command only because its line changed)
    set(RAC1_VK_COMPILER_STAMP ${RAC1_VK_SHADERS_DIR}/compiler.txt)
    file(MAKE_DIRECTORY ${RAC1_VK_SHADERS_DIR})
    file(CONFIGURE OUTPUT ${RAC1_VK_COMPILER_STAMP} CONTENT "${_rac1_vk_compiler}\n")
    add_custom_command(
        OUTPUT ${RAC1_VK_SHADERS_CPP} ${RAC1_VK_SHADERS_DIR}/runtime/vk/vk_shaders.h
        COMMAND ${CMAKE_COMMAND} -E env RAC_ENGINE_DIR=${_rac1_engine_root} ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/gen_vk_shaders.py ${RAC1_VK_SHADERS_DIR} "${_rac1_vk_compiler}"
        DEPENDS ${CMAKE_SOURCE_DIR}/tools/gen_vk_shaders.py ${CMAKE_SOURCE_DIR}/src/game/render/mrp_materials_glsl.inc ${_rac1_engine_root}/src/rac/fur/shells.h ${CMAKE_SOURCE_DIR}/src/game/render/mrp_pixel_light_glsl.inc ${RAC1_MODEL_LIGHT_GLSL}
                ${RAC1_LOOK_GLSL}
                ${RAC1_VK_COMPILER_STAMP}
        COMMENT "Vulkan shaders (tools/gen_vk_shaders.py)"
        VERBATIM)
    if(NOT RAC1_GLSLC AND NOT APPLE)
        if(RAC1_VULKAN STREQUAL "REQUIRED")
            message(FATAL_ERROR "The Vulkan renderer's shaders need glslc (or glslangValidator), not found. Install it: "
                "Debian / Ubuntu: glslc (older releases: glslang-tools); Fedora: glslc; Arch: shaderc; openSUSE: shaderc; "
                "Windows (MSYS2 CLANG64): mingw-w64-clang-x86_64-shaderc. Then configure again "
                "(or -DRAC1_VULKAN=AUTO to build without them: OpenGL only).")
        endif()
        message(STATUS "Vulkan renderer: no glslc / glslangValidator found - built without its shaders (OpenGL only)")
    endif()
    add_custom_target(rac1_vk_shaders DEPENDS ${RAC1_VK_SHADERS_CPP})
else()
    message(FATAL_ERROR "the Vulkan renderer's shaders need Python 3 (tools/gen_vk_shaders.py)")
endif()

add_library(rac1_runtime STATIC
    runtime/kernel/ee_copy.cpp
    runtime/kernel/mods.cpp
    src/io/asset_paths.cpp  # (the run-time data's root: RAC1_ASSETS, assets.txt, assets/)
    runtime/kernel/bootstrap.cpp
    runtime/ee/game_thread.cpp
    runtime/gs/gs_blend.cpp
    runtime/gs/gs_draw.cpp
    runtime/gs/gs_renderer.cpp
    runtime/gs/static_geom_cache.cpp
    src/game/render/texture_decode.cpp
    runtime/iop/stash_iop.cpp
    ${RAC1_VK_SHADERS_CPP}
    # file I/O (hardware-adjacent, no game decisions)
    runtime/level/level_loader.cpp
)
target_include_directories(rac1_runtime PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src ${RAC1_VK_SHADERS_DIR})
# (rac::vk: the engine's Vulkan device context, runtime/vk/vk_context.h forwards; rac::verify: the behaviour trace's writer and
# the bridge guard's core, src/host/behav_trace.cpp and src/game/bridge/guard.cpp have RAC1's parts; their headers on the path)
target_link_libraries(rac1_runtime PUBLIC rac1_platform rac1_profiler rac1_jobs rac1_formats rac::vk rac::verify rac::ps2 glad glfw glm_headers OpenGL::GL volk imgui opengoal_989snd)
# (rac::content, rac::mods: the mods' file lookup and the choices, runtime/kernel/mods.cpp; link only, rac1_runtime's flags unchanged)
target_link_libraries(rac1_runtime PRIVATE $<LINK_ONLY:rac::content> $<LINK_ONLY:rac::mods>)
# (what the mods borrow from the player's other games: a library of its own, so that rac1_runtime's flags stay unchanged)
add_library(rac1_mods_borrow STATIC runtime/kernel/mods_borrow.cpp)
target_link_libraries(rac1_mods_borrow PRIVATE rac::borrow tinygltf_headers)
target_link_libraries(rac1_runtime PRIVATE rac1_mods_borrow)
# (the engine's PS2 runtime calls back into the game's: the mods' files, the assets' paths, the bridge guard. Said here, a
#  program that links little else, as ee_frame_journal_test, gets both libraries in an order that resolves)
target_link_libraries(rac_ps2 INTERFACE $<LINK_ONLY:rac1_runtime>)

# ---- the Metal renderer (macOS; docs/metal.md): its shaders are MSL made from the Vulkan renderer's GLSL at build time by
# tools/gen_metal_shaders.py (glslc, then SPIRV-Cross: brew install shaderc spirv-cross), embedded as text and compiled
# when the game starts (no offline Metal compiler needed). Nothing of it is kept in the repository. Vulkan itself is not
# used on macOS.
if(APPLE)
    find_program(RAC1_SPIRV_CROSS NAMES spirv-cross DOC "the SPIR-V to MSL translator for the Metal renderer")
    find_program(RAC1_GLSLC_ONLY NAMES glslc DOC "glslc (shaderc) for the Metal renderer's shaders")
    if(NOT RAC1_GLSLC_ONLY OR NOT RAC1_SPIRV_CROSS)
        message(FATAL_ERROR "the Metal renderer's shaders need glslc and spirv-cross: brew install shaderc spirv-cross")
    endif()
    set(RAC1_MTL_SHADERS_DIR ${CMAKE_BINARY_DIR}/generated_mtl)
    set(RAC1_MTL_SHADERS_INC ${RAC1_MTL_SHADERS_DIR}/mtl_shader_sources.inc)
    add_custom_command(
        OUTPUT ${RAC1_MTL_SHADERS_INC} ${RAC1_MTL_SHADERS_DIR}/mtl_shader_table.inc
        COMMAND ${CMAKE_COMMAND} -E env RAC_ENGINE_DIR=${_rac1_engine_root} ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/gen_metal_shaders.py ${RAC1_MTL_SHADERS_DIR} ${RAC1_GLSLC_ONLY} ${RAC1_SPIRV_CROSS}
        DEPENDS ${CMAKE_SOURCE_DIR}/tools/gen_metal_shaders.py ${CMAKE_SOURCE_DIR}/tools/gen_vk_shaders.py
                ${CMAKE_SOURCE_DIR}/src/game/render/mrp_materials_glsl.inc ${_rac1_engine_root}/src/rac/fur/shells.h ${CMAKE_SOURCE_DIR}/src/game/render/mrp_pixel_light_glsl.inc ${RAC1_MODEL_LIGHT_GLSL} ${RAC1_LOOK_GLSL}
        COMMENT "Metal shaders (tools/gen_metal_shaders.py)"
        VERBATIM)
    # (on macOS the Vulkan renderer's code runs on Metal: runtime/mtl/vk_on_metal.mm, compiled in the engine's rac_vk in place
    # of its vk_context.cpp (RAC_GAME_VK_APPLE_SOURCES above), with what it reads: RAC1's headers, the generated shaders' arrays
    # and the Metal shaders' tables)
    target_sources(rac1_runtime PRIVATE runtime/mtl/mtl_context.mm ${RAC1_MTL_SHADERS_INC}
        ${RAC1_MTL_SHADERS_DIR}/mtl_shader_table.inc)
    set_source_files_properties(runtime/mtl/mtl_context.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    set_source_files_properties(${CMAKE_SOURCE_DIR}/runtime/mtl/vk_on_metal.mm TARGET_DIRECTORY rac_vk PROPERTIES
        COMPILE_OPTIONS "-fobjc-arc")
    target_include_directories(rac_vk PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src ${RAC1_VK_SHADERS_DIR} ${RAC1_MTL_SHADERS_DIR})
    target_compile_definitions(rac_vk PRIVATE RAC1_HAVE_METAL=1)
    target_link_libraries(rac_vk PRIVATE "-framework Metal" "-framework QuartzCore" "-framework Cocoa")
    add_custom_target(rac1_mtl_shaders DEPENDS ${RAC1_MTL_SHADERS_INC} ${RAC1_MTL_SHADERS_DIR}/mtl_shader_table.inc)
    add_dependencies(rac_vk rac1_vk_shaders rac1_mtl_shaders)
    target_include_directories(rac1_runtime PUBLIC ${RAC1_MTL_SHADERS_DIR})
    target_compile_definitions(rac1_runtime PUBLIC RAC1_HAVE_METAL=1)
    target_link_libraries(rac1_runtime PUBLIC "-framework Metal" "-framework QuartzCore" "-framework Cocoa")
endif()

# ---- the Direct3D 12 renderer's shaders (Windows; the engine's docs/d3d12.md; RAC1_D3D12 above): made from the Vulkan renderer's
# GLSL when the game is built, by tools/gen_d3d12_shaders.py with the engine's tools/d3d12/gen_shaders.py (glslc, SPIRV-Cross, then
# DXC: Microsoft's DirectXShaderCompiler, which tools/windows/toolchain.ps1 puts in .toolchain/dxc/) ----
if(RAC_KNOB_VK_D3D12)
    set(_rac1_d3d12_required "")
    if(RAC1_D3D12 STREQUAL "REQUIRED")
        set(_rac1_d3d12_required REQUIRED)
    endif()
    rac_vk_d3d12_shaders(rac1_runtime SCRIPT ${CMAKE_SOURCE_DIR}/tools/gen_d3d12_shaders.py
        DEPENDS ${CMAKE_SOURCE_DIR}/tools/gen_vk_shaders.py ${CMAKE_SOURCE_DIR}/tools/gen_metal_shaders.py
                ${CMAKE_SOURCE_DIR}/src/game/render/mrp_materials_glsl.inc ${_rac1_engine_root}/src/rac/fur/shells.h ${CMAKE_SOURCE_DIR}/src/game/render/mrp_pixel_light_glsl.inc ${RAC1_MODEL_LIGHT_GLSL} ${RAC1_LOOK_GLSL}
        DXC_HINTS ${CMAKE_SOURCE_DIR}/.toolchain/dxc/bin/x64
        ${_rac1_d3d12_required})
    target_compile_definitions(rac1_runtime PUBLIC RAC1_HAVE_D3D12=1)
    target_sources(imgui PRIVATE ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp)
    target_link_libraries(imgui PUBLIC d3d12 dxgi d3dcompiler)  # (ImGui's DX12 backend compiles its two shaders with d3dcompiler_47, part of Windows)
endif()

# Without the generated sources (they are made from the player's disc by ./setup.sh): everything that does
# not need them is compiled, the game's hand-written code included, and nothing is linked. For a CI build
# that has no disc (.github/workflows/build.yml); the game cannot run from such a build.
option(RAC1_NO_GENERATED "Compile without the generated sources (no disc): libraries only, no executable" OFF)

# ---- src/game/ : the game's code, ported (`// orig: 0xADDR`) ----
# ---- the level for the engine's native world renderer (RAC1_NATIVE_WORLD_PC above; RAC1_NATIVE_WORLD=check, off unless asked). A library
# of its own: the engine's include path and flags reach this file only. The engine's shaders as SPIR-V words (glslc alone writes them so) ----
if(RAC1_NATIVE_WORLD_PC)
    get_filename_component(_rac1_glslc_name "${RAC1_GLSLC}" NAME_WE)
    if(NOT RAC1_GLSLC OR NOT _rac1_glslc_name STREQUAL "glslc")
        message(FATAL_ERROR "RAC1_NATIVE_WORLD_PC takes glslc")
    endif()
    set(_rac1_nw_engine ${CMAKE_CURRENT_SOURCE_DIR}/engine)
    if(RAC_ENGINE_DIR)
        set(_rac1_nw_engine ${RAC_ENGINE_DIR})
    endif()
    set(_rac1_nw_dir ${CMAKE_BINARY_DIR}/generated_native)
    file(MAKE_DIRECTORY ${_rac1_nw_dir}/native_world)
    set(_rac1_nw_incs "")
    function(rac1_native_shader out source)  # (ARGN: the variant's define)
        set(_defs "")
        foreach(_d IN LISTS ARGN)
            list(APPEND _defs -D${_d})
        endforeach()
        set(_src ${_rac1_nw_engine}/src/rac/scene/shaders/${source})
        set(_out ${_rac1_nw_dir}/native_world/${out}.inc)
        add_custom_command(OUTPUT ${_out} COMMAND ${RAC1_GLSLC} --target-env=vulkan1.2 -O -mfmt=num ${_defs} ${_src} -o ${_out}
                           DEPENDS ${_src} ${_rac1_nw_engine}/src/rac/scene/shaders/light.glsl ${_rac1_nw_engine}/src/rac/scene/shaders/sun.glsl ${_rac1_nw_engine}/src/rac/scene/shaders/points.glsl ${_rac1_nw_engine}/src/rac/scene/shaders/material.glsl COMMENT "Native world shader ${out}" VERBATIM)
        set(_rac1_nw_incs ${_rac1_nw_incs} ${_out} PARENT_SCOPE)
    endfunction()
    rac1_native_shader(world.vert world.vert)
    rac1_native_shader(world.frag world.frag)
    rac1_native_shader(world_cutout.frag world.frag CUTOUT)
    rac1_native_shader(world_fringe.frag world.frag FRINGE)
    rac1_native_shader(terrain.vert world.vert TERRAIN)
    rac1_native_shader(stand_in.vert world.vert STAND_IN)
    rac1_native_shader(object.vert object.vert)
    rac1_native_shader(cut_world.vert world.vert CUT)
    rac1_native_shader(cut_terrain.vert world.vert CUT TERRAIN)
    rac1_native_shader(cut_stand_in.vert world.vert CUT STAND_IN)
    rac1_native_shader(cut_object.vert object.vert CUT)
    rac1_native_shader(lit_world.vert world.vert LIT)
    rac1_native_shader(lit_terrain.vert world.vert LIT TERRAIN)
    rac1_native_shader(lit_stand_in.vert world.vert LIT STAND_IN)
    rac1_native_shader(lit_world.frag world.frag LIT)
    rac1_native_shader(lit_cutout.frag world.frag LIT CUTOUT)
    rac1_native_shader(lit_fringe.frag world.frag LIT FRINGE)
    rac1_native_shader(lit_object.vert object.vert LIT)
    rac1_native_shader(lit_object.frag world.frag LIT OBJECT)
    rac1_native_shader(lit_object_cutout.frag world.frag LIT OBJECT CUTOUT)
    rac1_native_shader(lit_object_fringe.frag world.frag LIT OBJECT FRINGE)
    rac1_native_shader(cast_terrain.vert world.vert TERRAIN CAST)
    rac1_native_shader(cast.frag cast.frag)
    rac1_native_shader(cast_cutout.frag cast.frag CUTOUT)
    rac1_native_shader(shadow.vert shadow.vert)
    rac1_native_shader(shadow_cover.vert shadow.vert COVER)
    rac1_native_shader(shadow.frag shadow.frag)
    rac1_native_shader(sky.vert sky.vert)
    rac1_native_shader(sky_sprite.vert sky.vert SPRITE)
    rac1_native_shader(sky.frag sky.frag)
    rac1_native_shader(sky_sprite.frag sky.frag SPRITE)
    rac1_native_shader(effect.vert effect.vert)
    rac1_native_shader(effect.frag effect.frag)
    rac1_native_shader(surface.vert surface.vert)
    rac1_native_shader(surface.frag surface.frag)
    rac1_native_shader(ui.vert ui.vert)
    rac1_native_shader(ui.frag ui.frag)
    add_library(rac1_native_world STATIC src/native/world_adapter.cpp src/native/sky_reader.cpp src/native/effect_reader.cpp ${_rac1_nw_incs})
    target_include_directories(rac1_native_world PRIVATE ${_rac1_nw_dir})
    target_link_libraries(rac1_native_world PRIVATE rac::scene rac::vk rac1_game)
endif()

include(cmake/UIAssets.cmake)

# Check embedded font geometry without a window or disc.
add_executable(rac1-font-test EXCLUDE_FROM_ALL tests/host/font_test.cpp src/ui/atlas.cpp)
target_include_directories(rac1-font-test PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src ${CMAKE_BINARY_DIR})
target_link_libraries(rac1-font-test PRIVATE imgui rac::ps2)

add_subdirectory(src/game)

# ---- src/_devtools/ : the debug menu (host code, behind --debug-tools) ----
option(RAC1_DEVTOOLS "Compile src/_devtools/ (the debug menu)" ON)
# ---- src/game/net/ : the players and the play over the network (opt-in, with the debug tools for now: multiplayer-menus.md U3) ----
if(RAC1_DEVTOOLS)
    add_subdirectory(src/game/net)
endif()
add_subdirectory(src/_devtools)

# ---- tests/oracle/ : the oracle, the ports proved against the original code (developers only: docs/oracle.md) ----
# Off by default: ./setup.sh never builds it. It needs the generated sources (the NTSC-U disc's) and, for most of its
# batches, RAM dumps recorded by the developer (assets/dumps/oracle/, never committed).
option(RAC1_ORACLE "Build the oracle (tests/oracle: build/tests/ovl_oracle, docs/oracle.md)" OFF)
if(RAC1_ORACLE)
    if(RAC1_NO_GENERATED)
        message(FATAL_ERROR "RAC1_ORACLE needs the generated sources (RAC1_NO_GENERATED is ON)")
    endif()
    add_subdirectory(tests/oracle)
endif()

# ---- tests/unit/ : host unit tests of the project's own file formats (no disc, no generated code, well under a second) ----
# Built with the developer's tests (on when the oracle is, RAC1_ORACLE); ./setup.sh never builds them. Run: ctest, or
# ./build/tests/level_cache_test [a folder for its temporary files], ./build/tests/save_r1s_test [--tmp <folder>] [<card
# folder>...] (the save folders' saves round-tripped too: give copies).
option(RAC1_UNIT_TESTS "Build the host unit tests (tests/unit: build/tests/level_cache_test, save_r1s_test)" ${RAC1_ORACLE})
if(RAC1_UNIT_TESTS)
    enable_testing()
    add_executable(options_layout_test tests/unit/options_layout_test.cpp)
    target_include_directories(options_layout_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
    add_test(NAME options_layout_test COMMAND options_layout_test)
    add_executable(start_folder_test tests/unit/start_folder_test.cpp src/host/start_folder.cpp src/io/asset_paths.cpp)
    target_include_directories(start_folder_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(start_folder_test PRIVATE rac::platform)
    set_target_properties(start_folder_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
    add_test(NAME start_folder_test COMMAND start_folder_test ${CMAKE_BINARY_DIR}/tests/start_folder)
    add_executable(quick_tap_test tests/unit/quick_tap_test.cpp)
    target_include_directories(quick_tap_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
    add_test(NAME quick_tap_test COMMAND quick_tap_test)
    add_executable(graphics_presets_test tests/unit/graphics_presets_test.cpp)
    target_include_directories(graphics_presets_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
    add_test(NAME graphics_presets_test COMMAND graphics_presets_test)
    add_executable(level_cache_test tests/unit/level_cache_test.cpp)
    target_link_libraries(level_cache_test PRIVATE rac1_formats)
    set_target_properties(level_cache_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
    add_test(NAME level_cache_test COMMAND level_cache_test)
    add_executable(texture_mods_test tests/unit/texture_mods_test.cpp src/game/render/texture_mods.cpp)
    target_include_directories(texture_mods_test PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(texture_mods_test PRIVATE rac::platform tinygltf_headers)
    set_target_properties(texture_mods_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
    add_test(NAME texture_mods_test COMMAND texture_mods_test)
    # (what a mod borrows from another game: made-up discs, the engine's tests/games/made_disc.h)
    add_executable(mods_borrow_test tests/unit/mods_borrow_test.cpp src/game/render/texture_mods.cpp runtime/kernel/mods.cpp src/io/asset_paths.cpp)
    target_include_directories(mods_borrow_test PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src ${RAC1_ENGINE_ROOT})
    target_link_libraries(mods_borrow_test PRIVATE rac1_mods_borrow rac::content rac::mods rac::platform tinygltf_headers)
    set_target_properties(mods_borrow_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
    foreach(case there missing wrong)
        add_test(NAME mods_borrow_test_${case} COMMAND mods_borrow_test ${CMAKE_BINARY_DIR}/tests/mods_borrow ${case})
    endforeach()
    add_executable(save_r1s_test tests/unit/save_r1s_test.cpp)
    target_link_libraries(save_r1s_test PRIVATE rac1_formats)
    set_target_properties(save_r1s_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
    add_test(NAME save_r1s_test COMMAND save_r1s_test)
endif()

# ---- tests/unit/ee_frame_journal_test.cpp : the EE memory journal's frame layer (runtime/kernel/ee_journal.h, the rollback
#      probe's: docs/rollback-state.md section 2), with the host unit tests (RAC1_UNIT_TESTS) ----
if(RAC1_UNIT_TESTS)
    add_executable(ee_frame_journal_test tests/unit/ee_frame_journal_test.cpp)
    target_link_libraries(ee_frame_journal_test PRIVATE rac1_runtime)
    set_target_properties(ee_frame_journal_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
    add_test(NAME ee_frame_journal_test COMMAND ee_frame_journal_test)
endif()

# ---- tests/rumble/ : the DualSense output report's layout and CRC (host code only, no pad: not built by default) ----
#   cmake --build build --target dualsense_test && ./build/dualsense_test
#   (the report's code is the engine's rac::pad: src/host/dualsense.h forwards to it)
add_executable(dualsense_test EXCLUDE_FROM_ALL tests/rumble/dualsense_test.cpp)
target_include_directories(dualsense_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(dualsense_test PRIVATE rac::pad)

# ---- tests/unit/save_cli_test.cpp : the save converter's command line (src/setup/save_cli.cpp, built in: it needs
#      the formats only, no game), with the host unit tests (RAC1_UNIT_TESTS) ----
#   ./build/tests/save_cli_test [--tmp <folder>] [--host <a copy of the card folder>] [--image <a copy of a card image>]
if(RAC1_UNIT_TESTS)
    add_executable(save_cli_test tests/unit/save_cli_test.cpp src/setup/save_cli.cpp)
    target_link_libraries(save_cli_test PRIVATE rac1_formats)
    set_target_properties(save_cli_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
    add_test(NAME save_cli_test COMMAND save_cli_test)
endif()

# ---- tests/unit/save_system_test.cpp : the save system's files (src/game/save/save_system.cpp, built in: it needs the
#      formats only, no game), with the host unit tests (RAC1_UNIT_TESTS) ----
#   ./build/tests/save_system_test [--tmp <folder>] [--card <a copy of the card folder's game directory>]
if(RAC1_UNIT_TESTS)
    add_executable(libmc_test tests/unit/libmc_test.cpp src/game/lib/libmc.cpp)
    target_include_directories(libmc_test PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(libmc_test PRIVATE rac::ps2 rac::verify rac::platform)
    add_test(NAME libmc_test COMMAND libmc_test)
    add_executable(save_system_test tests/unit/save_system_test.cpp src/game/save/save_system.cpp)
    target_include_directories(save_system_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(save_system_test PRIVATE rac1_formats)
    set_target_properties(save_system_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
    add_test(NAME save_system_test COMMAND save_system_test)
    if(RAC1_NET_LOBBY AND TARGET rac::net)
        add_executable(membership_test tests/net/membership.cpp)
        target_include_directories(membership_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
        target_link_libraries(membership_test PRIVATE rac::net)
        add_test(NAME membership_test COMMAND membership_test)
        add_executable(duel_test tests/net/duel.cpp)
        target_include_directories(duel_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
        target_link_libraries(duel_test PRIVATE rac::net)
        add_test(NAME duel_test COMMAND duel_test)
    endif()
endif()

# ---- tests/host/ : the Controls page's rebinding (host code only, no window: not built by default) ----
#   cmake --build build --target remapper_test && ./build/remapper_test
add_executable(remapper_test EXCLUDE_FROM_ALL tests/host/remapper_test.cpp)
target_include_directories(remapper_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(remapper_test PRIVATE rac::input glfw)

# ---- tests/gpu/ : the GPU row's short names on real-world device strings (header only: not built by default) ----
#   cmake --build build --target gpu_name_test && ./build/gpu_name_test
add_executable(gpu_name_test EXCLUDE_FROM_ALL tests/gpu/gpu_name_test.cpp)
target_include_directories(gpu_name_test PRIVATE ${CMAKE_SOURCE_DIR}/src)

# ---- tests/neon/ : the scalar-equivalence test for the VU fast paths' NEON twins (tests/neon/vu_neon_equiv.cpp) ----
# Off by default: ./setup.sh never builds it. It needs no generated sources and no disc: the one test that proves
# the NEON port of the VU SIMD helpers bit-identical to the scalar rules, on x86 (the SSE path) and on AArch64.
option(RAC1_NEON_TEST "Build the NEON equivalence test (tests/neon: build/vu_neon_equiv)" OFF)
if(RAC1_NEON_TEST)
    enable_testing()
    add_executable(vu_neon_equiv tests/neon/vu_neon_equiv.cpp)
    # (tests/neon/stub first: its rac/ps2/vu_native.h in the engine's place; rac::ps2: its headers' folder and definitions)
    target_include_directories(vu_neon_equiv BEFORE PRIVATE ${CMAKE_SOURCE_DIR}/tests/neon/stub ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(vu_neon_equiv PRIVATE rac::ps2)
    if(NOT MSVC)
        target_compile_options(vu_neon_equiv PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME vu_neon_equiv COMMAND vu_neon_equiv)
endif()

# ---- tests/fp/ : the float helpers' raw forms against their rule-by-rule forms (tests/fp/fp_raw_equiv.cpp) ----
# Off by default: ./setup.sh never builds it. It needs no generated sources and no disc: the EE FPU's and the VU0 macro ops'
# raw forms (RAC1_PERF_FPU_RAW, RAC1_PERF_VU0_RAW: runtime/ee/ps2_fpu.h) compared bit for bit with the forms they replace, on
# random and edge operands, in the game's float mode.
option(RAC1_FP_TEST "Build the float helpers' equivalence test (tests/fp: build/fp_raw_equiv)" OFF)
if(RAC1_FP_TEST)
    enable_testing()
    add_executable(fp_raw_equiv tests/fp/fp_raw_equiv.cpp)
    target_include_directories(fp_raw_equiv PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(fp_raw_equiv PRIVATE rac::ps2)
    add_test(NAME fp_raw_equiv COMMAND fp_raw_equiv 0.1)
endif()

# ---- bundled-mods/ : the mods the game ships (tools/bundled_mods.py) ----
# ctest: every bundled mod complete, its shared files there, and not older than the scripts that export it. Needs Python only.
find_program(RAC1_TEST_PYTHON NAMES python3 python)
if(RAC1_TEST_PYTHON)
    enable_testing()
    add_test(NAME bundled_mods COMMAND ${RAC1_TEST_PYTHON} ${CMAKE_SOURCE_DIR}/tools/bundled_mods.py --check)
    # tools/setup.py's own tests (tests/setup/): no disc, no network
    file(GLOB RAC1_SETUP_TESTS RELATIVE ${CMAKE_SOURCE_DIR}/tests/setup ${CMAKE_SOURCE_DIR}/tests/setup/test_*.py)
    foreach(test IN LISTS RAC1_SETUP_TESTS)
        get_filename_component(name ${test} NAME_WE)
        add_test(NAME setup_${name} COMMAND ${RAC1_TEST_PYTHON} ${CMAKE_SOURCE_DIR}/tests/setup/${test})
    endforeach()
endif()

# ---- src/setup/ : setup & asset extraction ----
add_library(rac1_setup STATIC
    src/setup/kick_trace.cpp
    src/setup/world_trace.cpp
    src/setup/mrp_export.cpp
    src/setup/scene_export.cpp
    src/setup/iso_extract.cpp
    src/setup/setup_manager.cpp
    src/setup/level_compose.cpp
    src/setup/level_music.cpp
    src/setup/level_pictures.cpp
    src/setup/mod_plugins.cpp
    src/setup/mod_cookers.cpp
    src/setup/save_cli.cpp
)
target_include_directories(rac1_setup PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rac1_setup PUBLIC rac1_formats rac1_game rac1_runtime)
target_link_libraries(rac1_setup PRIVATE stb_vorbis)
target_link_libraries(rac1_setup PRIVATE $<LINK_ONLY:rac::content>)  # (M4: the cookers, src/setup/mod_cookers.cpp)  # a level mod's .ogg music and sounds (level_music.cpp)
# the mods' plugins (src/setup/mod_plugins.cpp) are built with the tools the game was built with
target_compile_definitions(rac1_setup PRIVATE RAC1_PLUGIN_CMAKE="${CMAKE_COMMAND}" RAC1_PLUGIN_GENERATOR="${CMAKE_GENERATOR}"
                                              RAC1_PLUGIN_CC="${CMAKE_C_COMPILER}" RAC1_PLUGIN_CXX="${CMAKE_CXX_COMPILER}"
                                              RAC1_PLUGIN_MAKE="${CMAKE_MAKE_PROGRAM}")

# ---- the game: one executable ----
set(RAC1_HOST_SOURCES
    src/host/orig_main.cpp
    src/host/audio_out.cpp
    src/host/sample_prof.cpp
    src/host/host_language.cpp
    src/host/sim_script.cpp
    src/host/edit_mode.cpp
    src/host/sim_autopilot.cpp
    src/host/update_check.cpp
    src/host/progress.cpp
    src/host/behav_trace.cpp
    src/host/sim_state.cpp
    src/host/host_window.cpp
    src/host/start_folder.cpp
    src/host/host_gpu_watch.cpp
)
if(WIN32)
    list(APPEND RAC1_HOST_SOURCES src/host/host_priority_win32.cpp src/host/gpu_preference_win32.cpp
         src/platform/win32/rac1-native.rc)
else()
    list(APPEND RAC1_HOST_SOURCES src/host/host_priority_posix.cpp)
endif()
if(RAC1_NO_GENERATED)
    # (no generated code: the host's files compiled, nothing linked)
    add_library(rac1-native OBJECT ${RAC1_HOST_SOURCES})
else()
    add_executable(rac1-native ${RAC1_HOST_SOURCES})
endif()
target_link_libraries(rac1-native PRIVATE rac1_runtime rac1_game rac1_setup miniaudio_headers)
target_link_libraries(rac1-native PRIVATE $<LINK_ONLY:rac::edit>)  # (E1: the edit mode's link, src/host/edit_mode.cpp; the engine's docs/editor.md)
target_link_libraries(rac1-native PRIVATE rac::ui)  # (the engine's: the mouse in the menus, src/host/menu_pointer.h)
if(TARGET rac1_native_world)  # (RAC1_NATIVE_WORLD_PC)
    target_link_libraries(rac1-native PRIVATE $<LINK_ONLY:rac1_native_world>)
endif()
target_link_libraries(rac1-native PRIVATE rac::pad)  # (the engine's: the gamepad's rumble and a DualSense's report; src/host/rumble.h, dualsense.h forward)
target_link_libraries(rac1-native PRIVATE rac::input)  # (the engine's: keyboard, mouse and gamepads to the pad's packet; src/host/host_input.h forwards)
target_link_libraries(rac1-native PRIVATE rac::progress)  # (src/host/progress.cpp)
target_link_libraries(rac1-native PRIVATE rac::platform)  # (the engine's: the operating system; src/platform/platform.h forwards)
target_link_libraries(rac1-native PRIVATE rac::crash)  # (the engine's: a crash's report and message; src/host/host_window.cpp)
target_link_libraries(rac1-native PRIVATE rac::audio)  # (the engine's: the high-precision mix's limiter; src/host/audio_limiter.h forwards)
target_link_libraries(rac1-native PRIVATE rac::safe_start)  # (the engine's: the question at the start after a crash)
foreach(t rac1_runtime rac1_game rac1_mp rac1_devtools rac1-native)  # (their sources include the shaders' header, made at build time)
    if(TARGET ${t})
        add_dependencies(${t} rac1_vk_shaders)
    endif()
endforeach()
# the installed version (the release's, and the git commit and branch of a clone), remade at each build:
# rac1_version.h, rewritten only when it changes (cmake/version.cmake). With it, the Python the build was configured
# with: the update check's helper (tools/update_check.py) is run with it when the environment names none (on Windows,
# the setup's own Python is not in PATH when the game is started by hand)
find_package(Git QUIET)
find_package(Python3 COMPONENTS Interpreter QUIET)
set(RAC1_VERSION_H "${CMAKE_BINARY_DIR}/version/rac1_version.h")
add_custom_target(rac1_version
    COMMAND "${CMAKE_COMMAND}" "-DVERSION=${PROJECT_VERSION}" "-DSRC=${CMAKE_SOURCE_DIR}" "-DGIT=${GIT_EXECUTABLE}"
            "-DPYTHON=${Python3_EXECUTABLE}" "-DOUT=${RAC1_VERSION_H}" -P "${CMAKE_SOURCE_DIR}/cmake/version.cmake"
    BYPRODUCTS "${RAC1_VERSION_H}"
    VERBATIM)
add_dependencies(rac1-native rac1_version)
if(TARGET rac1_mp AND RAC1_NET_LOBBY)
    add_dependencies(rac1_mp rac1_version)
    target_include_directories(rac1_mp PRIVATE "${CMAKE_BINARY_DIR}/version")
endif()
target_include_directories(rac1-native PRIVATE "${CMAKE_BINARY_DIR}/version")
if(RAC1_DEVTOOLS)
    target_link_libraries(rac1-native PRIVATE rac1_devtools)
    target_compile_definitions(rac1-native PRIVATE RAC1_DEVTOOLS=1)
    if(RAC1_NET_LOBBY)  # (testing: the game frames' lockstep hook in orig_main.cpp, src/game/net/net_play.h)
        target_compile_definitions(rac1-native PRIVATE RAC1_NET_LOBBY=1)
    endif()
endif()
if(WIN32 AND NOT RAC1_NO_GENERATED)
    # a main thread's stack of 64 MB reserved (Linux gives 8 MB or more, Windows 1 MB): the game's code
    # also runs on it, outside the coroutine
    target_link_options(rac1-native PRIVATE -Wl,--stack,67108864)
    # the C++ runtime linked in (no MinGW DLLs beside the program); with FFmpeg, whose static libraries need
    # more than pkg-config lists, everything stays a DLL, and the DLLs it uses are copied beside the program
    # (a cross build with RAC1_WIN_PREFIX links its own static FFmpeg, the MPEG-2 decoder alone: nothing more is needed)
    if(NOT RAC1_AVCODEC_FOUND OR (CMAKE_CROSSCOMPILING AND RAC1_WIN_PREFIX))
        target_link_options(rac1-native PRIVATE -static)
    else()
        get_filename_component(RAC1_COMPILER_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
        add_custom_command(TARGET rac1-native POST_BUILD
            COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:rac1-native>" "-DSEARCH_DIR=${RAC1_COMPILER_BIN}"
                    "-DOBJDUMP=${CMAKE_OBJDUMP}" -P "${CMAKE_SOURCE_DIR}/cmake/copy_runtime_dlls.cmake"
            VERBATIM)
    endif()
    # the same copy and check on its own, every time it is asked for (tools/setup.py, after the build): a POST_BUILD step
    # that failed after the link (a DLL held by an antivirus) leaves a program the next build takes as up to date, and
    # that closes at its start without its DLLs (#251). A static program: only the check.
    if(CMAKE_OBJDUMP)
        add_custom_target(rac1-runtime-dlls
            COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:rac1-native>" "-DSEARCH_DIR=${RAC1_COMPILER_BIN}"
                    "-DOBJDUMP=${CMAKE_OBJDUMP}" -P "${CMAKE_SOURCE_DIR}/cmake/copy_runtime_dlls.cmake"
            VERBATIM)
        add_dependencies(rac1-runtime-dlls rac1-native)
    endif()
endif()

