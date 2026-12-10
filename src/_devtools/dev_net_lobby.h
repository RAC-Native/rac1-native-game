#pragma once
// src/_devtools/dev_net_lobby.h - testing: the debug menu's Online tab, a bare ImGui page over rac-engine's
// rac::net::LobbyModel (rac-engine docs/online-ui.md), to try hosting, joining by code or on the LAN, the lobby's rows,
// local players, the lobby options and the start on two PCs before any game menu exists. Openly invented (ADR 0003).
//
// Compiled only with -DRAC1_NET_LOBBY=ON and an engine that has the module net (rac-engine's branch `net`, given with
// -DRAC_ENGINE_DIR=<checkout>): the submodule's engine-1.0 has none. A default build has neither this file's code nor the
// module, so it is unchanged.
//
// What it does not do yet: drive the game. Once the host starts, both machines show "running" and keep the session alive;
// rac1 driving rac::net::Lockstep / Rollback comes later (rac-engine docs/online.md 9.16, docs/rollback-state.md).
//
// RAC1_NET_RELAY=<host[:port]>: the relay used for codes (no project relay exists yet; `rac-net-server --relay` runs one).
// RAC1_NET_NAME=<name>: the player's name (default the OS user's).
namespace rac1::devtools {
// once per host frame (dev_menu_poll calls it): the lobby's update, so the session lives with the menu closed
void dev_net_lobby_frame();
// the tab's contents (inside the debug menu's window)
void tab_online();
}  // namespace rac1::devtools
