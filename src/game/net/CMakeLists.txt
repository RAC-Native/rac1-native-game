# src/game/net/ - the players (extra Ratchets) and the play over the network, out of the debug tools
# (docs/multiplayer-menus.md 5, U3). Openly invented (ADR 0003). Still opt-in: built only with the debug tools for now
# (the hooks in src/host/orig_main.cpp are under RAC1_DEVTOOLS), the play over the network only with RAC1_NET_LOBBY.
# A build without them has none of this code.

add_library(rac1_mp STATIC
    players.cpp
    race.cpp
    duel.cpp
)
target_include_directories(rac1_mp PUBLIC
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/src
)
target_link_libraries(rac1_mp PUBLIC rac1_runtime rac1_game glfw)
if(RAC1_NET_LOBBY)
    target_sources(rac1_mp PRIVATE profile.cpp net_play.cpp net_lobby.cpp mp_page.cpp mp_painter.cpp mp_screens.cpp mp_game_chat.cpp mp_texts.cpp progress_map.cpp free_vendor.cpp room_menu.cpp chat_commands.cpp)
    target_link_libraries(rac1_mp PUBLIC imgui)
    target_link_libraries(rac1_mp PUBLIC rac::net rac::ui rac::world)
    target_compile_definitions(rac1_mp PRIVATE RAC1_NET_LOBBY=1)
    # (which simulation this build runs, made again at each build: net_lobby.cpp's handshake and the online list)
    add_custom_target(rac1_sim_id
        COMMAND ${CMAKE_COMMAND} "-DDIRS=${CMAKE_SOURCE_DIR}/src$<SEMICOLON>${rac-engine_SOURCE_DIR}/src"
                -DOUT=${CMAKE_CURRENT_BINARY_DIR}/rac1_sim_id.h -DCOMPAT=${CMAKE_SOURCE_DIR}/cmake/sim_compat.txt -P ${CMAKE_SOURCE_DIR}/cmake/sim_id.cmake
        BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/rac1_sim_id.h VERBATIM)
    add_dependencies(rac1_mp rac1_sim_id)
    target_include_directories(rac1_mp PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
endif()
