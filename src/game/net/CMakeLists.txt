# src/game/net/ - the players (extra Ratchets) and the play over the network, out of the debug tools
# (docs/multiplayer-menus.md 5, U3). Openly invented (ADR 0003). Still opt-in: built only with the debug tools for now
# (the hooks in src/host/orig_main.cpp are under RAC1_DEVTOOLS), the play over the network only with RAC1_NET_LOBBY.
# A build without them has none of this code.

add_library(rac1_mp STATIC
    players.cpp
)
target_include_directories(rac1_mp PUBLIC
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/src
)
target_link_libraries(rac1_mp PUBLIC rac1_runtime rac1_game glfw)
if(RAC1_NET_LOBBY)
    target_sources(rac1_mp PRIVATE net_play.cpp net_lobby.cpp mp_page.cpp mp_texts.cpp progress_map.cpp free_vendor.cpp)
    target_link_libraries(rac1_mp PUBLIC imgui)
    target_link_libraries(rac1_mp PUBLIC rac::net)
    target_compile_definitions(rac1_mp PRIVATE RAC1_NET_LOBBY=1)
endif()
