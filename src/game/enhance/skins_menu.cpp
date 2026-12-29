// The Skins page (see skins_menu.h). Not a port: everything here is new, made as the Mods page (mods_menu.cpp): a copy of
// the Camera page (0x1b5a60) with its settings widget (0x27ef00 / 0x27f0a8) and a copy of the Options help label
// (0x1b4b68). The pause menu's stands in the Options page's own boxes, Ratchet in the one of its picture: a widget of ours,
// the game's hero panel (0x1b2e98, menu_hero_focus_in 0x281d10) without what it does to the weapons. The main menu's has
// eight rows, in the tall box of page 0x1b6678.
//
// EE RAM block SKN (0xd9000..0xda000), in the PS2 kernel's first megabyte: nothing of the game or the runtime lives there.
// The page keeps nothing of its own on the host: the choices are skins.h's.
#include <game/enhance/skins_menu.h>
#include <game/enhance/ee_text.h>  // (the menus' strings as the PS2's bytes)

#include <game/camera/cameras.h>
#include <game/enhance/advanced.h>
#include <game/net/players.h>
#include <game/ovl/moby_pass.h>
#include <game/enhance/voice_language.h>  // (pages_language)
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/pause_menu.h>
#include <game/ovl/pause_menu_pages.h>
#include <game/render/skins.h>

#include <algorithm>
#include <string>

namespace rac1 {

namespace {
constexpr uint32_t SKN = 0x000d9000u;
constexpr uint32_t PAGE = SKN;                 // the page (a copy of Camera's)
constexpr uint32_t TITLE = SKN + 0x90;         // its title (a copy of Camera's label)
constexpr uint32_t ROWS_WIDGET = SKN + 0xe0;   // its settings widget (a copy of Camera's)
constexpr uint32_t HELP_WIDGET = SKN + 0x130;  // its help label (a copy of Options')
constexpr uint32_t STEPS = SKN + 0x180;        // the rows' step bytes (the settings widget writes them)
constexpr uint32_t ROW_HELP = SKN + 0x190;     // the help label's texts, one per row
constexpr uint32_t PREVIEW = SKN + 0x1c0;      // the widget with Ratchet (0xc0 bytes: +0x44 his moby)
constexpr uint32_t ROWS = SKN + 0x300;         // the settings widget's rows (0x18 bytes, ended by text 0)
constexpr uint32_t STRINGS = SKN + 0x400;      // the texts, made at each lookup

// The preview's functions: addresses nothing else has, answered by skins_widget_call
constexpr uint32_t F_UPDATE = SKN + 0xff0, F_DRAW = SKN + 0xff4, F_IN = SKN + 0xff8, F_OUT = SKN + 0xffc;

// The game's data the page is made from (Veldin's addresses, relocated: also in the boot module)
constexpr OvConst<0x001b4950u> OPTIONS_PAGE{};
constexpr OvConst<0x001b4b68u> OPTIONS_HELP{};
constexpr OvConst<0x001b5a60u> CAMERA_PAGE{};
constexpr OvConst<0x001b5ae8u> CAMERA_TITLE{};
constexpr OvConst<0x001b5ba0u> CAMERA_SETTINGS{};
constexpr OvConst<0x001b6678u> TALL_PAGE{};  // its slot 3 box: the Graphics page's settings box
constexpr float PI_F = 3.14159274f;

constexpr int PLAYERS = 4, ROW_COUNT = PLAYERS * 2;
static_assert(STEPS + ROW_COUNT <= ROW_HELP && ROW_HELP + ROW_COUNT * 4 <= PREVIEW);
static_assert(ROWS + (ROW_COUNT + 1) * 0x18 <= STRINGS);

// The texts' ids: 0x7d40..0x7d52, past the Mods page's (0x7d00..0x7d16) and below the level slots' 0x7dc0
constexpr int32_t TEXT_FIRST = 0x7d40;
enum : int32_t { I_TITLE, I_OPTIONS_HELP, I_NAME, I_VALUE = I_NAME + PLAYERS, I_HELP = I_VALUE + PLAYERS,
                 I_EXTRA_NAME, I_EXTRA_VALUE = I_EXTRA_NAME + PLAYERS, I_COUNT = I_EXTRA_VALUE + PLAYERS };
constexpr uint32_t STRING_SIZE = 0x98;
static_assert(TEXT_FIRST + I_COUNT <= 0x7dc0);
static_assert(STRINGS + STRING_SIZE * I_COUNT <= F_UPDATE, "the Skins page's texts end before its functions' addresses");

enum : int32_t { T_TITLE, T_OPTIONS_HELP, T_PLAYER, T_CLANK_HELP, T_AUTO, T_ORIGINAL, T_BY, T_AUTO_HELP, T_ORIGINAL_HELP, T_MISSING, T_COUNT };
// per language (0x15ed88: 0 and 1 English, 2 French, 3 German, 4 Spanish, 5 Italian); accents in the font's codes
constexpr const char* TEXTS[5][T_COUNT] = {
    {"Skins", "Choose looks for Ratchet and Clank", "Player", "Clank in his original colours.", "Automatic", "Original", "by",
     "The original alone, a skin of your own in multiplayer.", "Ratchet as the game made him.", "This skin is not here: the original is worn."},
    {"Skins", "Les tenues de Ratchet et Clank", "Joueur", "Les couleurs d'origine de Clank.", "Automatique", "Original", "par",
     "L'original en solo, un skin \x85 vous en multijoueur.", "Ratchet tel que le jeu l'a fait.", "Ce skin n'est pas l\x85 : l'original est port\x8c."},
    {"Skins", "Skins von Ratchet und Clank", "Spieler", "Clank in seinen Originalfarben.", "Automatisch", "Original", "von",
     "Allein das Original, im Mehrspieler ein eigener Skin.", "Ratchet, wie das Spiel ihn gemacht hat.", "Dieser Skin fehlt: es bleibt das Original."},
    {"Skins", "El aspecto de Ratchet y Clank", "Jugador", "Clank con sus colores originales.", "Autom\x84tico", "Original", "de",
     "El original a solas, un skin propio en multijugador.", "Ratchet tal como lo hizo el juego.", "Este skin no est\x84: se lleva el original."},
    {"Skin", "L'aspetto di Ratchet e Clank", "Giocatore", "Clank con i colori originali.", "Automatica", "Originale", "di",
     "Da soli l'originale, in multigiocatore una skin tua.", "Ratchet come l'ha fatto il gioco.", "Questa skin non c'\x8d: resta l'originale."},
};
const char* word(int32_t t) {
    const uint32_t l = pages_language();
    return TEXTS[l >= 2 && l <= 5 ? l - 1 : 0][t];
}

bool g_built = false, g_front = false;

// orig: (none) — enhancement: how many rows, and the player row `row` is of: in the pause menu a split screen's player whose
// menu it is, else this machine's own (its choices' first, whatever its number is in a network game)
int row_count() { return g_front ? ROW_COUNT : 2; }
int row_player(int row) { return g_front ? row / 2 + 1 : mp::players_local_count() >= 2 ? mp::players_menu_player() : 1; }

// orig: (none) — enhancement: a skin's text in the game's font: printable ASCII only (others '?')
std::string font_safe(const std::string& s) {
    std::string out;
    for (const char c : s) out += c >= 0x20 && c < 0x7f ? c : '?';
    return out;
}

skins::Character character(int row) { return row % 2 ? skins::Character::Clank : skins::Character::Ratchet; }

// A row indexes only its character's catalog. Index 1 is Original for both.
// Index 0 is Automatic, available only to Ratchet.
int value_of(int row) {
    const auto c = character(row);
    const auto id = skins::choice(row_player(row), c);
    if (id.empty()) return c == skins::Character::Clank ? 1 : 0;
    if (id == "original") return 1;
    const auto& slots = skins::slots(c);
    for (size_t i = 0; i < slots.size(); ++i)
        if (skins::info(slots[i]).id == id) return static_cast<int>(i) + 2;
    return -1;
}
skins::Info skin_info(int row, int value) {
    return skins::info(skins::slots(character(row))[static_cast<size_t>(value - 2)]);
}
std::string value_text(int row) {
    const int v = value_of(row);
    if (v < 0) return font_safe(skins::choice(row_player(row), character(row)));
    return v == 0 ? word(T_AUTO) : v == 1 ? word(T_ORIGINAL) : font_safe(skin_info(row, v).name);
}
std::string help_text(int row) {
    const int v = value_of(row);
    if (v < 0) return word(T_MISSING);
    if (v == 0) return word(T_AUTO_HELP);
    if (v == 1) return word(row % 2 ? T_CLANK_HELP : T_ORIGINAL_HELP);
    const auto s = skin_info(row, v);
    return font_safe(s.name) + (s.author.empty() ? "" : std::string(" ") + word(T_BY) + " " + font_safe(s.author));
}
std::string name_text(int row) {
    const std::string prefix = g_front ? std::string(word(T_PLAYER)) + " " + std::to_string(row_player(row)) + "  " : "";
    return prefix + (row % 2 ? "Clank" : "Ratchet");
}

void row_step(int row, int dir) {
    if (row < 0 || row >= row_count()) return;
    const auto c = character(row);
    const int first = c == skins::Character::Clank ? 1 : 0;
    const int n = static_cast<int>(skins::slots(c).size()) + 2 - first;
    const int v = first + (std::max(value_of(row) - first, 0) + dir + n) % n;
    skins::choose(row_player(row), c, v < 2 ? (v == 1 && first == 0 ? "original" : "") : skin_info(row, v).id);
}

// orig: (none) — enhancement: n bytes (a multiple of 4) copied in EE RAM
void ee_copy(uint32_t dst, uint32_t src, uint32_t n) {
    for (uint32_t i = 0; i < n; i += 4) sw(dst + i, lwu(src + i));
}
void slot_replace(uint32_t from, uint32_t to) {
    for (uint32_t i = 0; i < 14; ++i)
        if (lwu(PAGE + 0x44 + i * 4) == from) sw(PAGE + 0x44 + i * 4, to);
}

// The two preview models share a panel. Draw only the selected character.
void preview_in(uint32_t w) {
    // Activate the second row on focus. Unopened pause pages keep their original
    // EE layout, including the zero terminator, on every game frame.
    sw(ROWS + 0x18, TEXT_FIRST + I_NAME + 1);
    const uint32_t clank = menu_moby_spawn(0x259);
    sw(w + 0x48, clank);
    if (clank) {
        sh(clank + 0x34, 0);
        swc1(clank + 0x10, camera_view().position.x + 1.4f);
        swc1(clank + 0x14, camera_view().position.y);
        swc1(clank + 0x18, camera_view().position.z - 0.08f);
        swc1(clank + 0x48, 0.0f);
        sw(clank + 0x74, OVF(0x002827a8));
        moby_update_transform(clank);
    }
    sw(w + 0x44, 0);
    const uint32_t m = menu_moby_spawn(0);
    if (m == 0) return;
    sw(w + 0x44, m);
    sh(m + 0x34, 0);
    const uint32_t d = lwu(m + 0x78);
    swc1(m + 0x10, camera_view().position.x + 2.5f);
    swc1(m + 0x14, camera_view().position.y);
    swc1(m + 0x18, camera_view().position.z - 0.65f);
    swc1(m + 0x48, PI_F);
    sw(m + 0x74, OVF(0x002827a8));  // (an empty update: his animation is the menu's own)
    sw(d, w);
    sw(d + 4, 0);
    sw(d + 8, 0);
    mem_fill32(OV(0x0017c340), 0, 0x40);
    hero_model_setup(m);
}
}  // namespace

// orig: (none) — enhancement (skins_menu.h)
uint32_t skins_page_install(uint32_t parent, bool front) {
    g_built = false;
    g_front = front;
    if (g_advanced_disabled || !skins::on()) return 0;
    ee_copy(PAGE, CAMERA_PAGE, 0x84);
    ee_copy(TITLE, CAMERA_TITLE, 0x50);
    ee_copy(ROWS_WIDGET, CAMERA_SETTINGS, 0x50);
    ee_copy(HELP_WIDGET, OPTIONS_HELP, 0x50);
    sw(TITLE + 0x34, static_cast<uint32_t>(TEXT_FIRST + I_TITLE));
    const int capacity = front ? ROW_COUNT : PLAYERS;
    for (int i = 0; i < capacity; ++i) {
        const int offset = i < PLAYERS ? i : i - PLAYERS + I_EXTRA_NAME - I_NAME;
        const uint32_t row = ROWS + static_cast<uint32_t>(i) * 0x18, value = static_cast<uint32_t>(TEXT_FIRST + I_VALUE + offset);
        // The pause preview names row 1 on focus, before either menu reads
        // the list. Keep the old terminator until then for the gameplay RAM trace.
        const bool shown = front || i == 0;
        sw(row, shown ? static_cast<uint32_t>(TEXT_FIRST + I_NAME + offset) : 0u);
        sw(row + 4, STEPS + static_cast<uint32_t>(i));
        sw(row + 8, value);  // (two values, both the value's text: cross steps the byte, skins_setting_changed acts)
        sw(row + 0xc, value);
        sw(row + 0x10, 0);
        sw(row + 0x14, 0);
        sb(STEPS + static_cast<uint32_t>(i), 0);
        sw(ROW_HELP + static_cast<uint32_t>(i) * 4, static_cast<uint32_t>(TEXT_FIRST + I_HELP));
    }
    for (uint32_t i = 0; i < 0x18; i += 4) sw(ROWS + static_cast<uint32_t>(capacity) * 0x18 + i, 0);
    sw(ROWS_WIDGET + 0x34, ROWS);
    sw(ROWS_WIDGET + 0x38, 0);
    sw(ROWS_WIDGET + 0x40, 0);
    // the help label: the focused widget's +0x40 (the selection, mirrored) as the index into its texts (flag 0x80), in the
    // Options page's help box (slot 1)
    sw(HELP_WIDGET + 0x30, 0x80);
    sw(HELP_WIDGET + 0x34, ROW_HELP);
    sw(PAGE + 0x38, parent);
    sw(PAGE + 0x40, ROWS_WIDGET);
    slot_replace(CAMERA_TITLE, TITLE);
    slot_replace(CAMERA_SETTINGS, ROWS_WIDGET);
    sw(PAGE + 4, lwu(OPTIONS_PAGE + 4));
    sw(PAGE + 0x44 + 4, HELP_WIDGET);
    sw(PAGE + 0x80, 0);
    if (front) {
        sw(PAGE + 0xc, lwu(TALL_PAGE + 0xc));
    } else {  // (Ratchet in the box of the Options page's picture, slot 2, the row in its list's)
        ee_zero(PREVIEW, 0xc0);
        sw(PREVIEW, F_UPDATE);
        sw(PREVIEW + 4, F_DRAW);
        sw(PREVIEW + 8, F_IN);
        sw(PREVIEW + 0xc, F_OUT);
        sw(PREVIEW + 0x10, 2);  // (drawn in the menu mobys' pass)
        for (uint32_t s = 0; s < 4; ++s) sw(PAGE + s * 4, lwu(OPTIONS_PAGE + s * 4));
        sw(PAGE + 0x44 + 8, PREVIEW);
    }
    g_built = true;
    return PAGE;
}

// orig: (none) — enhancement (skins_menu.h)
uint32_t skins_page() { return g_built ? PAGE : 0; }
// orig: (none) — enhancement (skins_menu.h)
int32_t skins_title_text() { return TEXT_FIRST + I_TITLE; }
// orig: (none) — enhancement (skins_menu.h)
int32_t skins_help_text() { return TEXT_FIRST + I_OPTIONS_HELP; }

// orig: (none) — enhancement (skins_menu.h)
uint32_t skins_text(int32_t id) {
    const int32_t i = id - TEXT_FIRST;
    if (i < 0 || i >= I_COUNT || !g_built) return 0;
    const std::string s = i == I_TITLE          ? word(T_TITLE)
                          : i == I_OPTIONS_HELP ? word(T_OPTIONS_HELP)
                          : i >= I_EXTRA_VALUE  ? value_text(PLAYERS + i - I_EXTRA_VALUE)
                          : i >= I_EXTRA_NAME   ? name_text(PLAYERS + i - I_EXTRA_NAME)
                          : i < I_VALUE         ? name_text(i - I_NAME)
                          : i < I_HELP          ? value_text(i - I_VALUE)
                                                : help_text(lw(ROWS_WIDGET + 0x38));
    return ee_put_text(STRINGS + STRING_SIZE * static_cast<uint32_t>(i), s, STRING_SIZE);
}

// orig: (none) — enhancement (skins_menu.h)
bool skins_setting_changed(uint32_t byte) {
    if (!g_built || byte < STEPS || byte >= STEPS + static_cast<uint32_t>(row_count())) return false;
    sb(byte, 0);
    row_step(static_cast<int>(byte - STEPS), 1);
    return true;
}

// orig: (none) — enhancement (skins_menu.h)
bool skins_settings_dpad(uint32_t w, uint32_t e, uint32_t pressed) {
    if (!g_built || w != ROWS_WIDGET) return false;
    sw(w + 0x40, lwu(w + 0x38));  // (the help label's index)
    const uint32_t b = lwu(e + 4);
    if ((pressed & 0xa000u) == 0 || b < STEPS || b >= STEPS + static_cast<uint32_t>(row_count())) return false;
    row_step(static_cast<int>(b - STEPS), (pressed & 0x8000u) != 0 ? -1 : 1);
    return true;
}

// orig: (none) — enhancement (skins_menu.h)
GraphicsRows skins_rows() {
    GraphicsRows out;
    out.widget = ROWS_WIDGET;
    out.selected = lw(ROWS_WIDGET + 0x38);
    out.total = row_count();
    out.title = word(T_TITLE);
    out.help = help_text(out.selected);
    for (int i = 0; i < out.total; ++i) out.lines.push_back({name_text(i), value_text(i), false, -1});
    return out;
}

// orig: (none) — enhancement (skins_menu.h)
uint32_t skins_preview() { return g_built && !g_front ? PREVIEW : 0; }

// orig: (none) — enhancement (skins_menu.h)
bool skins_widget_call(uint32_t fn, uint32_t w, int32_t& r) {
    if (fn < F_UPDATE || fn > F_OUT) return false;
    r = 0;
    if (fn == F_IN) {
        preview_in(w);
    } else if (fn == F_OUT) {
        sw(w + 0x44, static_cast<uint32_t>(menu_moby_free(lwu(w + 0x44))));
        sw(w + 0x48, static_cast<uint32_t>(menu_moby_free(lwu(w + 0x48))));
    } else if (fn == F_DRAW) {
        const uint32_t m = lwu(w + (lw(ROWS_WIDGET + 0x38) == 1 ? 0x48u : 0x44u));
        if (m) moby_draw_list(m, 1);
        r = 4;  // (as the hero panel's: the texture's middle, in the box's shape)
    }
    return true;
}

}  // namespace rac1
