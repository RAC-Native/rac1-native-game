#pragma once
// src/_devtools/dev_net_lobby.h - testing: the debug menu's Online tab, a bare ImGui page over rac-engine's
// rac::net::LobbyModel (rac-engine docs/online-ui.md), to try hosting, joining by code or on the LAN, the lobby's rows,
// local players, the lobby options and the start on two PCs before any game menu exists. Openly invented (ADR 0003).
//
// Compiled only with -DRAC1_NET_LOBBY=ON and an engine that has the module net (rac-engine's branch `net`, given with
// -DRAC_ENGINE_DIR=<checkout>): the submodule's engine-1.0 has none. A default build has neither this file's code nor the
// module, so it is unchanged.
//
// Once the host starts, the game itself is played over the session in lockstep: dev_net_play.h. Rollback comes later
// (rac-engine docs/online.md 9.16, docs/rollback-state.md).
//
// RAC1_NET_RELAY=<host[:port]>: the relay used for codes (no project relay exists yet; `rac-net-server --relay` runs one).
// RAC1_NET_NAME=<name>: the player's name (default the OS user's).
namespace rac1::devtools {
// once per host frame (dev_menu_poll calls it): the lobby's update, so the session lives with the menu closed
void dev_net_lobby_frame();
// the tab's contents (inside the debug menu's window)
void tab_online();

// testing: the scripted lobby, for two headless runs on one machine (no window, no menu). Off unless RAC1_NET_AUTO is set.
//   RAC1_NET_AUTO=host[:<port>]          host on the LAN at <port> (default 47100), no relay
//   RAC1_NET_AUTO=join:<address>[:port]  join that host (e.g. join:127.0.0.1)
//   RAC1_NET_AUTO_AT=<game frame>        the game frame the lobby opens at (default 300): the game runs offline before it,
//                                        so RAC1_GOTO can bring both runs to the same level first; from it the game frames
//                                        hold until the session starts
//   RAC1_NET_AUTO_PLAYERS=<n>            the host starts once n players are in and ready (default 2)
//   RAC1_NET_AUTO_DRIVER=host|copilot|heroes  the lobby's Driver (default host; heroes: two heroes, dev_multi_hero.h)
// Every machine marks itself ready at once. `[net]` lines on stdout: the lobby's steps, the play's phases, the state
// transfer, then every 600 game frames the tick, the frames held and the desyncs. With RAC1_RAMHASH on both runs,
// tools/net/ramhash_diff.py compares them frame by frame from the start.
// Called by dev_net_game_frame before each game frame: false holds the frame (the lobby not started yet).
bool dev_net_auto_frame(unsigned long long game_frame);
}  // namespace rac1::devtools
