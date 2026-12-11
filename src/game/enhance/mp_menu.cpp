// Multiplayer in the game's own menus (see mp_menu.h; docs/multiplayer-menus.md 6). G4: the pause menu's Options list gets a
// "Multiplayer" entry (after Advanced) opening a page of ours: a copy of the Options page (title, help label, picture,
// list), as New Game's windows are made (graphics.cpp window_build), whose list is
//   - on the host's machine or alone: Off / Open: together / Open: free, the current one selected; cross on one gives the
//     choice to the multiplayer code (MpMenuHooks::choose) and goes back to Options;
//   - on a guest's: Leave alone (only the host opens or closes the game; a guest leaves and joins again).
// The list's entries follow the state while the page is shown (mp_menu_list_frame, at the list's update).
//
// Only with the multiplayer code built in (RAC1_NET_LOBBY: its hooks set) and the enhancements on; never in the main menu
// (the boot module: G1 is its Multiplayer button).
//
// EE RAM block MPM (0xde000..0xdf000): below the level mods' block (0xdf000, leveldata.cpp), in the PS2 kernel's first
// megabyte, where nothing of the game or the runtime lives (0x80000..0xdf000 is unused: docs/multiplayer-menus.md 6).
#include <game/enhance/mp_menu.h>

#include <game/enhance/advanced.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

#include <cstdio>
#include <cstring>

namespace rac1 {

namespace {
MpMenuHooks g_hooks;

constexpr uint32_t MPM = 0x000de000u;
constexpr uint32_t PAGE = MPM;                // the page (a copy of Options')
constexpr uint32_t PTITLE = PAGE + 0x90;      // its title (a copy of Options')
constexpr uint32_t PLIST = PAGE + 0xe0;       // its list
constexpr uint32_t PLABEL = PAGE + 0x130;     // its help label
constexpr uint32_t PPICTURE = PAGE + 0x180;   // its picture
constexpr uint32_t ENTRIES = MPM + 0x200;     // the list's entries (0xc each, ended by text 0): at most 3
constexpr uint32_t HELPS = MPM + 0x240;       // the help label's texts, one per entry
constexpr uint32_t PICTURES = MPM + 0x260;    // the picture's images (sector, count), one per entry
constexpr uint32_t STRINGS = MPM + 0x400;     // the texts, made at each lookup
constexpr uint32_t STRING_SIZE = 0x100;
static_assert(PPICTURE + 0x50 <= ENTRIES && ENTRIES + 4 * 0xc <= HELPS && HELPS + 4 * 4 <= PICTURES && PICTURES + 4 * 8 <= STRINGS,
              "the page's blocks do not overlap");

constexpr OvConst<0x001b4950u> OPTIONS_PAGE{};
constexpr OvConst<0x001b4af8u> OPTIONS_LIST{};
constexpr OvConst<0x001b4a30u> OPTIONS_PICTURE{};
constexpr uint32_t LANGUAGE = 0x0015ed88u;
constexpr uint32_t PICTURE_SECTOR = 0xadf00000u;  // (advanced.cpp's: our pictures; 0 the "PC+" placeholder)

// The texts: ids 0x7900.. (free: below the quick rings' 0x7a00)
constexpr int32_t TEXT_FIRST = 0x7900;
enum : int32_t {
    I_ENTRY, I_ENTRY_HELP, I_TITLE, I_OFF, I_TOGETHER, I_FREE, I_LEAVE, I_HELP_OFF, I_HELP_TOGETHER, I_HELP_FREE, I_HELP_LEAVE, I_COUNT
};
static_assert(STRINGS + I_COUNT * STRING_SIZE <= MPM + 0x1000, "the texts end where the block does");
static_assert(TEXT_FIRST + I_COUNT <= 0x7a00, "the text ids end where the quick rings' begin");
// per language (0x15ed88: 0 English, 2 French, 3 German, 4 Spanish, 5 Italian)
constexpr const char* TEXTS[5][I_COUNT] = {
    {"Multiplayer", "Open this game to friends, or close it", "Multiplayer", "Off", "Open: together", "Open: free",
     "Leave", "Nobody can join. Players already here go on alone.",
     "Friends join this game: one world, everything shared but health.",
     "Friends join with their own game: progress shared, each on any planet.",
     "Leave the host's game and go on alone. Only the host opens or closes it."},
    {"Multijoueur", "Ouvrir cette partie aux amis, ou la fermer", "Multijoueur", "Ferme", "Ouvert : ensemble",
     "Ouvert : libre", "Quitter", "Personne ne peut rejoindre. Les joueurs deja la continuent seuls.",
     "Les amis rejoignent cette partie : un seul monde, tout partage sauf la sante.",
     "Les amis rejoignent avec leur partie : progression partagee, chacun sur sa planete.",
     "Quitter la partie de l'hote et continuer seul. Seul l'hote l'ouvre ou la ferme."},
    {"Mehrspieler", "Dieses Spiel fuer Freunde oeffnen oder schliessen", "Mehrspieler", "Aus", "Offen: zusammen",
     "Offen: frei", "Verlassen", "Niemand kann beitreten. Wer schon da ist, spielt allein weiter.",
     "Freunde treten diesem Spiel bei: eine Welt, alles geteilt ausser Gesundheit.",
     "Freunde treten mit ihrem Spiel bei: Fortschritt geteilt, jeder auf jedem Planeten.",
     "Das Spiel des Hosts verlassen und allein weiterspielen. Nur der Host oeffnet oder schliesst es."},
    {"Multijugador", "Abrir esta partida a amigos, o cerrarla", "Multijugador", "Cerrada", "Abierta: juntos",
     "Abierta: libre", "Salir", "Nadie puede unirse. Los que ya estan siguen solos.",
     "Los amigos se unen a esta partida: un mundo, todo compartido menos la salud.",
     "Los amigos se unen con su partida: progreso compartido, cada uno en cualquier planeta.",
     "Salir de la partida del anfitrion y seguir solo. Solo el anfitrion la abre o la cierra."},
    {"Multigiocatore", "Apri questa partita agli amici, o chiudila", "Multigiocatore", "Chiusa", "Aperta: insieme",
     "Aperta: libera", "Esci", "Nessuno puo entrare. Chi c'e gia continua da solo.",
     "Gli amici entrano in questa partita: un mondo, tutto condiviso tranne la salute.",
     "Gli amici entrano con la loro partita: progressi condivisi, ognuno su qualsiasi pianeta.",
     "Esci dalla partita dell'host e continua da solo. Solo l'host la apre o la chiude."},
};

bool g_built = false;
int32_t g_shown = -1;  // the state the list's entries were made for (-1 none yet)

// orig: (none) — enhancement: n bytes (a multiple of 4) copied in EE RAM
void ee_copy(uint32_t dst, uint32_t src, uint32_t n) {
    for (uint32_t i = 0; i < n; i += 4) sw(dst + i, lwu(src + i));
}
// orig: (helper) every slot of page `p` holding `from` made `to`
void slot_replace(uint32_t p, uint32_t from, uint32_t to) {
    for (uint32_t i = 0; i < 14; ++i)
        if (lwu(p + 0x44 + i * 4) == from) sw(p + 0x44 + i * 4, to);
}

// orig: (none) — enhancement: the list's entries for state `st`: the host's three, or a guest's Leave; the current state
// selected
void entries_make(MpMenuState st) {
    const uint32_t tmpl = lwu(OPTIONS_LIST + 0x34);  // (an Options entry: its flags)
    int32_t names[3], helps[3], n = 0;
    if (st == MpMenuState::kGuest) {
        names[n] = I_LEAVE, helps[n++] = I_HELP_LEAVE;
    } else {
        names[n] = I_OFF, helps[n++] = I_HELP_OFF;
        names[n] = I_TOGETHER, helps[n++] = I_HELP_TOGETHER;
        names[n] = I_FREE, helps[n++] = I_HELP_FREE;
    }
    for (int32_t i = 0; i < n; ++i) {
        const uint32_t e = ENTRIES + static_cast<uint32_t>(i) * 0xc;
        if (tmpl != 0) ee_copy(e, tmpl, 0xc);
        sh(e, static_cast<uint32_t>(TEXT_FIRST + names[i]));
        sh(e + 2, 3);  // action 3: a page, Options (mp_menu_choice acts first)
        sw(e + 4, OPTIONS_PAGE);
        sh(e + 8, 0);
        sh(e + 0xa, 0);
        sw(HELPS + static_cast<uint32_t>(i) * 4, static_cast<uint32_t>(TEXT_FIRST + helps[i]));
        sw(PICTURES + static_cast<uint32_t>(i) * 8, PICTURE_SECTOR);
        sw(PICTURES + static_cast<uint32_t>(i) * 8 + 4, 1);
    }
    for (uint32_t i = 0; i < 0xc; i += 4) sw(ENTRIES + static_cast<uint32_t>(n) * 0xc + i, 0);
    sw(HELPS + static_cast<uint32_t>(n) * 4, 0);
    sw(PLIST + 0x40, st == MpMenuState::kGuest ? 0u : static_cast<uint32_t>(st));
    g_shown = static_cast<int32_t>(st);
}
}  // namespace

void mp_menu_set_hooks(const MpMenuHooks& h) { g_hooks = h; }
bool mp_menu_available() { return g_hooks.state != nullptr && g_hooks.choose != nullptr; }

// orig: (none) — enhancement: the pause menu's Multiplayer page built (advanced_menu_install, the pause menu's alone), its
// parent `parent` (the Options page); its address, 0 when there is none (no multiplayer, the enhancements off)
uint32_t mp_menu_pause_install(uint32_t parent) {
    g_built = false;
    if (g_advanced_disabled || !mp_menu_available()) return 0;
    const uint32_t opt = OPTIONS_PAGE;
    const uint32_t title = lwu(opt + 0x44), label = lwu(opt + 0x48), picture = lwu(opt + 0x4c), list = lwu(opt + 0x50);
    if (title == 0 || label == 0 || picture == 0 || list == 0) return 0;
    ee_copy(PAGE, opt, 0x84);
    ee_copy(PTITLE, title, 0x50);
    ee_copy(PLABEL, label, 0x50);
    ee_copy(PPICTURE, picture, 0x50);
    ee_copy(PLIST, list, 0x50);
    sw(PTITLE + 0x34, static_cast<uint32_t>(TEXT_FIRST + I_TITLE));
    entries_make(g_hooks.state());
    sw(PLIST + 0x34, ENTRIES);
    sw(PLIST + 0x38, 0);
    sw(PLIST + 0x3c, 0);
    sw(PLABEL + 0x34, HELPS);
    sw(PPICTURE + 0x30, PICTURES);
    sw(PAGE + 0x38, parent);
    sw(PAGE + 0x40, PLIST);
    slot_replace(PAGE, title, PTITLE);
    slot_replace(PAGE, label, PLABEL);
    slot_replace(PAGE, picture, PPICTURE);
    slot_replace(PAGE, list, PLIST);
    sw(PAGE + 0x80, 0);
    if (!g_built) std::printf("[mp] pause menu: the Multiplayer page built\n");
    g_built = true;
    return PAGE;
}

// orig: (none) — enhancement: the page's address once built (graphics_menu_back: leaving it, the parent's boxes), else 0
uint32_t mp_menu_page() { return g_built ? PAGE : 0; }

// orig: (none) — enhancement: the Options list's entry (its text, help text), for advanced.cpp's list
int32_t mp_menu_entry_text() { return TEXT_FIRST + I_ENTRY; }
int32_t mp_menu_entry_help() { return TEXT_FIRST + I_ENTRY_HELP; }

// orig: (none) — enhancement: the list `w`'s update starts (menu_button_update): ours made again when the state changed
// (a guest joined, the game closed) while it is shown
void mp_menu_list_frame(uint32_t w) {
    if (!g_built || w != PLIST || !mp_menu_available()) return;
    const MpMenuState st = g_hooks.state();
    if (static_cast<int32_t>(st) != g_shown) entries_make(st);
}

// orig: (none) — enhancement: the list `w` runs its entry's action 3 (menu_button_update): ours gives the choice to the
// multiplayer code (then the entry's page, Options, is opened as for any action 3); true for our list
bool mp_menu_choice(uint32_t w) {
    if (!g_built || w != PLIST || !mp_menu_available()) return false;
    const int32_t sel = lw(PLIST + 0x40);
    const int32_t choice = g_shown == static_cast<int32_t>(MpMenuState::kGuest) ? 3 : sel;
    static constexpr const char* NAMES[] = {"Off", "Open: together", "Open: free", "Leave"};
    std::printf("[mp] pause menu: Multiplayer %s chosen\n", NAMES[choice >= 0 && choice <= 3 ? choice : 0]);
    std::fflush(stdout);
    g_hooks.choose(choice);
    g_shown = -1;  // (made again at the next showing, from the state then)
    return true;
}

// orig: (none) — enhancement: a text of ours (ids 0x7900..), 0 for others
uint32_t mp_menu_text(int32_t id) {
    if (id < TEXT_FIRST || id >= TEXT_FIRST + I_COUNT) return 0;
    const char* const* t = TEXTS[0];
    switch (lwu(LANGUAGE)) {
        case 2: t = TEXTS[1]; break;
        case 3: t = TEXTS[2]; break;
        case 4: t = TEXTS[3]; break;
        case 5: t = TEXTS[4]; break;
        default: break;
    }
    const uint32_t k = static_cast<uint32_t>(id - TEXT_FIRST);
    char* p = static_cast<char*>(ee_ram_ptr(STRINGS + k * STRING_SIZE));
    std::strncpy(p, t[k], STRING_SIZE - 1);
    p[STRING_SIZE - 1] = 0;
    return STRINGS + k * STRING_SIZE;
}

}  // namespace rac1
