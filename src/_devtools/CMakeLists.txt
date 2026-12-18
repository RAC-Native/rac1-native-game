# src/_devtools/ — openly-invented dev tools (per ADR 0003)
# Gated by the top-level RAC1_DEVTOOLS option. Excluded from
# "definitive" builds.

if(NOT RAC1_DEVTOOLS)
    return()
endif()

add_library(rac1_devtools STATIC
    dev_menu.cpp
    dev_hoverboard.cpp
    dev_profiler.cpp
    dev_unlocks.cpp
    dev_rollback_probe.cpp
    dev_hero_footprint.cpp
    dev_save_map.cpp
)
target_include_directories(rac1_devtools PUBLIC
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/src
)
target_link_libraries(rac1_devtools PUBLIC rac1_runtime rac1_game rac1_mp glfw imgui PRIVATE rac::ui)
# (testing: the Online tab over the engine's rac::net, dev_net_lobby.h; RAC1_NET_LOBBY in the top CMakeLists.txt)
if(RAC1_NET_LOBBY)
    target_sources(rac1_devtools PRIVATE dev_net_lobby.cpp)
    target_link_libraries(rac1_devtools PRIVATE rac::net)
    target_compile_definitions(rac1_devtools PRIVATE RAC1_NET_LOBBY=1)
endif()
