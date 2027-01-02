# The game on the Wii U, without graphics (RAC1_NO_GRAPHICS): the same sources as the PC build (their lists read from
# the project's own CMakeLists), devkitPPC + wut, a .rpx. Configure with devkitPro's wrapper:
#
#   /opt/devkitpro/portlibs/wiiu/bin/powerpc-eabi-cmake -S ports/wiiu/game -B build-wiiu
#   cmake --build build-wiiu -j 3
#
# The engine (engine/, rac-engine) is added below with RAC1's description, as the PC build adds it.
# It needs a PC build first (RAC1_PC_BUILD, default build/): the dependencies CMake downloaded there, the Vulkan shaders' and the
# version's generated files. Nothing of the game is in the .rpx's sources, and none of its code is made from the player's disc.
cmake_minimum_required(VERSION 3.20)
project(rac1_wiiu C CXX ASM)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
get_filename_component(ROOT ${ROOT} ABSOLUTE)
set(RAC1_PC_BUILD ${ROOT}/build CACHE PATH "The PC build (its downloaded dependencies and generated files)")
set(DEPS ${RAC1_PC_BUILD}/_deps)

# A target's sources as a project CMakeLists lists them (add_library(<name> STATIC ...))
function(rac1_sources_of file target out)
    file(READ ${file} text)
    string(REGEX REPLACE "#[^\n]*" "" text "${text}")
    string(REGEX MATCH "add_library\\(${target} STATIC([^)]*)\\)" m "${text}")
    string(REGEX REPLACE "[ \t\r\n]+" ";" list "${CMAKE_MATCH_1}")
    set(r "")
    get_filename_component(dir ${file} DIRECTORY)
    foreach(s IN LISTS list)
        if(s STREQUAL "" OR s MATCHES "^\\$")
            continue()
        endif()
        list(APPEND r ${dir}/${s})
    endforeach()
    set(${out} ${r} PARENT_SCOPE)
endfunction()

rac1_sources_of(${ROOT}/CMakeLists.txt rac1_runtime RUNTIME_SRC)
list(APPEND RUNTIME_SRC ${ROOT}/runtime/kernel/mods_borrow.cpp)  # (rac1_mods_borrow, a library of its own on the PC)
rac1_sources_of(${ROOT}/CMakeLists.txt rac1_formats FORMATS_SRC)
rac1_sources_of(${ROOT}/CMakeLists.txt rac1_setup SETUP_SRC)
rac1_sources_of(${ROOT}/src/game/CMakeLists.txt rac1_game GAME_SRC)
list(FILTER GAME_SRC EXCLUDE REGEX "/moby_draw_hand\\.cpp$")  # (main's faster moby draw loop: the Wii U has its own, moby_draw.cpp's fast loop)
# The VU1's programs (the world's tfrag / tie / shrub, the mobys'): VU1 draws, and without graphics its programs never run (they run from
# the frame's display chain, never from the game's update). Left out, they also keep the code under the 32 MB a PowerPC bl reaches (see the
# link options below); wiiu_stubs.cpp registers none.
list(FILTER GAME_SRC EXCLUDE REGEX "/world_vu1_(tfrag|tie|shrub)\\.cpp$|/moby_vu1\\.cpp$")
# The console's own form of a few files of the game (ports/wiiu/over/, by their paths under src/): the same results as the shared ones, from
# before those moved onto the engine's templates, by paired singles. Each takes the place of the game's file of that name
set(RAC1_WIIU_OVER ${ROOT}/ports/wiiu/over)
file(GLOB_RECURSE _rac1_over RELATIVE ${RAC1_WIIU_OVER} CONFIGURE_DEPENDS ${RAC1_WIIU_OVER}/*.cpp)
foreach(f IN LISTS _rac1_over)
    list(FIND GAME_SRC ${ROOT}/src/${f} _at)
    if(_at EQUAL -1)
        message(FATAL_ERROR "ports/wiiu/over/${f}: the game's own list has no src/${f}")
    endif()
    list(REMOVE_AT GAME_SRC ${_at})
    list(INSERT GAME_SRC ${_at} ${RAC1_WIIU_OVER}/${f})
endforeach()
file(GLOB SND989_SRC ${ROOT}/third_party/989snd/game/sound/989snd/*.cpp ${ROOT}/third_party/989snd/game/sound/common/*.cpp)

set(HOST_SRC
    ${ROOT}/src/host/orig_main.cpp
    ${ROOT}/src/host/sample_prof.cpp
    ${ROOT}/src/host/host_language.cpp
    ${ROOT}/src/host/sim_script.cpp
    ${ROOT}/src/host/sim_state.cpp
    ${ROOT}/src/host/edit_mode.cpp
    ${ROOT}/src/game/net/players.cpp
    ${ROOT}/src/formats/mrp_asset_check.cpp     # (the Wii U's only: the MRP packs' check, and Novalis' water's fast path)
    ${ROOT}/src/game/ovl/novalis_water_fast.cpp
    ${ROOT}/src/host/sim_autopilot.cpp
    ${ROOT}/src/host/update_check.cpp
    ${ROOT}/src/host/progress.cpp
    ${ROOT}/src/host/behav_trace.cpp
    ${ROOT}/src/game/bridge/guard.cpp
    ${ROOT}/src/host/host_window.cpp
    ${ROOT}/src/host/start_folder.cpp
    ${ROOT}/src/host/host_gpu_watch.cpp
    ${ROOT}/third_party/glad/src/glad.c
    ${ROOT}/third_party/stb_vorbis/stb_vorbis.c
    ${DEPS}/imgui-src/imgui.cpp
    ${DEPS}/imgui-src/imgui_draw.cpp
    ${DEPS}/imgui-src/imgui_tables.cpp
    ${DEPS}/imgui-src/imgui_widgets.cpp
    ${DEPS}/imgui-src/misc/cpp/imgui_stdlib.cpp
    ${RAC1_PC_BUILD}/generated_vk/vk_shaders.cpp
    wiiu_stubs.cpp
    wiiu_desktop_stubs.cpp
    wiiu_gl_none.cpp
    wiiu_net_probe.cpp
    wiiu_net_thread.cpp
    wiiu_main.cpp
    wiiu_pmc.cpp
    wiiu_sampler.cpp
    wiiu_ee_map.cpp
    wiiu_input.cpp
    wiiu_audio.cpp
    wiiu_gfx.cpp
    wiiu_mem.cpp
    wiiu_heap.cpp
    wiiu_three.cpp
    wiiu_stacks.cpp
    wiiu_threads.cpp
    wiiu_exit_guard.cpp
    wiiu_pad_chat.cpp
    wiiu_stuck.cpp
    wiiu_slow.cpp
    wiiu_fx_direct.cpp
    wiiu_gs_uploads.cpp
    wiiu_flips.cpp
    wiiu_log.cpp
    wiiu_fonts.cpp
    wiiu_buttons.cpp
    wiiu_tour.cpp
    wiiu_ahead.cpp
    wiiu_pack.cpp
    wiiu_join_pages.cpp
    wiiu_unpack.cpp
    wiiu_world_light.cpp
    whb_gfx.c
    gs_draw_gx2.cpp
    mrp_2d_gx2.cpp
    mrp_moby_gx2.cpp
    mrp_world_gx2.cpp
    wiiu_native_world.cpp
    ${ROOT}/src/native/world_adapter.cpp
    ${ROOT}/src/native/sky_reader.cpp
    ${ROOT}/src/native/effect_reader.cpp
    debug_menu.cpp
    wiiu_usb.cpp
)

# ---- rac-engine (engine/, the submodule; -DRAC_ENGINE_DIR=<a checkout> for local engine work), with RAC1's description as
# the PC build's (the project's CMakeLists.txt) and the Wii U's own backends: the engine's platform_wiiu.cpp and
# coroutine_ppc.S (CMAKE_SYSTEM_NAME CafeOS), the GamePad's motor in its pad, the FPSCR in its job pool. Its targets take the
# compile options set here (the engine adds none of its own). The game's third-party targets it links are header-only
# stand-ins here (glad's, Dear ImGui's and miniaudio's sources are compiled into the program, as before). ----
add_compile_options(-O2 -frounding-math -ffp-contract=off -fno-strict-aliasing -w)
# elf2rpl takes no thread-local storage (its TPREL relocations): the few thread_local variables become ordinary ones
# (see the note at the program's options below)
add_compile_definitions(thread_local=)
add_library(glad INTERFACE)
target_include_directories(glad INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/compat ${ROOT}/third_party/glad/include)
add_library(glfw INTERFACE)
target_include_directories(glfw INTERFACE ${DEPS}/glfw-src/include)
target_compile_definitions(glfw INTERFACE GLFW_INCLUDE_NONE)
add_library(volk INTERFACE)
target_include_directories(volk INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/compat ${DEPS}/volk-src ${DEPS}/vulkan_headers-src/include)
target_compile_definitions(volk INTERFACE VK_NO_PROTOTYPES)
add_library(imgui INTERFACE)
target_include_directories(imgui INTERFACE ${DEPS}/imgui-src ${DEPS}/imgui-src/backends)
target_compile_definitions(imgui INTERFACE IMGUI_IMPL_OPENGL_LOADER_GLAD=1 IMGUI_IMPL_VULKAN_USE_VOLK=1)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME rac1)
set(RAC_GAME_ENGINE_VERSION 0.1.38)  # (the engine release engine/ is pinned to: the same as the project's CMakeLists.txt)
set(RAC_GAME_APP_NAME rac1-native)
set(RAC_GAME_ENV_PREFIX RAC1_)
set(RAC_GAME_NAMESPACE rac1)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_TRACE_ID 0)
set(RAC_GAME_REQUIRED_OPTIONS -frounding-math -ffp-contract=off -fno-strict-aliasing)
set(RAC_GAME_MODULES math anim collision moby logic pad platform io audio profiler jobs vk verify ps2 content edit skin fur control input ui look water mods progress ps2_card crash safe_start games formats borrow net world scene gx2)  # (the PC's, with the multiplayer)
set(RAC_KNOB_GX2_GPU_DEVICE 1)     # (rac/gx2/gpu_gx2_device.h: the engine's world drawn on GX2, wiiu_native_world.h)
set(RAC_GAME_PROFILER_ZONES ${ROOT}/src/rac_game/profiler_zones.def)
set(RAC_KNOB_COROUTINE 1)
set(RAC_KNOB_WIN32_THREAD_LIST 1)
set(RAC_KNOB_JOBS_ONE_CALLER 1)
set(RAC_KNOB_JOBS_PLACED 0)
set(RAC_KNOB_VK_RAY_TRACING 1)
set(RAC_KNOB_VK_GPU_CHOICE 1)
set(RAC_KNOB_VK_PERF 0)
set(RAC_GAME_RENDERER_ROW "Options > Display > Renderer")
set(RAC_KNOB_GUARD_FULL 1)
set(RAC_KNOB_TRACE_FLUSH 0)
# (the PS2 runtime, rac::ps2, stage A5: as the PC's, with EE memory as the host's native words - the console is big-endian)
set(RAC_GAME_PS2_GROUPS xgkick ee_memory ee_interp vu_interp vu0 sif vu1=rac1 iop=rac1 movie=rac1 gs_emu=rac1 disc=rac1)  # (the PC's)
set(RAC_KNOB_MOVIE_DECODER 2)      # (the movies: the engine's own MPEG-2 decoder, rac/ps2/mpeg2_dec.h; no FFmpeg on the Wii U)
set(RAC_KNOB_EE_SESSION 1)
set(RAC_KNOB_EE_ACCESSORS 0)        # (out of line: with EE_WORDS_BE the accessors swizzle, port/wiiu's form)
set(RAC_KNOB_EE_WORDS_BE 1)
# (the EE's memory at a fixed place, 0x38000000: an access of the game is one load or store, nothing looked up before it: wiiu_ee_map.cpp)
option(RAC1_WIIU_EE_DIRECT "the EE's memory at a fixed place of the console's address space" ON)
if(RAC1_WIIU_EE_DIRECT)
    set(RAC_KNOB_EE_DIRECT_BASE 939524096)
else()
    set(RAC_KNOB_EE_DIRECT_BASE 0)
endif()
set(RAC_KNOB_FPU_ARM_FZ 1)
set(RAC_KNOB_FPU_RAW 1)             # (the engine leaves the raw forms off on 32-bit PowerPC, as port/wiiu did)
set(RAC_KNOB_EE_INTERP 1)
set(RAC_KNOB_VU_INTERP 1)
set(RAC_KNOB_VU0_INTERLOCK 0)
set(RAC_KNOB_SIF_FULL 0)
# (OpenGOAL's 989snd as the PC builds it, made before the engine: its ps2 group iop links the target)
add_subdirectory(${ROOT}/third_party/989snd 989snd)
target_include_directories(opengoal_989snd PRIVATE ${ROOT}/src)  # (util.cpp's platform/per_thread.h on the Wii U)
# (the headers of over_engine/, rac/math/: the console's forms of the engine's maths, found before the engine's own by it and by the game)
include_directories(BEFORE ${ROOT}/ports/wiiu/over_engine)
set(RAC_ENGINE_DIR "" CACHE PATH "a rac-engine checkout to build instead of the submodule engine/ (local engine work only)")
if(RAC_ENGINE_DIR)
    add_subdirectory(${RAC_ENGINE_DIR} engine)
else()
    add_subdirectory(${ROOT}/engine engine)
endif()
# The engine's sources the console compiles in another form, ports/wiiu/over_engine/<path under the engine's src>: rac/ps2/movie_hw.cpp, the
# movies' file read as it plays, rac/platform/platform_wiiu.cpp, files read ahead of their need, and the world renderer and its device taking what
# another thread made, wiiu_world_ready.h (their heads say why). The engine's own file is left out of the target. (Its headers there, rac/math/,
# are found by the include path above)
function(rac1_wiiu_over_engine target path)
    get_target_property(_sources ${target} SOURCES)
    get_filename_component(_name ${path} NAME)
    string(REPLACE "." "\\." _name ${_name})
    set(_kept ${_sources})
    list(FILTER _kept EXCLUDE REGEX "(^|/)${_name}$")
    list(LENGTH _sources _before)
    list(LENGTH _kept _after)
    math(EXPR _out "${_before} - ${_after}")
    if(NOT _out EQUAL 1)
        message(FATAL_ERROR "rac1 Wii U: ${path} is ${_out} times among ${target}'s sources, not once")
    endif()
    set_property(TARGET ${target} PROPERTY SOURCES ${_kept} ${ROOT}/ports/wiiu/over_engine/${path})
endfunction()
rac1_wiiu_over_engine(rac_ps2 rac/ps2/movie_hw.cpp)
rac1_wiiu_over_engine(rac_platform rac/platform/platform_wiiu.cpp)
if(RAC_KNOB_GX2_GPU_DEVICE)
    rac1_wiiu_over_engine(rac_scene rac/scene/world_renderer.cpp)
    rac1_wiiu_over_engine(rac_gx2 rac/gx2/gpu_gx2_device.cpp)
endif()

target_link_libraries(opengoal_989snd PRIVATE rac::platform)  # (rac/platform/per_thread.h, header only)
# The online list's HTTPS (rac/net/https.cpp, RAC_NET_WIIU_CURL): devkitPro's wiiu-curl over wiiu-mbedtls, linked in when they are
# installed (dkp-pacman -S wiiu-curl wiiu-mbedtls); without them the online list says it cannot be used and LAN / direct
# addresses still work. The certificates: cacert.pem next to the game on the SD (RAC_NET_CA_FILE)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(RAC1_WIIU_CURL QUIET IMPORTED_TARGET libcurl)
endif()
if(RAC1_WIIU_CURL_FOUND)
    target_compile_definitions(rac_net PRIVATE RAC_NET_WIIU_CURL=1)
    # (libcurl.a decodes brotli, which its .pc leaves out: the ppc portlibs' decoder, after it in the link)
    find_library(RAC1_WIIU_BROTLIDEC brotlidec PATHS /opt/devkitpro/portlibs/ppc/lib REQUIRED)
    find_library(RAC1_WIIU_BROTLICOMMON brotlicommon PATHS /opt/devkitpro/portlibs/ppc/lib REQUIRED)
    target_link_libraries(rac_net PUBLIC PkgConfig::RAC1_WIIU_CURL ${RAC1_WIIU_BROTLIDEC} ${RAC1_WIIU_BROTLICOMMON})
    message(STATUS "rac1 Wii U: the online list over libcurl ${RAC1_WIIU_CURL_VERSION}")
else()
    message(STATUS "rac1 Wii U: no libcurl (wiiu-curl): the online list off")
endif()
# The multiplayer and the debug tools, as the PC's default build has them (RAC1_NET_LOBBY ON, RAC1_DEVTOOLS ON): src/game/net's
# and src/_devtools' sources, with the host's sources the two definitions the PC's rac1-native target gives them; the rest of
# the game is compiled without them, as on the PC
rac1_sources_of(${ROOT}/src/_devtools/CMakeLists.txt rac1_devtools DEVTOOLS_SRC)
list(APPEND DEVTOOLS_SRC ${ROOT}/src/_devtools/dev_net_lobby.cpp)
set(NET_SRC "")
foreach(f race duel profile net_play net_lobby mp_page mp_painter mp_screens mp_game_chat mp_texts progress_map free_vendor room_menu room_menu_zones chat_commands)
    list(APPEND NET_SRC ${ROOT}/src/game/net/${f}.cpp)
endforeach()
set(_rac1_host_files "")
foreach(f IN LISTS HOST_SRC)
    if(f MATCHES "^${ROOT}/src/host/")
        list(APPEND _rac1_host_files ${f})
    endif()
endforeach()
set_property(SOURCE ${_rac1_host_files} ${DEVTOOLS_SRC} APPEND PROPERTY COMPILE_DEFINITIONS RAC1_DEVTOOLS=1 RAC1_NET_LOBBY=1)
set_property(SOURCE ${NET_SRC} ${ROOT}/src/game/net/players.cpp APPEND PROPERTY COMPILE_DEFINITIONS RAC1_NET_LOBBY=1)
# (which simulation this build runs, src/game/net/CMakeLists.txt's rac1_sim_id: net_lobby.cpp's handshake and the online list)
add_custom_target(rac1_sim_id
    COMMAND ${CMAKE_COMMAND} "-DDIRS=${ROOT}/src$<SEMICOLON>${rac-engine_SOURCE_DIR}/src"
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/generated/rac1_sim_id.h -DCOMPAT=${ROOT}/cmake/sim_compat.txt -P ${ROOT}/cmake/sim_id.cmake
    BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/generated/rac1_sim_id.h VERBATIM)
add_executable(rac1_wiiu ${HOST_SRC} ${RUNTIME_SRC} ${FORMATS_SRC} ${SETUP_SRC} ${GAME_SRC} ${DEVTOOLS_SRC} ${NET_SRC})
add_dependencies(rac1_wiiu rac1_sim_id)
list(FILTER RUNTIME_SRC EXCLUDE REGEX "^$")
target_include_directories(rac1_wiiu PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/compat ${RAC1_WIIU_OVER}
    ${ROOT} ${ROOT}/src ${ROOT}/third_party/989snd ${ROOT}/third_party/glad/include ${ROOT}/third_party/stb_vorbis
    ${RAC1_PC_BUILD}/generated_vk ${RAC1_PC_BUILD}/version
    ${CMAKE_CURRENT_BINARY_DIR}/generated
    ${DEPS}/glfw-src/include ${DEPS}/glm-src ${DEPS}/imgui-src ${DEPS}/imgui-src/backends ${DEPS}/tinygltf-src
    ${DEPS}/miniaudio-src ${DEPS}/volk-src ${DEPS}/vulkan_headers-src/include)
# (the HD text's font, button icons and Options icons, compiled in as cmake/UIAssets.cmake does on the PC: src/ui/atlas.cpp)
function(rac1_wiiu_bytes file digits var)
    set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${file})
    file(READ ${file} hex HEX)
    string(REGEX REPLACE "(${digits})" "0x\\1," hex "${hex}")
    set(${var} "${hex}" PARENT_SCOPE)
endfunction()
rac1_wiiu_bytes(${ROOT}/fonts/Oozla-Regular.ttf ".." FACE_BYTES)
configure_file(${ROOT}/fonts/face.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/face.h @ONLY)
unset(FACE_BYTES)
# (the pads' own buttons in the place of the PC's PlayStation strip: wiiu_buttons.h)
rac1_wiiu_bytes(${ROOT}/ports/wiiu/icons/buttons.abgr "........" BUTTON_BYTES)
configure_file(${ROOT}/icons/playstation_data.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/playstation_data.h @ONLY)
unset(BUTTON_BYTES)
rac1_wiiu_bytes(${ROOT}/ports/wiiu/icons/gamepad.abgr "........" GAMEPAD_BYTES)
configure_file(${ROOT}/ports/wiiu/icons/gamepad_data.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/gamepad_data.h @ONLY)
unset(GAMEPAD_BYTES)
rac1_wiiu_bytes(${ROOT}/icons/options.alpha "........" MASK_BYTES)
configure_file(${ROOT}/icons/options_data.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/options_data.h @ONLY)
unset(MASK_BYTES)
# (the engine's shader text the PC's renderers splice into their own: the same C++ string the project's CMakeLists.txt makes)
file(READ ${rac-engine_SOURCE_DIR}/src/rac/scene/shaders/model_light.glsl _rac1_model_light)
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/model_light_glsl.inc CONTENT "R\"GLSL(@_rac1_model_light@)GLSL\"\n" @ONLY)
target_compile_definitions(rac1_wiiu PRIVATE VK_NO_PROTOTYPES IMGUI_IMPL_OPENGL_LOADER_GLAD=1 IMGUI_IMPL_VULKAN_USE_VOLK=1
    GLFW_INCLUDE_NONE)
target_compile_features(rac1_wiiu PRIVATE cxx_std_20)
# the float rules of the PC build (docs/decisions.md 11): no a * b + c fused (GCC fuses fmadds on PowerPC by default)
# (-O2 -frounding-math -ffp-contract=off -fno-strict-aliasing -w: the directory's options above, the engine's too)
# elf2rpl takes no thread-local storage (its TPREL relocations): the few thread_local variables become ordinary ones.
# Right while the game's work stays on one thread, as without graphics (the renderers' workers, the users of most of
# them, never start); a build with workers needs them made per thread another way. One inside a function must be written
# `static thread_local` (the same in C++): a bare one would become a local of each call (989snd's Rand once did).
# (thread_local=: the directory's definition above)
target_compile_definitions(rac1_wiiu PRIVATE STB_VORBIS_NO_PUSHDATA_API STB_VORBIS_NO_STDIO)  # (as third_party/stb_vorbis/CMakeLists.txt's)
set_property(SOURCE ${ROOT}/src/host/orig_main.cpp APPEND PROPERTY COMPILE_DEFINITIONS main=rac1_orig_main)
# (the engine's world, RAC1_NATIVE_WORLD=draw: the world renderer's hooks alone - its level read, the frame counted -, the PC's other
# hooks off; the draw is wiiu_native_world.cpp's)
set_property(SOURCE ${ROOT}/src/game/render/mrp_world_renderer.cpp APPEND PROPERTY COMPILE_DEFINITIONS RAC1_HAS_NATIVE_WORLD)
# (wiiu_usb.cpp: the USB storage through Aroma's Mocha)
target_include_directories(rac1_wiiu PRIVATE /opt/devkitpro/wums/include)
target_link_directories(rac1_wiiu PRIVATE /opt/devkitpro/wums/lib)
target_link_libraries(rac1_wiiu PRIVATE stdc++fs mocha opengoal_989snd rac::pad rac::platform rac::io rac::audio rac::profiler rac::jobs rac::vk rac::verify rac::ps2 rac::content rac::edit rac::skin rac::fur rac::control rac::input rac::ui rac::look rac::water rac::mods rac::progress rac::ps2_card rac::crash rac::safe_start rac::borrow rac::net rac::world rac::math rac::anim rac::collision rac::moby rac::logic rac::scene rac::gx2)
target_link_options(rac1_wiiu PRIVATE -Wl,--wrap=abort -Wl,--wrap=__cxa_throw)  # (wiiu_main.cpp: the stack on the log first)
target_link_options(rac1_wiiu PRIVATE -Wl,--wrap=__init)  # (wiiu_main.cpp: run.cfg's settings before the static constructors)
target_link_options(rac1_wiiu PRIVATE -Wl,--wrap=_ZN4rac112disc_read_eeEjjj)  # (wiiu_unpack.cpp: the disc's sectors into the EE's memory by the word)
target_link_options(rac1_wiiu PRIVATE -Wl,--wrap=_ZN3rac8platform16coroutine_createEj)  # (wiiu_stacks.cpp: the game's own frames' stack, not the engine's 64 MB)
target_link_options(rac1_wiiu PRIVATE -Wl,--wrap=recvfrom -Wl,--wrap=sendto -Wl,--wrap=close)  # (wiiu_net_thread.cpp: the UDP sockets on their own threads)
target_link_options(rac1_wiiu PRIVATE -Wl,--wrap=__syscall_thread_create)  # (wiiu_threads.cpp: the priority of a thread the engine makes)
# (wiiu_world_light.cpp: the ties' and shrubs' lighting by paired singles, the transliterations its __real_ ones)
target_link_options(rac1_wiiu PRIVATE -Wl,--wrap=_ZN4rac118world_tie_lightingEj -Wl,--wrap=_ZN4rac120world_shrub_lightingEj)
# (wiiu_heap.cpp: malloc's memory in two parts, the large blocks away from the small ones, around the EE's memory when that has a fixed place)
foreach(f __wut_sbrk_r sbrk _malloc_r _free_r _calloc_r _realloc_r _memalign_r _malloc_usable_size_r _mallinfo_r)
    target_link_options(rac1_wiiu PRIVATE -Wl,--wrap=${f})
endforeach()
# Its __real_ ones are newlib's, taken out of the toolchain's libc.a and linked as objects: libwut.a, searched before it, has an allocator of
# its own with the same names (wut_malloc.o, over the default heap). Not the whole libc.a first: wut replaces others of its functions
execute_process(COMMAND ${CMAKE_C_COMPILER} -print-file-name=libc.a OUTPUT_VARIABLE RAC1_WIIU_LIBC OUTPUT_STRIP_TRAILING_WHITESPACE)
set(RAC1_WIIU_NEWLIB_MALLOC ${CMAKE_CURRENT_BINARY_DIR}/newlib_malloc)
file(MAKE_DIRECTORY ${RAC1_WIIU_NEWLIB_MALLOC})
foreach(o mallocr freer malignr callocr reallocr msizer mallinfor)
    execute_process(COMMAND ${CMAKE_AR} x ${RAC1_WIIU_LIBC} libc_a-${o}.o WORKING_DIRECTORY ${RAC1_WIIU_NEWLIB_MALLOC})
    if(NOT EXISTS ${RAC1_WIIU_NEWLIB_MALLOC}/libc_a-${o}.o)
        message(FATAL_ERROR "newlib's ${o}.o not found in ${RAC1_WIIU_LIBC}")
    endif()
    target_link_libraries(rac1_wiiu PRIVATE ${RAC1_WIIU_NEWLIB_MALLOC}/libc_a-${o}.o)
endforeach()
# The code must stay under 32 MB: a PowerPC bl reaches +-32 MB, and past it the linker puts a branch island right
# after the call in the .init section, which __do_global_ctors_aux then returns into and runs again (the static
# constructors forever). Unused functions dropped (-ffunction-sections is wut's default).
target_link_options(rac1_wiiu PRIVATE -Wl,--gc-sections)
# (experiment) sqrtf on integers, correctly rounded to nearest, in place of newlib's: exact_sqrt.cpp
option(RAC1_WIIU_EXACT_SQRT "sqrtf on integers (round to nearest only: an emulator experiment)" OFF)
if(RAC1_WIIU_EXACT_SQRT)
    target_sources(rac1_wiiu PRIVATE exact_sqrt.cpp)
    target_link_options(rac1_wiiu PRIVATE -Wl,--wrap=sqrtf)
endif()
# The mods' plugins (docs/custom-levels.md, "Code"): the Wii U loads no libraries, so each mod's plugin/ sources (its *.c, as
# sdk/rac1_mod.cmake builds them on the PC) are built into the game, its rac1_mod_abi / rac1_mod_main renamed per mod, and listed
# by the mod's folder in mod_plugins_wiiu.cpp's table (src/game/enhance/mod_code.cpp lib_open finds a mod's there; the ABI check
# is the PC's). RAC1_WIIU_MODS: the mods' folder - every mod there with a plugin/ folder is built in (default the checkout's
# mods/, where the setup installs the ones the game comes with)
set(RAC1_WIIU_MODS ${ROOT}/mods CACHE PATH "The mods whose plugins are built into the game (each <folder>/plugin/*.c)")
file(GLOB _rac1_mod_dirs LIST_DIRECTORIES true ${RAC1_WIIU_MODS}/*)
list(SORT _rac1_mod_dirs)
set(_rac1_mod_decls "")
set(_rac1_mod_rows "")
foreach(_d ${_rac1_mod_dirs})
    get_filename_component(_folder ${_d} NAME)
    if(NOT IS_DIRECTORY ${_d}/plugin OR _folder MATCHES "^[._]")
        continue()
    endif()
    file(GLOB _src CONFIGURE_DEPENDS ${_d}/plugin/*.c)
    if(NOT _src)
        continue()
    endif()
    string(MAKE_C_IDENTIFIER ${_folder} _id)
    add_library(rac1_mod_${_id} OBJECT ${_src})
    target_include_directories(rac1_mod_${_id} PRIVATE ${ROOT}/sdk)
    target_compile_definitions(rac1_mod_${_id} PRIVATE rac1_mod_abi=rac1_mod_abi__${_id} rac1_mod_main=rac1_mod_main__${_id})
        target_sources(rac1_wiiu PRIVATE $<TARGET_OBJECTS:rac1_mod_${_id}>)
    string(APPEND _rac1_mod_decls "extern \"C\" unsigned rac1_mod_abi__${_id}(void);\nextern \"C\" int rac1_mod_main__${_id}(const rac1_api*, rac1_mod*);\n")
    string(APPEND _rac1_mod_rows "    {\"${_folder}\", rac1_mod_abi__${_id}, rac1_mod_main__${_id}},\n")
    message(STATUS "rac1: the mod ${_folder}'s plugin built in (${_d}/plugin)")
endforeach()
set(_rac1_mod_tab "// Generated by ports/wiiu/game/CMakeLists.txt: the mods' plugins built into the game (src/game/enhance/mod_code.cpp lib_open)\n#include <cstddef>\n#include \"${ROOT}/sdk/rac1_mod.h\"\nstruct Rac1WiiuPlugin {\n    const char* folder;\n    unsigned (*abi)(void);\n    int (*main)(const rac1_api*, rac1_mod*);\n};\n${_rac1_mod_decls}extern const Rac1WiiuPlugin g_rac1_wiiu_plugins[] = {\n${_rac1_mod_rows}    {nullptr, nullptr, nullptr},\n};\nextern const size_t g_rac1_wiiu_plugin_count = sizeof(g_rac1_wiiu_plugins) / sizeof(g_rac1_wiiu_plugins[0]) - 1;\n")
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/mod_plugins_wiiu.cpp CONTENT "${_rac1_mod_tab}")
target_sources(rac1_wiiu PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/mod_plugins_wiiu.cpp)

# The atomic stores with the dcbst this processor wants before them (tools/atomic_stores.py), in GCC's code and in the libraries', before the .rpx is made
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(_rac1_atomic_stores ${CMAKE_CURRENT_LIST_DIR}/../tools/atomic_stores.py)
set_property(TARGET rac1_wiiu APPEND PROPERTY LINK_DEPENDS ${_rac1_atomic_stores})
add_custom_command(TARGET rac1_wiiu POST_BUILD COMMAND ${Python3_EXECUTABLE} ${_rac1_atomic_stores} $<TARGET_FILE:rac1_wiiu> VERBATIM)
wut_create_rpx(rac1_wiiu)

# The picture's shaders (ports/wiiu/shaders): GLSL compiled on the PC into .gsh files with CafeGLSL's compiler
# (-DRAC1_WIIU_GLSLC=<its bin/glslcompiler>), written to shaders/ in the build (copied beside the game's data on the SD;
# generated: never in the repository). Each <name>.vert / <name>.frag pair is one file; a pair whose pixel shader is another's names it
# in RAC1_WIIU_FRAG_<name> (mrp_tfrag, mrp_sky: mrp_world.frag).
set(RAC1_WIIU_GLSLC "" CACHE FILEPATH "CafeGLSL's glslcompiler, for ports/wiiu/shaders")
set(RAC1_WIIU_SHADERS test gs_draw mrp_2d mrp_moby mrp_moby_ctx mrp_world mrp_tfrag mrp_sky debug_text wiiu_blit mrp_shadow_vol mrp_shadow_dark)
set(RAC1_WIIU_FRAG_mrp_tfrag mrp_world)
set(RAC1_WIIU_FRAG_mrp_sky mrp_world)
if(RAC1_WIIU_GLSLC)
    set(_gsh)
    foreach(sh ${RAC1_WIIU_SHADERS})
        set(_src ${CMAKE_CURRENT_SOURCE_DIR}/../shaders)
        set(_frag ${sh})
        if(DEFINED RAC1_WIIU_FRAG_${sh})
            set(_frag ${RAC1_WIIU_FRAG_${sh}})
        endif()
        add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders/${sh}.gsh
            COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/shaders
            COMMAND ${RAC1_WIIU_GLSLC} -vs ${_src}/${sh}.vert -ps ${_src}/${_frag}.frag -o ${CMAKE_CURRENT_BINARY_DIR}/shaders/${sh}.gsh
            DEPENDS ${_src}/${sh}.vert ${_src}/${_frag}.frag
            COMMENT "CafeGLSL: ${sh}.gsh")
        list(APPEND _gsh ${CMAKE_CURRENT_BINARY_DIR}/shaders/${sh}.gsh)
    endforeach()
    # the builds with defines (2026-10-28, the GPU's time: the backends pick one per batch, RAC1_WIIU_NOKILL / RAC1_WIIU_LEAN): each
    # RAC1_WIIU_VARIANT_<name> is its vertex shader, its pixel shader and the defines (comma-separated) - both shaders' sources with
    # them written into the build (ports/wiiu/shaders/variant.cmake: a vertex shader that does not read them compiles as its own build;
    # its "#pragma rac1_include" files put in), then compiled together as the others into shaders/<name>.gsh. (2026-10-28) The fast
    # world pixel shader's pairs (RAC1_FAST: mrp_world_fast.frag, the vertex shaders' fast_terms - their own outputs: bound as a pair,
    # mrp_world_gx2.cpp gx2_pair_variant; RAC1_UNITS the merged draws' unit tree, the ties' / shrubs')
    set(RAC1_WIIU_VARIANTS mrp_world_noat mrp_tfrag_noat mrp_moby_noat mrp_sky_noat
        mrp_world_fast mrp_world_fast_noat mrp_tfrag_fast mrp_tfrag_fast_noat mrp_sky_fast mrp_sky_fast_noat
        mrp_sky_host mrp_sky_host_noat mrp_sky_host_fast mrp_sky_host_fast_noat
        mrp_tfrag_vs_fast mrp_tfrag_vs_fast_noat mrp_tfrag_vs1_fast mrp_tfrag_vs1_fast_noat
        mrp_moby_fast mrp_moby_fast_noat mrp_sky_host_fast_noat_notex mrp_sky_host_fast_noat_kz mrp_sky_host_fast_noat_ut
        mrp_sky_host_fast_noat_notex_ut mrp_moby_fast_ut mrp_moby_fast_noat_ut
        mrp_world_s mrp_world_s_noat mrp_tfrag_vs1_s mrp_tfrag_vs1_s_noat mrp_moby_fast_nb mrp_moby_fast_noat_nb mrp_moby_ctx_noat mrp_moby_ctx_mip
        mrp_moby_ctx_mip_noat mrp_moby_ctx_mod
        mrp_fx_c mrp_fx_t mrp_fx_cf mrp_fx_tf mrp_fx_ca mrp_fx_ta mrp_fx_cfa mrp_fx_tfa mrp_fxq_t mrp_fxq_ta
        mrp_shadow_coarse mrp_shadow_dark_c
        mrp_2d_fast mrp_2d_fast_at mrp_2d_fast_tex mrp_2d_fast_tex_at mrp_2d_fast_cell mrp_2d_fast_cell_at)  # (the lean ones - their vertex shaders output vLodP - left out: the world came out untextured on the console, 2026-10-28; lean_vert.patch in rac1-scratch/gpuperf)
    set(RAC1_WIIU_VARIANT_mrp_world_noat mrp_world mrp_world RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_world_lean mrp_world mrp_world RAC1_LEAN)
    set(RAC1_WIIU_VARIANT_mrp_world_lean_noat mrp_world mrp_world RAC1_LEAN,RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_tfrag_noat mrp_tfrag mrp_world RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_tfrag_lean mrp_tfrag mrp_world RAC1_LEAN)
    set(RAC1_WIIU_VARIANT_mrp_tfrag_lean_noat mrp_tfrag mrp_world RAC1_LEAN,RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_moby_noat mrp_moby mrp_moby RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_sky_noat mrp_sky mrp_world RAC1_NO_ALPHA_TEST)  # (2026-10-28: the sky's batches without an alpha test)
    set(RAC1_WIIU_VARIANT_mrp_world_fast mrp_world mrp_world_fast RAC1_FAST,RAC1_UNITS)
    set(RAC1_WIIU_VARIANT_mrp_world_fast_noat mrp_world mrp_world_fast RAC1_FAST,RAC1_UNITS,RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_tfrag_fast mrp_tfrag mrp_world_fast RAC1_FAST)
    set(RAC1_WIIU_VARIANT_mrp_tfrag_fast_noat mrp_tfrag mrp_world_fast RAC1_FAST,RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_sky_fast mrp_sky mrp_world_fast RAC1_FAST)
    set(RAC1_WIIU_VARIANT_mrp_sky_fast_noat mrp_sky mrp_world_fast RAC1_FAST,RAC1_NO_ALPHA_TEST)
    # (2026-10-28: the host sky's shells - mrp_sky.vert's STQ x the clip w in the shader, mrp_sky_host.inc; each its own pair)
    set(RAC1_WIIU_VARIANT_mrp_sky_host mrp_sky mrp_world RAC1_SKY_HOST)
    set(RAC1_WIIU_VARIANT_mrp_sky_host_noat mrp_sky mrp_world RAC1_SKY_HOST,RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_sky_host_fast mrp_sky mrp_world_fast RAC1_FAST,RAC1_SKY_HOST)
    set(RAC1_WIIU_VARIANT_mrp_sky_host_fast_noat mrp_sky mrp_world_fast RAC1_FAST,RAC1_SKY_HOST,RAC1_NO_ALPHA_TEST)
    # (2026-10-30: the tfrags' programs in the vertex shader, RAC1_WIIU_TFRAG_VS - mrp_tfrag_vs.vert, the fast pixel shader's pairs only)
    set(RAC1_WIIU_VARIANT_mrp_tfrag_vs_fast mrp_tfrag_vs mrp_world_fast RAC1_FAST)
    set(RAC1_WIIU_VARIANT_mrp_tfrag_vs_fast_noat mrp_tfrag_vs mrp_world_fast RAC1_FAST,RAC1_NO_ALPHA_TEST)
    # (2026-10-31: the frames of one view set - its constants at fixed texels, read from the constant cache)
    set(RAC1_WIIU_VARIANT_mrp_tfrag_vs1_fast mrp_tfrag_vs mrp_world_fast RAC1_FAST,RAC1_TVS_ONE_SET)
    set(RAC1_WIIU_VARIANT_mrp_tfrag_vs1_fast_noat mrp_tfrag_vs mrp_world_fast RAC1_FAST,RAC1_NO_ALPHA_TEST,RAC1_TVS_ONE_SET)
    # (2026-11-01, the GPU's pixels: the mobys' fast pixel shader - mrp_moby.vert's RAC1_FAST terms, mrp_moby_fast.frag)
    set(RAC1_WIIU_VARIANT_mrp_moby_fast mrp_moby mrp_moby_fast RAC1_FAST)
    set(RAC1_WIIU_VARIANT_mrp_moby_fast_noat mrp_moby mrp_moby_fast RAC1_FAST,RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_moby_fast_ut mrp_moby mrp_moby_fast RAC1_FAST,RAC1_UNIFORM_TERMS)
    set(RAC1_WIIU_VARIANT_mrp_moby_fast_noat_ut mrp_moby mrp_moby_fast RAC1_FAST,RAC1_NO_ALPHA_TEST,RAC1_UNIFORM_TERMS)
    # (2026-11-01: the sky's untextured shells without the texture's sample, RAC1_WIIU_SKY_NOTEX)
    set(RAC1_WIIU_VARIANT_mrp_sky_host_fast_noat_notex mrp_sky mrp_world_fast RAC1_FAST,RAC1_SKY_HOST,RAC1_NO_ALPHA_TEST,RAC1_NO_TEX)
    # (2026-11-01: the sky's textured shells, the pixels of alpha 0 discarded - RAC1_WIIU_SKY_KILL0)
    set(RAC1_WIIU_VARIANT_mrp_sky_host_fast_noat_kz mrp_sky mrp_world_fast RAC1_FAST,RAC1_SKY_HOST,RAC1_NO_ALPHA_TEST,RAC1_KILL_ZERO)
    # (2026-11-01: the shells' terms from a block, SkyTerms - RAC1_WIIU_SKY_UTERMS)
    set(RAC1_WIIU_VARIANT_mrp_sky_host_fast_noat_ut mrp_sky mrp_world_fast RAC1_FAST,RAC1_SKY_HOST,RAC1_NO_ALPHA_TEST,RAC1_UNIFORM_TERMS)
    set(RAC1_WIIU_VARIANT_mrp_sky_host_fast_noat_notex_ut mrp_sky mrp_world_fast RAC1_FAST,RAC1_SKY_HOST,RAC1_NO_ALPHA_TEST,RAC1_NO_TEX,RAC1_UNIFORM_TERMS)
    # (2026-12-26, the GPU's pixels and vertices, RAC1_WIIU_PACKED: the packed pixel shader - mrp_world_s.frag, its terms mrp_world_s.glsl's -
    # with the ties' / shrubs' and the terrain's vertex shaders; the mobys' fast pairs with their vertex shader without branches)
    set(RAC1_WIIU_VARIANT_mrp_world_s mrp_world mrp_world_s RAC1_PACKED,RAC1_UNITS)
    set(RAC1_WIIU_VARIANT_mrp_world_s_noat mrp_world mrp_world_s RAC1_PACKED,RAC1_UNITS,RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_tfrag_vs1_s mrp_tfrag_vs mrp_world_s RAC1_PACKED,RAC1_TVS_ONE_SET)
    set(RAC1_WIIU_VARIANT_mrp_tfrag_vs1_s_noat mrp_tfrag_vs mrp_world_s RAC1_PACKED,RAC1_NO_ALPHA_TEST,RAC1_TVS_ONE_SET)
    set(RAC1_WIIU_VARIANT_mrp_moby_fast_nb mrp_moby mrp_moby_fast RAC1_FAST,RAC1_NO_BRANCH)
    set(RAC1_WIIU_VARIANT_mrp_moby_fast_noat_nb mrp_moby mrp_moby_fast RAC1_FAST,RAC1_NO_BRANCH,RAC1_NO_ALPHA_TEST)
    # (2026-12-26, the GPU's vertices, RAC1_WIIU_MOBY_CTX: the mobys' second form - mrp_moby_ctx.vert / .frag -, its pixels without
    # discard, and with every mip by the derivatives in place of the GS's own level)
    set(RAC1_WIIU_VARIANT_mrp_moby_ctx_noat mrp_moby_ctx mrp_moby_ctx RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_moby_ctx_mip mrp_moby_ctx mrp_moby_ctx RAC1_EVERY_MIP)
    set(RAC1_WIIU_VARIANT_mrp_moby_ctx_mip_noat mrp_moby_ctx mrp_moby_ctx RAC1_EVERY_MIP,RAC1_NO_ALPHA_TEST)
    set(RAC1_WIIU_VARIANT_mrp_moby_ctx_mod mrp_moby_ctx mrp_moby_ctx RAC1_EVERY_MIP,RAC1_NO_ALPHA_TEST,RAC1_MODULATE)
    # (2026-12-26, the GPU's pixels, RAC1_WIIU_FX_PS: the effects' own pairs - mrp_fx.vert / .frag, a batch's state in its block: c the
    # colour alone, t a texture; f the fogging, a the alpha test)
    set(RAC1_WIIU_VARIANT_mrp_fx_c mrp_fx mrp_fx RAC1_FX_COLOUR)
    set(RAC1_WIIU_VARIANT_mrp_fx_t mrp_fx mrp_fx RAC1_FX_TEX)
    set(RAC1_WIIU_VARIANT_mrp_fx_cf mrp_fx mrp_fx RAC1_FX_FOG)
    set(RAC1_WIIU_VARIANT_mrp_fx_tf mrp_fx mrp_fx RAC1_FX_TEX,RAC1_FX_FOG)
    set(RAC1_WIIU_VARIANT_mrp_fx_ca mrp_fx mrp_fx RAC1_FX_AT)
    set(RAC1_WIIU_VARIANT_mrp_fx_ta mrp_fx mrp_fx RAC1_FX_TEX,RAC1_FX_AT)
    set(RAC1_WIIU_VARIANT_mrp_fx_cfa mrp_fx mrp_fx RAC1_FX_FOG,RAC1_FX_AT)
    set(RAC1_WIIU_VARIANT_mrp_fx_tfa mrp_fx mrp_fx RAC1_FX_TEX,RAC1_FX_FOG,RAC1_FX_AT)
    # (2026-12-30, the GPU's pixels, RAC1_WIIU_FX_CUT: the particles' quads without their texture's empty corners - mrp_fxq.vert, the same pixels)
    set(RAC1_WIIU_VARIANT_mrp_fxq_t mrp_fxq mrp_fx RAC1_FX_TEX)
    set(RAC1_WIIU_VARIANT_mrp_fxq_ta mrp_fxq mrp_fx RAC1_FX_TEX,RAC1_FX_AT)
    # (2026-12-30, the GPU's pixels, RAC1_WIIU_SHADOWS_COARSE: the drop shadows' mask by blocks, and the darkening that reads it first)
    set(RAC1_WIIU_VARIANT_mrp_shadow_coarse mrp_shadow_dark mrp_shadow_coarse RAC1_COARSE)
    set(RAC1_WIIU_VARIANT_mrp_shadow_dark_c mrp_shadow_dark mrp_shadow_dark RAC1_COARSE)
    # (2026-12-26, the GPU's time in the menus, RAC1_WIIU_2D_FAST: the 2D's runs that are a colour or one texture's texels - mrp_2d_fast.frag)
    set(RAC1_WIIU_VARIANT_mrp_2d_fast mrp_2d_fast mrp_2d_fast RAC1_2D_COLOUR)
    set(RAC1_WIIU_VARIANT_mrp_2d_fast_at mrp_2d_fast mrp_2d_fast RAC1_2D_AT)
    set(RAC1_WIIU_VARIANT_mrp_2d_fast_tex mrp_2d_fast mrp_2d_fast RAC1_2D_TEX)
    set(RAC1_WIIU_VARIANT_mrp_2d_fast_tex_at mrp_2d_fast mrp_2d_fast RAC1_2D_TEX,RAC1_2D_AT)
    set(RAC1_WIIU_VARIANT_mrp_2d_fast_cell mrp_2d_fast mrp_2d_fast RAC1_2D_TEX,RAC1_2D_CELL)
    set(RAC1_WIIU_VARIANT_mrp_2d_fast_cell_at mrp_2d_fast mrp_2d_fast RAC1_2D_TEX,RAC1_2D_CELL,RAC1_2D_AT)
    foreach(v ${RAC1_WIIU_VARIANTS})
        set(_src ${CMAKE_CURRENT_SOURCE_DIR}/../shaders)
        list(GET RAC1_WIIU_VARIANT_${v} 0 _vert)
        list(GET RAC1_WIIU_VARIANT_${v} 1 _frag)
        list(GET RAC1_WIIU_VARIANT_${v} 2 _defs)
        set(_gen ${CMAKE_CURRENT_BINARY_DIR}/shader_src/${v}.frag)
        set(_genv ${CMAKE_CURRENT_BINARY_DIR}/shader_src/${v}.vert)
        add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders/${v}.gsh
            COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/shaders ${CMAKE_CURRENT_BINARY_DIR}/shader_src
            COMMAND ${CMAKE_COMMAND} -DIN=${_src}/${_frag}.frag -DOUT=${_gen} -DDEFS=${_defs} -P ${_src}/variant.cmake
            COMMAND ${CMAKE_COMMAND} -DIN=${_src}/${_vert}.vert -DOUT=${_genv} -DDEFS=${_defs} -P ${_src}/variant.cmake
            COMMAND ${RAC1_WIIU_GLSLC} -vs ${_genv} -ps ${_gen} -o ${CMAKE_CURRENT_BINARY_DIR}/shaders/${v}.gsh
            DEPENDS ${_src}/${_vert}.vert ${_src}/${_frag}.frag ${_src}/variant.cmake ${_src}/mrp_world_fast.glsl ${_src}/mrp_world_s.glsl
            COMMENT "CafeGLSL: ${v}.gsh (${_defs})")
        list(APPEND _gsh ${CMAKE_CURRENT_BINARY_DIR}/shaders/${v}.gsh)
    endforeach()
    add_custom_target(rac1_wiiu_shaders ALL DEPENDS ${_gsh})
    # the engine's world's (RAC1_NATIVE_WORLD=draw, wiiu_native_world.h): rac-engine's tools/gx2/gx2_shaders.py, shaders/world_*.gsh
    if(COMMAND rac_engine_scene_gx2_shaders)
        rac_engine_scene_gx2_shaders(${RAC1_WIIU_GLSLC} ${CMAKE_CURRENT_BINARY_DIR}/shaders)
    endif()
else()
    message(STATUS "RAC1_WIIU_GLSLC not set: the picture's shaders are not built")
endif()

# The GamePad debug menu's font atlas (debug_menu.cpp): made at build time from a monospaced font on this machine
# (ports/wiiu/tools/font_atlas.py; an empty atlas when there is no font or no PIL), into the build folder - never committed
# (the system's python3, whose PIL renders the font: not necessarily the interpreter CMake's FindPython picks)
find_program(RAC1_FONT_PYTHON python3 PATHS /usr/bin /usr/local/bin NO_DEFAULT_PATH)
if(NOT RAC1_FONT_PYTHON)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(RAC1_FONT_PYTHON ${Python3_EXECUTABLE})
endif()
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/font_atlas.h
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated
    COMMAND ${RAC1_FONT_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/font_atlas.py ${CMAKE_CURRENT_BINARY_DIR}/generated/font_atlas.h
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../tools/font_atlas.py
    COMMENT "the debug menu's font atlas")
add_custom_target(rac1_wiiu_font DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/generated/font_atlas.h)
add_dependencies(rac1_wiiu rac1_wiiu_font)
