// The Skins page of Options (docs/options-ui.md): who wears what (game/render/skins.h). In the main menu's Options one row
// a player of this machine, 1 to 4; in the pause menu's the row of the player whose menu it is, with Ratchet beside it
// wearing the choice. A choice is worn at once, saved, and told to a network game. No page without skins, nor with the
// enhancements off.
#pragma once

#include <game/enhance/graphics.h>

#include <cstdint>

namespace rac1 {

// orig: (none) — enhancement: the page made in EE RAM, its parent page `parent`; `front`: the main menu's. 0: no page
uint32_t skins_page_install(uint32_t parent, bool front);
// orig: (none) — enhancement: the page, 0 when not made
uint32_t skins_page();
// orig: (none) — enhancement: the texts of the page's entry in the Options lists
int32_t skins_title_text();
int32_t skins_help_text();
// orig: (none) — enhancement: one of the page's texts by id (0: not one of them)
uint32_t skins_text(int32_t id);
// orig: (none) — enhancement: a settings widget stepped `byte`: true when it is a row of this page (the choice stepped)
bool skins_setting_changed(uint32_t byte);
// orig: (none) — enhancement: the page's settings widget, each frame: left / right step the selected row (true: done)
bool skins_settings_dpad(uint32_t w, uint32_t e, uint32_t pressed);
// orig: (none) — enhancement: the page's rows as the grid menus draw them
GraphicsRows skins_rows();
// orig: (none) — enhancement: the widget with Ratchet, 0 when the page has none (the main menu's: no level, no Ratchet)
uint32_t skins_preview();
// orig: (none) — enhancement: a function of that widget called (`fn` its address): true when it is one, `r` its result
bool skins_widget_call(uint32_t fn, uint32_t w, int32_t& r);

}  // namespace rac1
