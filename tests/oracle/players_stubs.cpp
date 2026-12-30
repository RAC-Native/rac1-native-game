// The offline oracle has a single player and no input or network session.
// Only this test executable links these answers.
#include <game/net/players.h>
#include <game/hero/hero.h>
#include <game/ovl/ovl_reloc.h>
#include <rac/ps2/ee_memory.h>

namespace rac1::mp {
bool players_on() { return false; }
bool players_quick_open() { return false; }
int players_local_count() { return 0; }
int players_in_place() { return 1; }
int players_menu_player() { return 1; }
int players_pad_player() { return 1; }
int players_hero_number(uint32_t moby) { return moby && moby == ee_read<uint32_t>(OV(0x0015ffd8)) ? 1 : 0; }
int players_active_hero(uint32_t moby) { return moby && hero_view().moby == moby ? 1 : 0; }
int players_other_in_form(int) { return 0; }
int players_weapon_holder(int, bool) { return 0; }
void players_ammo_save_clamp(uint32_t, uint32_t, uint8_t*) {}
}  // namespace rac1::mp
