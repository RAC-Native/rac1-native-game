// The "Advanced" options page (see advanced.h). Not a port: everything here is new, written on
// top of the original's menu data so that the page looks
// and behaves like the game's own pages. It is a copy of the Camera page (0x1b5a60): its title
// label and its "settings" widget (0x27ef00 / 0x27f0a8: rows of a name, the byte it sets and up
// to 4 value texts; cross cycles the byte), with our rows.
//
// To add a setting: a byte in SETTINGS, its texts in TEXTS, a row in SETTINGS_ROWS, and read the
// byte where the game should change.
//
// The block ADV (EE RAM 0xf0000..0xf2000) is in the PS2 kernel's first megabyte: the port's
// kernel is the host's, so nothing of the game or the runtime lives there. Its second half (0xf1000..) is the Bug Fixes
// page's (bug_fixes.cpp).
#include <any>
#include <game/enhance/ee_text.h>  // (the menus' strings as the PS2's bytes)
#include <array>
#include <game/hero/hero.h>
#include <game/hero/inventory.h>
#include <game/collision/collision.h>
#include <game/enhance/options_ui.hpp>
#include <game/enhance/advanced.h>
#include "online_options.hpp"
#include <game/lib/snd989.h>
#include <game/net/players.h>
#include <game/render/mrp_scene.h>
#include <host/level_slots.h>
#include <host/mod_code.h>
#include <host/quick_rings.h>
#include <game/enhance/quick_tap.hpp>
#include <game/enhance/bug_fixes.h>
#include <game/enhance/controls.h>
#include <game/enhance/corrected_texts.h>
#include <game/enhance/graphics.h>
#include <game/enhance/language.h>
#include <game/enhance/mods_menu.h>
#include <game/enhance/skins_menu.h>
#include <game/enhance/update_notice.h>
#include <game/enhance/vibration.h>

#include <game/ovl/player_parts.h>
#include <game/enhance/voice_language.h>  // (pages_language)
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

#include <game/lib/libmc.h>
#include <game/save/save_system.h>

#include <platform/platform.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>
#include <game/camera/cameras.h>

#include <rac/control/lock.h>
#include <rac/control/remap.h>
#include <rac/control/style.h>

namespace rac1 {

uint32_t exit_menu_text(int32_t id);  // (exit_menu.cpp's: the headers of src/game are the generated code's fingerprint)
// (mp_menu.cpp's: the pause menu's Multiplayer page, docs/multiplayer-menus.md 6, G4)
uint32_t mp_menu_pause_install(uint32_t parent);
int32_t mp_menu_entry_text();
int32_t mp_menu_entry_help();
uint32_t mp_menu_text(int32_t id);

bool g_advanced_disabled = false;
// (session_fix.h: in a session that shares the game's frames; this build's simulation base, set with it by net_play.cpp)
bool g_net_session = false;
const char* g_sim_base = "";
uint32_t g_session_fixes = 0;

// (enhancement, advanced.cpp) Options > Sound's output row with 5.1 / 7.1. The game's row is Mono / Stereo, its byte
// 0x15ede8 (the game's options, in its save; 0 mono); 5.1 and 7.1 come after Stereo: the host's choice (the audio
// device's channels, kept in the preferences), the game's byte left at Stereo, so nothing the game keeps or reads changes.
// - advanced_audio_channels: the device's channels, 2 / 6 (5.1) / 8 (7.1) (RAC1_AUDIO_CHANNELS over the preferences;
//   2 while every enhancement is off)
// - advanced_sound_output_cycle: cross on the row: the next of Mono, Stereo, 5.1, 7.1 (the game's byte 0 for Mono, 1
//   for the others; the device reopened); false while every enhancement is off (the game's own toggle then)
// - advanced_sound_output_text: the row's text when the game's byte says Stereo: "5.1" / "7.1", else `stereo_text`
int advanced_audio_channels();
bool advanced_sound_output_cycle(uint32_t mono_byte);
int32_t advanced_sound_output_text(int32_t stereo_text);
// the host's device reopened with that many channels (audio_out_set_channels, set by the host's start; none in the oracle)
void (*g_advanced_audio_reopen)(int channels) = nullptr;
// (enhancement, advanced.cpp) Options > Sound's Mix row: Original (the SPU2's 16-bit mix, its clamps) or High Precision
// (the voices, volumes, reverb and master volume mixed in float, limited at the end, the device in f32: the host's,
// runtime/iop/snd989_iop.h). Nothing the game keeps or reads changes, only the samples heard.
// - advanced_audio_hp: High Precision chosen (RAC1_AUDIO_MIX=hp / original over the preferences; Original while every
//   enhancement is off)
// - advanced_sound_mix_shown: the row is on the page (not while every enhancement is off: the game's own page)
// - advanced_sound_mix_cycle: cross / left / right on the row: the other mix (the device reopened)
// - advanced_sound_mix_text: the row's name / its value's text / its help (0, 1, 2)
bool advanced_audio_hp();
bool advanced_sound_mix_shown();
void advanced_sound_mix_cycle();
int32_t advanced_sound_mix_text(int which);
// the host's device reopened for the mix (audio_out_set_hp, set by the host's start; none in the oracle)
void (*g_advanced_audio_mix)(bool hp) = nullptr;

namespace {
constexpr uint32_t ADV = 0x000f0000u;
constexpr uint32_t SETTINGS = ADV;             // one byte per setting (the settings widget writes them)
constexpr uint32_t QS_PAUSE = SETTINGS + 0;    // the world paused while the quick select is open
constexpr uint32_t CONTROLS = SETTINGS + 1;    // 1: the modern controls (L2 aims with the strafe, R2 fires); 2: the same without the
                                               // shoulder view (#70), at the follow distance; 3: the Lock-Strafe Mode of R&C 3
                                               // and Deadlocked (rac::control::Lock, below)
constexpr uint32_t MOVEMENT = SETTINGS + 2;    // 1: the strafe with R&C 1's movement, 2: R&C 3's on-foot movement
constexpr uint32_t FADES = SETTINGS + 3;       // 1: the original's screen fades shown (0: run in one host frame)
constexpr uint32_t UPDATE_OFF = SETTINGS + 4;  // 1: no update check at start (update_notice.h)
constexpr uint32_t UPDATE_DEV = SETTINGS + 5;  // 1: the update check's development channel (the dev branch), 0 the releases
constexpr uint32_t VENDOR_ALL = SETTINGS + 6;  // 1: the Vendor's "All Ammo" entry (vendor_buy_all.h)
constexpr uint32_t VIBRATION = SETTINGS + 7;   // the controller's vibration: 0 off, 1 low, 2 high (vibration.h, #10)
constexpr uint32_t TRIGGERS = SETTINGS + 8;    // 1: a DualSense's adaptive triggers and light bar (vibration.h, #10)
constexpr uint32_t SKIP_SCENES = SETTINGS + 9; // 1: Start skips every cutscene and movie (advanced_skip_cutscenes)
constexpr uint32_t CUT_CONTENT = SETTINGS + 10; // 1: the cut content brought back (cut_content.h; global: the main menu's page)
constexpr uint32_t CORRECTED_TEXTS = SETTINGS + 11;  // 1: the later discs' corrected texts (corrected_texts.h; global)
constexpr uint32_t FIXES102 = SETTINGS + 12;  // 1: the 1.02 build's fixes, first batch (fixes102.h; global)
constexpr uint32_t GAMEPLAY102 = SETTINGS + 13;  // 1: the 1.02 build's fixes that change how the game plays (fixes102.h; global)
constexpr uint32_t QS_RINGS = SETTINGS + 14;  // 1: three quick select rings (src/host/quick_rings.h), 0 the game's one
constexpr uint32_t LOCK_BUTTONS = SETTINGS + 17;  // the Lock-Strafe Mode's: its buttons (0 R&C 3's, 1 Deadlocked's)
constexpr uint32_t LOCK_SPEED = SETTINGS + 18;    // the camera's rotation speed (0..64, the games' own scale and default 50)
constexpr uint32_t LOCK_PITCH = SETTINGS + 19;    // 1: up / down reversed
constexpr uint32_t LOCK_YAW = SETTINGS + 20;      // 1: left / right reversed
constexpr uint32_t LOCK_ASSIST = SETTINGS + 21;   // 1: the aim assist
constexpr uint32_t AIM_HEIGHT = SETTINGS + 22;    // Modern's view, higher or lower than its own: 0..15 = +0.0..+1.5, 16..20 = -0.5..-0.1
constexpr uint32_t AIM_DISTANCE_ROW = SETTINGS + 23;  // and nearer or farther: 0..6 = 3.0..6.0 by 0.5, 7 = 2.5
constexpr uint32_t AIM_SIDE = SETTINGS + 24;      // and over the shoulder, to the right: 0..3 = 0.75..1.20 by 0.15, 4..8 = 0.00..0.60
constexpr uint32_t ENTRIES = ADV + 0x680;      // the Options list's entries, ours added (0x100 before ten rows overflowed into HELP)
constexpr uint32_t HELP = ADV + 0x180;         // the Options help label's texts, ours added
constexpr uint32_t PICTURES = ADV + 0x600;     // the Options picture's images (sector, count), ours added (0x1c0 before two more rows did not fit)
constexpr uint32_t PAGE = ADV + 0x200;         // our page (a copy of Camera's)
constexpr uint32_t TITLE = ADV + 0x300;        // its title (a copy of Camera's label)
constexpr uint32_t ROWS_WIDGET = ADV + 0x380;  // its settings widget (a copy of Camera's)
constexpr uint32_t ROWS = ADV + 0x400;         // the widget's rows (0x18 bytes, ended by text 0)
constexpr uint32_t STRINGS = 0x000fb000u;      // our texts, per language (0xfb000..0xfe000: past the menus' blocks and the
                                               // Vendor's 0xfa000..0xfa100, in the same unused first megabyte; ADV + 0x800
                                               // held 21 texts at most)

// Our menu pictures: a picture table entry (sector, count) whose sector is PICTURE_SECTOR + n is
// made here instead of read from the disc (sectors that high are past the end of the disc)
constexpr uint32_t PICTURE_SECTOR = 0xadf00000u;
enum : uint32_t { PIC_PLACEHOLDER, PIC_GRAPHICS, PIC_ORIGINAL, PIC_MODERN, PIC_CONTROLS, PIC_EXPERIMENTAL, PIC_UPDATE, PIC_LANGUAGE, PIC_SKINS, PIC_COUNT };  // (graphics.cpp: 2 / 3 / 5; update_notice.cpp: 6)

// The game's data the page is made from (Veldin's addresses, relocated)
constexpr OvConst<0x001b4950u> OPTIONS_PAGE{};
constexpr OvConst<0x001b4af8u> OPTIONS_LIST{};
constexpr OvConst<0x001b4b68u> OPTIONS_HELP{};
constexpr OvConst<0x001b4a30u> OPTIONS_PICTURE{};  // its image is the list's selected entry's (+0x30)
constexpr OvConst<0x001b3a20u> HELP_PICTURE{};  // the Help menu's picture: its table's third image, Moves' (Ratchet gliding over a city), is Display's
constexpr OvConst<0x001b5a60u> CAMERA_PAGE{};
constexpr OvConst<0x001b5ae8u> CAMERA_TITLE{};
constexpr OvConst<0x001b5ba0u> CAMERA_SETTINGS{};
constexpr OvConst<0x001b8888u> MAIN_OPTIONS_PAGE{};  // the main menu's Options (the boot module's)
constexpr OvConst<0x001b6678u> TALL_PAGE{};          // a page whose slot 3 box is tall (graphics.cpp)

// Our text ids, after the game's (0x4e00..0x5300 in the level text tables)
constexpr int32_t TEXT_FIRST = 0x7f00;
enum : int32_t { T_ADVANCED, T_HELP, T_QUICK_SELECT, T_NORMAL, T_PAUSE, T_CONTROLS, T_CLASSIC, T_MODERN, T_MOVEMENT, T_ORIGINAL, T_STRAFING, T_RAC3, T_FADES, T_FAST, T_FADES_ORIGINAL, T_SOUND_51, T_SOUND_71, T_BUY_ALL, T_OFF, T_ON, T_NO_ZOOM, T_VIBRATION, T_LOW, T_HIGH, T_TRIGGERS, T_SKIP_SCENES, T_ALWAYS, T_CUT_CONTENT, T_CORRECTED_TEXTS, T_FIXES102, T_GAMEPLAY102, T_MIX, T_MIX_HP, T_MIX_HELP, T_QS_RINGS, T_ONE, T_THREE, T_GAMEPLAY, T_VERSION, T_TAP, T_TWO, T_LOCK, T_COUNT };
// per language (0x15ed88: 0 English, 2 French, 3 German, 4 Spanish, 5 Italian)
constexpr const char* TEXTS[6][T_COUNT] = {
    {"Advanced", "Extra settings of the PC version", "Quick Select", "Normal", "Pause", "Aiming", "Original", "Modern", "Movement", "Original", "Strafing", "RAC 3", "Fades", "Fast", "Original", "5.1", "7.1", "Buy All Ammo", "Off", "On", "Modern, Centred", "Vibration", "Low", "High", "Adaptive Triggers", "Skip Cutscenes", "Always", "Cut Content", "Corrected Texts", "1.02 Fixes", "1.02 Gameplay", "Mix", "High Precision", "16-bit like the PS2, or float: no clipping", "Quick Select Rings", "1", "3", "Gameplay", "Game Version", "Tap Triangle", "2", "Lock-Strafe"},
    {"Advanced", "Extra settings of the PC version", "Quick Select", "Normal", "Pause", "Aiming", "Original", "Modern", "Movement", "Original", "Strafing", "RAC 3", "Fades", "Fast", "Original", "5.1", "7.1", "Buy All Ammo", "Off", "On", "Modern, Centred", "Vibration", "Low", "High", "Adaptive Triggers", "Skip Cutscenes", "Always", "Cut Content", "Corrected Texts", "1.02 Fixes", "1.02 Gameplay", "Mix", "High Precision", "16-bit like the PS2, or float: no clipping", "Quick Select Rings", "1", "3", "Gameplay", "Game Version", "Tap Triangle", "2", "Lock-Strafe"},
    {"Avanc\x8c", "R\x8cglages de la version PC", "Menu rapide", "Normal", "Pause", "Vis\x8c" "e", "Classique", "Moderne", "Mouvement", "Classique", "D\x8cpl. lat\x8cral", "RAC 3", "Fondus", "Rapides", "Classiques", "5.1", "7.1", "Tout acheter", "Non", "Oui", "Moderne centr\x8c" "e", "Vibration", "Faible", "Forte", "G\x86" "chettes", "Passer les sc\x8dnes", "Toujours", "Contenu coup\x8c", "Textes corrig\x8cs", "Correctifs 1.02", "Jeu 1.02", "Mixage", "Haute pr\x8c" "cision", "16 bits ou haute pr\x8c" "cision", "Anneaux", "1", "3", "Jeu", "Version du jeu", "Appui Triangle", "2", "Verr. d\x8cpl.-lat\x8cral"},
    {"Erweitert", "Extra-Einstellungen der PC-Version", "Schnellwahl", "Normal", "Pause", "Zielen", "Original", "Modern", "Bewegung", "Original", "Seitw\x87rts", "RAC 3", "Blenden", "Schnell", "Original", "5.1", "7.1", "Alle Munition", "Aus", "An", "Modern, zentriert", "Vibration", "Schwach", "Stark", "Adaptive Trigger", "Szenen \xa7" "berspringen", "Immer", "Entfernte Inhalte", "Korrigierte Texte", "Korrekturen 1.02", "Spielablauf 1.02", "Mischung", "Hohe Pr\x87zision", "16 Bit wie PS2, oder Float ohne Clipping", "Schnellwahl-Ringe", "1", "3", "Spielablauf", "Spielversion", "Dreieck kurz", "2", "Erfassen-Seitw."},
    {"Avanzado", "Ajustes extra de la versi\x9cn PC", "Selecci\x9cn r\x84pida", "Normal", "Pausa", "Apuntado", "Original", "Moderno", "Movimiento", "Original", "Movimiento lateral", "RAC 3", "Fundidos", "R\x84pidos", "Originales", "5.1", "7.1", "Toda la munici\x9cn", "No", "S\x94", "Moderno centrado", "Vibraci\x9cn", "Baja", "Alta", "Gatillos adaptativos", "Saltar escenas", "Siempre", "Contenido eliminado", "Textos corregidos", "Correcciones 1.02", "Jugabilidad 1.02", "Mezcla", "Alta precisi\x9cn", "16 bits como la PS2, o float: sin saturar", "Anillos de selecci\x9cn", "1", "3", "Juego", "Versi\x9cn juego", "Toque Tri\x84ngulo", "2", "Fij. despl.-lateral"},
    {"Avanzate", "Impostazioni extra della versione PC", "Scelta rapida", "Normale", "Pausa", "Mira", "Originale", "Moderna", "Movimento", "Originale", "Spostamento laterale", "RAC 3", "Dissolvenze", "Rapide", "Originali", "5.1", "7.1", "Tutte le munizioni", "No", "S\x95", "Moderna centrata", "Vibrazioni controller", "Bassa", "Alta", "Grilletti adattivi", "Salta filmati", "Sempre", "Contenuti tagliati", "Testi corretti", "Correzioni 1.02", "Giocabilit\x85 1.02", "Mix", "Alta precisione", "16 bit come la PS2, o float: senza clipping", "Anelli scelta rapida", "1", "3", "Gioco", "Versione gioco", "Tocco Triangolo", "2", "Blocco spostamento"},
};
constexpr uint32_t STRING_SIZE = 0x2c;
static_assert([] {
    for (auto& lang : TEXTS)
        for (auto label : lang) if (!label || std::char_traits<char>::length(label) >= STRING_SIZE) return false;
    return true;
}(), "each translation must fit its EE text slot");
static_assert(6 * T_COUNT * STRING_SIZE <= 0x3000, "the Advanced page's texts fit in 0xfb000..0xfe000");

// The page's rows: the name in the settings file, the id in the saves' files (never reused),
// the byte, the name's text, the values' texts (the byte's value is the index; value 0 is the
// default unless the row's `def` says another: the original's behaviour, or for a console compromise removed ("faithful
// to the game's code, not to the PS2's limits") the port's - Fades: 0 fast, 1 the original's),
// whether the row is kept with the saves, and whether it is global: a setting of the whole game, not of a playthrough,
// shown on the main menu's Advanced page (the others, a playthrough's settings, on the pause menu's)
struct Row {
    const char* key;
    uint16_t id;
    uint32_t byte;
    int32_t name;
    int32_t values[4];
    bool in_saves = true;
    bool global = false;
    uint8_t def = 0;  // the value where no preferences file names the row (the 1.02 rows: 1, on)
    uint8_t count = 0;  // its number of values when they have no texts (a number); 0: the texts'
    bool style = false;  // shown on Controls > Style alone (options_ui.cpp), never on the game's own pages
};
// The grids on or off (options_ui.cpp): Options > Display > HD Menus (graphics_grid_menus) copied here at each overlay install. In
// network play this byte is neutral in the world and populated in each private menu.
constexpr uint32_t GRID = SETTINGS + 15;
constexpr uint32_t TAP_MODE = SETTINGS + 16;
QuickTap tap_state;
constexpr Row SETTINGS_ROWS[] = {
    {"quick_tap", 18, TAP_MODE, T_TAP, {T_OFF, T_TWO, T_THREE, -1}, false, true},
    {"quick_select_pause", 1, QS_PAUSE, T_QUICK_SELECT, {T_NORMAL, T_PAUSE, -1, -1}},
    {"quick_select_rings", 16, QS_RINGS, T_QS_RINGS, {T_ONE, T_THREE, -1, -1}},  // (src/host/quick_rings.h)
    {"controls", 2, CONTROLS, T_CONTROLS, {T_CLASSIC, T_MODERN, T_NO_ZOOM, T_LOCK}},
    {"movement", 3, MOVEMENT, T_MOVEMENT, {T_ORIGINAL, T_STRAFING, T_RAC3, -1}},
    {"fades", 4, FADES, T_FADES, {T_FAST, T_FADES_ORIGINAL, -1, -1}},
    {"vendor_buy_all", 5, VENDOR_ALL, T_BUY_ALL, {T_OFF, T_ON, -1, -1}},
    {"vibration", 6, VIBRATION, T_VIBRATION, {T_OFF, T_LOW, T_HIGH, -1}, false},  // (the machine's pad: not with the saves)
    {"adaptive_triggers", 9, TRIGGERS, T_TRIGGERS, {T_OFF, T_ON, -1, -1}, false},  // (shown only with a DualSense: row_shown)
    {"skip_cutscenes", 10, SKIP_SCENES, T_SKIP_SCENES, {T_ORIGINAL, T_ALWAYS, -1, -1}},
    {"cut_content", 12, CUT_CONTENT, T_CUT_CONTENT, {T_OFF, T_ON, -1, -1}, false, true},  // (global: the main menu's page)
    {"corrected_texts", 13, CORRECTED_TEXTS, T_CORRECTED_TEXTS, {T_OFF, T_ON, -1, -1}, false, true},  // (shown with a data disc
                                                                                                       // that gives the texts)
    {"fixes_1_02", 14, FIXES102, T_FIXES102, {T_OFF, T_ON, -1, -1}, false, true, 1},  // (global; on unless turned off)
    {"gameplay_1_02", 15, GAMEPLAY102, T_GAMEPLAY102, {T_OFF, T_ON, -1, -1}, false, true, 1},  // (global; on unless turned off)
    {"lock_buttons", 20, LOCK_BUTTONS, T_LOCK, {-1, -1, -1, -1}, true, false, 0, 2, true},
    {"lock_speed", 21, LOCK_SPEED, T_LOCK, {-1, -1, -1, -1}, true, false, 50, 65, true},
    {"lock_up_down", 22, LOCK_PITCH, T_LOCK, {-1, -1, -1, -1}, true, false, 0, 2, true},
    {"lock_left_right", 23, LOCK_YAW, T_LOCK, {-1, -1, -1, -1}, true, false, 0, 2, true},
    {"lock_aim_assist", 24, LOCK_ASSIST, T_LOCK, {T_OFF, T_ON, -1, -1}, true, false, 1, 0, true},
    {"aim_height", 25, AIM_HEIGHT, T_LOCK, {-1, -1, -1, -1}, true, false, 0, 21, true},
    {"aim_distance", 26, AIM_DISTANCE_ROW, T_LOCK, {-1, -1, -1, -1}, true, false, 0, 8, true},
    {"aim_side", 27, AIM_SIDE, T_LOCK, {-1, -1, -1, -1}, true, false, 0, 9, true},
};
// (the keys "fixes_102" and "gameplay_102" were these two rows while they were off by default: a settings file that has
// them loads, the values ignored, so the rows start on for everyone)
// (ids 7 and 8, keys "ship" and "clank": the ship selector and Clank's movement, removed; a settings file or a save
// that has them loads, the values ignored. Id 11, key "voice_step": the Voice row, now on the Language page
// (language.cpp), never written with the saves. Ids 32..56: the Display and Graphics pages' settings and the mode, written
// by graphics.cpp until those became the machine's (2026-11-02): read and ignored, except 37, the mode, ours now. Id 19,
// key "hud_accents": marks added to the HUD, removed. Id 17, key "grid_menus": the grid menus' switch, Options > Display's
// now (graphics.cpp, on by default; this file's value is read and ignored). Never reused)
constexpr uint32_t ROW_COUNT = sizeof(SETTINGS_ROWS) / sizeof(Row);

// orig: (none) — enhancement: a row on the page (Adaptive Triggers only when the pad is a DualSense: the host's
// vibration_set_dualsense; Corrected Texts only with a data disc that gives them, beside the North American disc; the
// page is made again at each overlay load)
bool row_shown(const Row& r) {
    if (r.byte == TRIGGERS) return vibration_dualsense();
    if (r.byte == CORRECTED_TEXTS) return corrected_texts_available();
    return true;
}

// The mode a new game was started in (GAME_MODE_ORIGINAL / GAME_MODE_MODERN; 0 none known): kept with the saves (item 37),
// nothing reads it but a later version (a save's record of how its playthrough began)
uint32_t g_game_mode = GAME_MODE_NONE;
constexpr uint16_t MODE_ITEM = 37;

bool g_loaded = false;
uint8_t g_saved[ROW_COUNT] = {};
uint32_t g_page_rows = 0;  // the rows on the page as built (the main menu's: the global rows; none: no Advanced entry there)

// orig: (none) — enhancement: RAC1_FADES=original|fast: -1 unset, else the Fades value
int fades_env() {
    static const int v = [] {
        const char* e = std::getenv("RAC1_FADES");
        if (e == nullptr) return -1;
        if (std::strcmp(e, "original") == 0) return 1;
        if (std::strcmp(e, "fast") == 0) return 0;
        std::fprintf(stderr, "RAC1_FADES=%s: original or fast\n", e);
        return -1;
    }();
    return v;
}
// The Fades setting while every enhancement is off (headless runs, the oracle): RAC1_FADES, else fast;
// advanced_set_original_fades sets it
int g_fades_disabled = -1;

// orig: (none) — enhancement: a row's number of values
uint32_t row_values(const Row& r) {
    if (r.count != 0) return r.count;
    uint32_t n = 0;
    while (n < 4 && r.values[n] >= 0) ++n;
    return n;
}

// --- The preferences (the settings at start, before any save is loaded) ------------------------
// A text file of "name value" lines: $RAC1_ADVANCED_FILE, else $XDG_CONFIG_HOME/rac1-native/
// advanced_options.txt, else ~/.config/rac1-native/advanced_options.txt (Windows: %APPDATA%\rac1-native\; platform::config_dir). (Older versions kept advanced_options.txt in the working directory: read once when the new one
// does not exist yet.)

// orig: (none) — enhancement: the preferences file's path
std::filesystem::path prefs_path() {
    if (const char* f = std::getenv("RAC1_ADVANCED_FILE")) return f;
    if (const std::filesystem::path d = platform::config_dir(); !d.empty()) return d / "advanced_options.txt";
    return "advanced_options.txt";
}

int g_audio_channels = 0;   // Options > Sound's 5.1 / 7.1 (6 / 8), else 2; 0: not read yet (advanced_audio_channels)
int g_audio_mix = -1;       // Options > Sound's Mix: 1 High Precision, 0 Original; -1: not read yet (audio_mix_pref)
std::string g_update_skip;  // the update "Skip Version" chose (update_notice.h): a release's tag, or the dev branch's commit

// orig: (none) — enhancement: a preferences file's "name value" lines, each given to `line`; false when none
template <typename F>
bool prefs_lines(const std::filesystem::path& path, F line) {
    FILE* f = platform::open_file(path, "r");
    if (f == nullptr) return false;
    char buf[256], name[64], value[128];
    while (std::fgets(buf, sizeof buf, f) != nullptr)
        if (std::sscanf(buf, "%63s %127s", name, value) == 2) line(name, value);
    std::fclose(f);
    return true;
}

// orig: (none) — enhancement: Options > Sound's Mix as kept in the preferences (1 High Precision, 0 Original), read once
int audio_mix_pref() {
    if (g_audio_mix < 0) {
        g_audio_mix = 0;
        prefs_lines(prefs_path(), [](const char* name, const char* value) {
            if (std::strcmp(name, "audio_mix") == 0) g_audio_mix = std::atoi(value) == 1 ? 1 : 0;
        });
    }
    return g_audio_mix;
}

// orig: (none) — enhancement: the settings from a preferences file; false when none
bool prefs_read(const std::filesystem::path& path) {
    return prefs_lines(path, [](const char* name, const char* value) {
        if (std::strcmp(name, "update_skip") == 0) {
            g_update_skip = value;
            return;
        }
        if (std::strcmp(name, "audio_channels") == 0) return;  // (advanced_audio_channels)
        if (std::strcmp(name, "audio_mix") == 0) return;       // (audio_mix_pref)
        if (language_pref_read(name, value)) return;          // (the Language page's: voice_language, subtitles)
        if (bug_fixes_pref_read(name, value)) return;         // (the Bug Fixes page's: bugfix_*)
        char* end = nullptr;
        const unsigned long v = std::strtoul(value, &end, 10);
        if (end == value || *end != 0) return;
        if (std::strcmp(name, "update_check_off") == 0 && v < 2) {
            sb(UPDATE_OFF, static_cast<uint32_t>(v));
            return;
        }
        if (std::strcmp(name, "update_channel") == 0 && v < 2) {
            sb(UPDATE_DEV, static_cast<uint32_t>(v));
            return;
        }
        for (const Row& r : SETTINGS_ROWS)
            if (std::strcmp(name, r.key) == 0 && v < row_values(r)) sb(r.byte, static_cast<uint32_t>(v));
    });
}

// --- each player's own options (a split screen's, docs/multi-hero-n.md 20) ---
// The rows that are a player's own, and the game's Camera options (the two inversions, the speed): each player of a split
// screen his own, in place while his context is (advanced_options_swap). The other rows are the game's, player 1's to change.
constexpr uint32_t OWN_BYTES[] = {CONTROLS, MOVEMENT, QS_RINGS, LOCK_BUTTONS, LOCK_SPEED, LOCK_PITCH, LOCK_YAW, LOCK_ASSIST, AIM_HEIGHT, AIM_DISTANCE_ROW, AIM_SIDE};
constexpr uint32_t OWN_WORDS[] = {0x0015eddcu, 0x0015ede0u, 0x0015ede4u};
constexpr int kOwnPlayers = 8;
struct OwnOptions {
    bool set = false;  // (false: not his yet, a copy of player 1's at his next turn)
    uint8_t bytes[std::size(OWN_BYTES)] = {};
    uint32_t words[std::size(OWN_WORDS)] = {};
};
// The pad's rows, each player's own too, but the machine's as player 1's are (not a save's): a file beside player 1's
// (advanced_options_player2.txt ...) made when he changes one; without it he follows player 1's
constexpr uint32_t PAD_BYTES[] = {VIBRATION, TRIGGERS};
struct PadOptions {
    bool looked = false, own = false;
    uint8_t bytes[std::size(PAD_BYTES)] = {};     // his
    uint8_t in[std::size(PAD_BYTES)] = {};        // (while in place: what was put there, player 1's put aside)
    uint8_t player1[std::size(PAD_BYTES)] = {};
};
PadOptions g_own_pad[kOwnPlayers];
OwnOptions g_own[kOwnPlayers];  // (by the player's number; the one in place: player 1's are kept in his)
int g_own_in = 0;               // the player whose options are in place, 0 player 1

// The same options in a save (docs/multi-hero-n.md 20.7): one item, id 0x40, of the settings' chunk (save_system.h PlayersItem).
// Its rows are SETTINGS_ROWS' ids and, for the Camera's three words, 0x50..0x52 (ids of this item alone)
constexpr uint16_t PLAYERS_ITEM = 0x40;
constexpr uint16_t OWN_WORD_IDS[std::size(OWN_WORDS)] = {0x50, 0x51, 0x52};
constexpr uint32_t OWN_WORD_VALUES[std::size(OWN_WORDS)] = {2, 2, 3};
save_system::PlayersItem g_saved_players;  // (the save's, as read or last written)
const Row* own_row(size_t i) {
    for (const Row& r : SETTINGS_ROWS)
        if (r.byte == OWN_BYTES[i]) return &r;
    return nullptr;
}
// orig: (none) — enhancement: the save's values laid over player `slot`'s options (a row the save lacks: player 1's copy)
void own_options_from_save(int slot, OwnOptions& o) {
    const auto* const s = g_saved_players.find(slot);
    if (s == nullptr) return;
    for (const auto& [id, v] : s->rows) {
        for (size_t i = 0; i < std::size(OWN_BYTES); ++i)
            if (const Row* r = own_row(i); r != nullptr && r->id == id && v < row_values(*r)) o.bytes[i] = v;
        for (size_t i = 0; i < std::size(OWN_WORDS); ++i)
            if (OWN_WORD_IDS[i] == id && v < OWN_WORD_VALUES[i]) o.words[i] = v;
    }
    if (o.bytes[0] != 0 && o.bytes[1] == 0) o.bytes[1] = 1;  // (Aiming = Modern needs the strafe, as at player 1's load)
    std::printf("[advanced] player %d's own options from the save\n", slot);
}
static_assert(OWN_BYTES[0] == CONTROLS && OWN_BYTES[1] == MOVEMENT);
// orig: (none) — enhancement: the options of the players who have their own now, into what a save keeps
void own_options_to_save() {
    for (int n = 2; n < kOwnPlayers; ++n) {
        const OwnOptions& o = g_own[n];
        if (!o.set) continue;
        const bool in = g_own_in == n;  // (in place: his are in EE memory, player 1's in his slot)
        for (size_t i = 0; i < std::size(OWN_BYTES); ++i)
            if (const Row* r = own_row(i); r != nullptr)
                g_saved_players.set(n, static_cast<uint16_t>(r->id), in ? static_cast<uint8_t>(lbu(OWN_BYTES[i])) : o.bytes[i]);
        for (size_t i = 0; i < std::size(OWN_WORDS); ++i)
            g_saved_players.set(n, OWN_WORD_IDS[i], static_cast<uint8_t>(in ? lwu(OWN_WORDS[i]) : o.words[i]));
    }
}

// orig: (none) — enhancement: a row's value as player 1's, whoever's options are in place: what the files keep
uint8_t row_value_p1(const Row& r) {
    if (g_own_in != 0)
        for (size_t i = 0; i < std::size(OWN_BYTES); ++i)
            if (OWN_BYTES[i] == r.byte) return g_own[g_own_in].bytes[i];
    if (g_own_in != 0)
        for (size_t i = 0; i < std::size(PAD_BYTES); ++i)
            if (PAD_BYTES[i] == r.byte) return g_own_pad[g_own_in].player1[i];
    return static_cast<uint8_t>(lbu(r.byte));
}
// orig: (none) — enhancement: another save or game: the other players start again from player 1's options
void own_options_forget() {
    for (int i = 0; i < kOwnPlayers; ++i)
        if (i != g_own_in) g_own[i].set = false;
}

// orig: (none) — enhancement: the settings as they are now, noted as saved
void settings_mark_saved() {
    for (uint32_t i = 0; i < ROW_COUNT; ++i) g_saved[i] = row_value_p1(SETTINGS_ROWS[i]);
}

// orig: (none) — enhancement: the preferences read, once
void settings_load() {
    if (g_loaded) return;
    g_loaded = true;
    if (g_advanced_disabled) return;  // (every setting 0: off)
    for (const Row& r : SETTINGS_ROWS)
        if (r.def != 0) sb(r.byte, r.def);  // (the rows whose default is not 0; the file's value over it)
    if (!prefs_read(prefs_path()) && std::getenv("RAC1_ADVANCED_FILE") == nullptr) prefs_read("advanced_options.txt");
    if (lbu(CONTROLS) != 0 && lbu(MOVEMENT) == 0) sb(MOVEMENT, 1);  // (Aiming = Modern needs the strafe)
    if (fades_env() >= 0) sb(FADES, static_cast<uint32_t>(fades_env()));  // (the switch over the preferences, not saved unless changed)
    sb(GRID, graphics_grid_menus() ? 1 : 0);  // (Options > Display's, in place from the start: a session hosted before any menu has it)
    settings_mark_saved();
}

constexpr uint32_t world_bytes[] = {SKIP_SCENES, VENDOR_ALL, FADES, QS_PAUSE};
constexpr uint32_t stereo = 0x15ede8;
int rule_bit(uint32_t byte) {
    for (int i = 0; i < 4; ++i) if (world_bytes[i] == byte) return i;
    return -1;
}

bool g_net = false;            // online as a guest: the host's settings, this machine's file left alone (advanced_net_begin)
bool g_net_disabled_before = false;
uint8_t g_net_rows[std::size(SETTINGS_ROWS)];

// orig: (none) — enhancement: the settings to the preferences file
void settings_save() {
    if (g_net || online::coupled) return;  // (the host's settings while online: not this machine's preferences)
    const std::filesystem::path path = prefs_path();
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::string text;
    for (const Row& r : SETTINGS_ROWS) {
        const int value = online::locked(r.byte) ? (online::original >> rule_bit(r.byte)) & 1 : row_value_p1(r);
        text += std::string(r.key) + " " + std::to_string(value) + "\n";
    }
    text += language_prefs_text();  // (the Language page's)
    text += bug_fixes_prefs_text();  // (the Bug Fixes page's)
    text += "update_check_off " + std::to_string(lbu(UPDATE_OFF)) + "\n";
    text += "update_channel " + std::to_string(lbu(UPDATE_DEV)) + "\n";
    if (!g_update_skip.empty()) text += "update_skip " + g_update_skip + "\n";
    if (g_audio_channels > 2) text += "audio_channels " + std::to_string(g_audio_channels) + "\n";
    if (audio_mix_pref() == 1) text += "audio_mix 1\n";
    // (through a temporary file: a crash or a full disk never leaves the settings half written)
    if (!platform::write_file_replace(path, text)) std::fprintf(stderr, "[advanced] cannot write %s\n", path.string().c_str());
    settings_mark_saved();
}

// --- The settings in the saves -----------------------------------------------------------------
// Next to each save<N>.bin the game writes, a save<N>.pc of ours (the game's files are left as the
// game writes them: the original game, PCSX2 or a PS2 read the card as before and ignore ours):
//   +0 "R1PC", +4 u16 the format's version (1), +6 u16 the item count, then the items: u16 id,
//   u16 size, the data. A reader skips the ids it does not know and keeps its current value for
//   the ids missing (an older save, or a save made before a setting existed): new versions read
//   old files and old versions read new ones. A save without the file keeps the settings as they are.
constexpr uint16_t SAVE_VERSION = 1;

// orig: (none) — enhancement: the save directory's card path ("BASCUS-97199RATCHET": the game's
// own name at 0x13d1d0, the product code put in by 0x24b410) + "/save<n>.pc"
std::string save_file_path(int32_t n) {
    std::string dir;
    for (uint32_t a = 0x0013d1d0; dir.size() < 64; ++a) {
        const char c = static_cast<char>(lbu(a));
        if (c == 0) break;
        dir += c;
    }
    return dir + "/save" + std::to_string(n) + ".pc";
}

// orig: (none) — enhancement: the settings' items put into a save's item list (the settings' owner of the save system's
// items: the other owners' come after, save_system.h)
void settings_items_put(save_system::ItemList& out) {
    for (const Row& r : SETTINGS_ROWS) {
        if (!r.in_saves) continue;
        const uint8_t v = row_value_p1(r);
        out.put(save_system::ItemChunk::Settings, r.id, std::span<const uint8_t>(&v, 1));
    }
    // the mode (37; the ids 32..56 around it were the Display and Graphics pages' settings, the machine's now: not written)
    if (g_game_mode != GAME_MODE_NONE) {
        const uint8_t v = static_cast<uint8_t>(g_game_mode);
        out.put(save_system::ItemChunk::Settings, MODE_ITEM, std::span<const uint8_t>(&v, 1));
    }
    // the other players' own options (none: no item, the save as it always was)
    own_options_to_save();
    if (const std::vector<uint8_t> d = g_saved_players.bytes(); !d.empty()) out.put(save_system::ItemChunk::Settings, PLAYERS_ITEM, d);
}

// orig: (none) — enhancement: the settings as a save file's bytes (every owner's items: save_system.h)
std::vector<uint8_t> save_file_make() { return save_system::items_make().pc_bytes(); }

// orig: (none) — enhancement: a settings item of a save applied (true for every item of the settings' chunk: a row it does
// not know is left)
bool settings_item_read(uint32_t id, const uint8_t* p, uint32_t size) {
    if (save_system::item_chunk(static_cast<uint16_t>(id)) != save_system::ItemChunk::Settings) return false;
    if (id == PLAYERS_ITEM) {
        g_saved_players.read({p, size});
        return true;
    }
    for (const Row& r : SETTINGS_ROWS)
        if (r.in_saves && r.id == id && size >= 1 && p[0] < row_values(r)) sb(r.byte, p[0]);
    // the mode: an older save's Experimental (3: Modern plus Graphics Enhanced, High) is Modern, its gameplay rows
    // are Modern's; the Display and Graphics items (32..56) are the machine's settings now: never applied
    if (id == MODE_ITEM && size >= 1 && p[0] >= GAME_MODE_ORIGINAL && p[0] <= 3) g_game_mode = p[0] == 3 ? static_cast<uint32_t>(GAME_MODE_MODERN) : static_cast<uint32_t>(p[0]);
    return true;
}

// orig: (none) — enhancement: a save file's items applied, every owner's (null: the slot has no file, an older save)
save_system::Applied save_file_apply(const std::vector<uint8_t>* d) { return save_system::items_apply(d); }


// orig: (none) — enhancement: n bytes (a multiple of 4) copied in EE RAM
void ee_copy(uint32_t dst, uint32_t src, uint32_t n) {
    for (uint32_t i = 0; i < n; i += 4) sw(dst + i, lwu(src + i));
}
}  // namespace

// orig: (none) — enhancement (advanced.h): this owner added to the save system's list
void advanced_items_owner_add() {
    save_system::ItemOwner o;
    o.name = "settings";
    o.order = 0;
    o.write = settings_items_put;
    o.reset = [](bool items) {
        if (items) g_game_mode = GAME_MODE_NONE;  // (a save of before the mode: none known)
        g_saved_players = {};
    };
    o.read = settings_item_read;
    save_system::item_owner_add(o);
}

// orig: (none) — enhancement (advanced.h)
// Keep the persisted IDs and all dependencies in the existing settings layer.
int options_ui::setting(int id, int delta) {
    for (const Row& row : SETTINGS_ROWS) {
        if (row.id != id || !row_shown(row)) continue;
        const int n = static_cast<int>(row_values(row));
        if (delta && n && !online::locked(row.byte)) {
            // (a number stops at its ends, the others go round; Modern's view too, as the engine's rows)
            const int v = lbu(row.byte) + delta;
            sb(row.byte, static_cast<uint32_t>(row.count > 4 && row.byte < AIM_HEIGHT ? std::clamp(v, 0, n - 1) : (v + n) % n));
            advanced_setting_changed(row.byte);
        }
        return lbu(row.byte);
    }
    return -1;
}

std::string options_ui::value(int id) {
    for (const Row& row : SETTINGS_ROWS) {
        if (row.id != id) continue;
        int k = lbu(row.byte);
        if (k < 4 && row.values[k] >= 0) return TEXTS[std::min(pages_language(), 5u)][row.values[k]];
    }
    return {};
}

void advanced_prefs_load() { settings_load(); }

// orig: (none) — enhancement (advanced.h)
void advanced_net_begin(bool disabled) {
    if (g_net) return;
    g_net = true;
    g_net_disabled_before = g_advanced_disabled;
    for (size_t i = 0; i < std::size(SETTINGS_ROWS); ++i) g_net_rows[i] = row_value_p1(SETTINGS_ROWS[i]);
    g_advanced_disabled = disabled;
    g_loaded = true;  // (the bytes are the host's, from the state transfer: this machine's file not read over them)
    std::printf("[advanced] online as a guest: the host's settings (every enhancement %s; this machine's were %s), this machine's "
                "file left alone\n", disabled ? "off" : "as the host has them", g_net_disabled_before ? "off" : "on");
    std::fflush(stdout);
}

// orig: (none) — enhancement (advanced.h)
void advanced_net_end() {
    if (!g_net) return;
    g_net = false;
    g_advanced_disabled = g_net_disabled_before;
    for (size_t i = 0; i < std::size(SETTINGS_ROWS); ++i) sb(SETTINGS_ROWS[i].byte, g_net_rows[i]);
    g_loaded = false;
    settings_load();  // (this machine's own preferences again)
    std::printf("[advanced] offline again: this machine's own settings (every enhancement %s)\n", g_advanced_disabled ? "off" : "on");
    std::fflush(stdout);
}

// orig: (none) — enhancement (advanced.h)
void advanced_prefs_save() {
    if (g_advanced_disabled || !g_loaded) return;
    if (online::coupled) online::save_preferences(online::read_style(), online::read_device(), true);
    else settings_save();
}

// orig: (none) — enhancement (advanced.h)
// (the byte, the same on every machine; the grid's own state, options_ui_menu_state, each menu's as our pages' are)
static bool grid_on() { return !g_advanced_disabled && lbu(GRID) != 0; }
// (the new pages: always, the original ones only with the enhancements off; the grid itself: the Grid Menu row, Daino 22/12)
bool options_ui::enabled() { return !g_advanced_disabled; }
bool options_ui::grid() { return online::session ? graphics_grid_menus() : grid_on(); }

void advanced_menu_install() {
    options_ui::reset();
    tap_state = {};
    if (g_advanced_disabled) return;
    settings_load();

    // A private online menu gets its local value before menu_open.
    if (!g_net && !mp::players_on() && !online::coupled) sb(GRID, graphics_grid_menus() ? 1 : 0);
    // the texts (all languages: the lookup picks)
    for (uint32_t lang = 0; lang < 6; ++lang)
        for (uint32_t t = 0; t < T_COUNT; ++t) {
            ee_put_text(STRINGS + (lang * T_COUNT + t) * STRING_SIZE, TEXTS[lang][t], STRING_SIZE);
        }

    // the page: Camera's with our title and rows, its parent the Options page. The main menu's (the boot module) holds the
    // global rows, the settings of the whole game; the pause menu's the playthrough's (kept with the saves)
    const bool front = ovl_reloc_level() == OVL_FRONT;
    ee_copy(PAGE, CAMERA_PAGE, 0x84);
    ee_copy(TITLE, CAMERA_TITLE, 0x50);
    ee_copy(ROWS_WIDGET, CAMERA_SETTINGS, 0x50);
    sw(TITLE + 0x34, TEXT_FIRST + (options_ui::enabled() ? (front ? T_VERSION : T_GAMEPLAY) : T_ADVANCED));
    // Separate storage in the unused tail of ADV. Both pages must keep
    // their own selection and value lists while the title menu is open.
    constexpr uint32_t game_title = ADV + 0x890, game_widget = options_ui::gameplay_widget, game_rows = ADV + 0x980;
    constexpr auto moved = [](const Row& r) {
        return r.byte == CONTROLS || r.byte == MOVEMENT || r.byte == VIBRATION || r.byte == TRIGGERS;
    };
    constexpr auto count = [moved] {
        unsigned n = 0;
        for (const Row& r : SETTINGS_ROWS) if (!r.global && !moved(r) && !r.style) ++n;
        return n;
    }();
    static_assert(options_ui::gameplay_page == 0xf0800 && options_ui::gameplay_page + 0x84 <= game_title &&
                  game_title + 0x50 <= game_widget && game_widget + 0x50 <= game_rows &&
                  game_rows + count * 0x18 + 4 <= 0xf0a10);
    uint32_t row = ROWS, local = game_rows;
    g_page_rows = 0;
    for (const Row& r : SETTINGS_ROWS) {
        if (!row_shown(r) || r.style || (!front && r.global)) continue;
        if (options_ui::enabled() ? moved(r) : r.global != front) continue;
        uint32_t& dst = front && !r.global ? local : row;
        if (r.global == front) ++g_page_rows;
        sw(dst, static_cast<uint32_t>(TEXT_FIRST + r.name));
        sw(dst + 4, r.byte);
        for (uint32_t k = 0; k < 4; ++k) sw(dst + 8 + k * 4, r.values[k] >= 0 ? static_cast<uint32_t>(TEXT_FIRST + r.values[k]) : 0u);
        dst += 0x18;
    }
    for (uint32_t i = 0; i < 0x18; i += 4) sw(row + i, 0);
    sw(ROWS_WIDGET + 0x34, ROWS);
    sw(ROWS_WIDGET + 0x38, 0);
    // its parent: the Options page it is opened from (the main menu's in the boot module)
    sw(PAGE + 0x38, front ? static_cast<uint32_t>(MAIN_OPTIONS_PAGE) : static_cast<uint32_t>(OPTIONS_PAGE));
    const uint32_t graphics_page = graphics_page_install(front ? static_cast<uint32_t>(MAIN_OPTIONS_PAGE) : static_cast<uint32_t>(OPTIONS_PAGE));
    const uint32_t controls = controls_page_install(front ? static_cast<uint32_t>(MAIN_OPTIONS_PAGE) : static_cast<uint32_t>(OPTIONS_PAGE));
    const uint32_t language = language_page_install(front ? static_cast<uint32_t>(MAIN_OPTIONS_PAGE) : static_cast<uint32_t>(OPTIONS_PAGE), front);
    if (front) mods_page_install(MAIN_OPTIONS_PAGE);  // (the main menu's alone; none without mods: mods_menu.h)
    if (front) bug_fixes_page_install(MAIN_OPTIONS_PAGE);  // (the main menu's alone: global settings, bug_fixes.h)
    const uint32_t skins_at = skins_page_install(front ? static_cast<uint32_t>(MAIN_OPTIONS_PAGE) : static_cast<uint32_t>(OPTIONS_PAGE), front);  // (0 without skins)
    // the pause menu's Multiplayer page (G4: built with the multiplayer code alone; 0 without it)
    const uint32_t multiplayer = front ? 0u : mp_menu_pause_install(OPTIONS_PAGE);
    sw(PAGE + 0x40, ROWS_WIDGET);
    for (uint32_t i = 0; i < 14; ++i) {
        const uint32_t slot = PAGE + 0x44 + i * 4;
        if (lwu(slot) == CAMERA_TITLE) sw(slot, TITLE);
        else if (lwu(slot) == CAMERA_SETTINGS) sw(slot, ROWS_WIDGET);
    }
    // Both the global and per-game pages can now exceed five rows.
    sw(PAGE + 0xc, lwu(TALL_PAGE + 0xc));
    sw(PAGE + 0x80, 0);

    if (front && options_ui::enabled()) {
        const uint32_t gp = options_ui::gameplay_page;
        ee_copy(gp, PAGE, 0x84);
        ee_copy(game_title, TITLE, 0x50);
        ee_copy(game_widget, ROWS_WIDGET, 0x50);
        sw(game_title + 0x34, TEXT_FIRST + T_GAMEPLAY);
        sw(game_widget + 0x34, game_rows);
        sw(local, 0);
        sw(gp + 0xc, lwu(TALL_PAGE + 0xc));
        sw(gp + 0x40, game_widget);
        for (uint32_t slot = gp + 0x44; slot < gp + 0x7c; slot += 4) {
            if (lwu(slot) == TITLE) sw(slot, game_title);
            if (lwu(slot) == ROWS_WIDGET) sw(slot, game_widget);
        }
    }
    // the Options list: our entries (Display, Graphics, Controls, then Advanced) before the last one (Quit
    // Game), once per overlay load
    const uint32_t list = OPTIONS_LIST, help = OPTIONS_HELP;
    if (lwu(list + 0x34) != ENTRIES) {
        const uint32_t src = lwu(list + 0x34), help_src = lwu(help + 0x34);
        const uint32_t picture = OPTIONS_PICTURE, pictures_src = lwu(picture + 0x30);
        int32_t n = 0;
        while (lh(src + static_cast<uint32_t>(n) * 0xc) != 0) ++n;
        uint32_t d = ENTRIES, h = HELP, pic = PICTURES;
        for (int32_t i = 0; i < n; ++i) {
            if (i == n - 1) {
                sh(d, static_cast<uint32_t>(language_title_text()));  // (Language: the main menu's is the game's own entry)
                sh(d + 2, 3);
                sw(d + 4, language);
                sh(d + 8, 0);
                sh(d + 0xa, 0);
                d += 0xc;
                sw(h, static_cast<uint32_t>(language_help_text()));
                h += 4;
                sw(pic, PICTURE_SECTOR + PIC_LANGUAGE);
                sw(pic + 4, 1);
                pic += 8;
                sh(d, static_cast<uint32_t>(graphics_display_title_text()));  // (Display)
                sh(d + 2, 3);
                sw(d + 4, graphics_display_page());
                sh(d + 8, 0);
                sh(d + 0xa, 0);
                d += 0xc;
                sw(h, static_cast<uint32_t>(graphics_display_help_text()));
                h += 4;
                // (Display's picture: the game's own view of a level, the Help menu's Moves picture - not Graphics' "GFX", which it
                // shared until Daino found the two confusing; Graphics' if that table is not there)
                const uint32_t help_pictures = lwu(HELP_PICTURE + 0x30);
                if (help_pictures != 0 && lwu(help_pictures + 0x10) != 0) {
                    ee_copy(pic, help_pictures + 0x10, 8);
                } else {
                    sw(pic, PICTURE_SECTOR + PIC_GRAPHICS);
                    sw(pic + 4, 1);
                }
                pic += 8;
#if defined(__WIIU__)
                // (no Graphics page on the Wii U: what it switches is the PC renderers')
#else
                sh(d, static_cast<uint32_t>(graphics_title_text()));  // (Graphics)
                sh(d + 2, 3);  // action 3: the page +4
                sw(d + 4, graphics_page);
                sh(d + 8, 0);
                sh(d + 0xa, 0);
                d += 0xc;
                sw(h, static_cast<uint32_t>(graphics_help_text()));
                h += 4;
                sw(pic, PICTURE_SECTOR + PIC_GRAPHICS);
                sw(pic + 4, 1);
                pic += 8;
#endif
                sh(d, static_cast<uint32_t>(controls_title_text()));  // (Controls)
                sh(d + 2, 3);
                sw(d + 4, controls);
                sh(d + 8, 0);
                sh(d + 0xa, 0);
                d += 0xc;
                sw(h, static_cast<uint32_t>(controls_help_text()));
                h += 4;
                sw(pic, PICTURE_SECTOR + PIC_CONTROLS);
                sw(pic + 4, 1);
                pic += 8;
                sh(d, TEXT_FIRST + (options_ui::enabled() ? T_GAMEPLAY : T_ADVANCED));
                sh(d + 2, 3);  // action 3: the page +4
                sw(d + 4, PAGE);
                sh(d + 8, 0);
                sh(d + 0xa, 0);
                d += 0xc;
                sw(h, TEXT_FIRST + T_HELP);
                h += 4;
                sw(pic, PICTURE_SECTOR + PIC_PLACEHOLDER);  // our picture
                sw(pic + 4, 1);
                pic += 8;
                if (skins_at != 0 && n + 6 <= 16) {  // (Skins: skins_menu.h)
                    sh(d, static_cast<uint32_t>(skins_title_text()));
                    sh(d + 2, 3);
                    sw(d + 4, skins_at);
                    sh(d + 8, 0);
                    sh(d + 0xa, 0);
                    d += 0xc;
                    sw(h, static_cast<uint32_t>(skins_help_text()));
                    h += 4;
                    sw(pic, PICTURE_SECTOR + PIC_SKINS);
                    sw(pic + 4, 1);
                    pic += 8;
                }
                if (multiplayer != 0 && n + 6 + (skins_at != 0) <= 16) {  // (Multiplayer, G4; the pictures' table holds 16)
                    sh(d, static_cast<uint32_t>(mp_menu_entry_text()));
                    sh(d + 2, 3);
                    sw(d + 4, multiplayer);
                    sh(d + 8, 0);
                    sh(d + 0xa, 0);
                    d += 0xc;
                    sw(h, static_cast<uint32_t>(mp_menu_entry_help()));
                    h += 4;
                    sw(pic, PICTURE_SECTOR + PIC_PLACEHOLDER);
                    sw(pic + 4, 1);
                    pic += 8;
                }
            }
            ee_copy(d, src + static_cast<uint32_t>(i) * 0xc, 0xc);
            sw(h, lwu(help_src + static_cast<uint32_t>(i) * 4));
            ee_copy(pic, pictures_src + static_cast<uint32_t>(i) * 8, 8);
            d += 0xc;
            h += 4;
            pic += 8;
        }
        for (uint32_t i = 0; i < 0xc; i += 4) sw(d + i, 0);
        sw(h, 0);
        sw(list + 0x34, ENTRIES);
        sw(help + 0x34, HELP);
        sw(picture + 0x30, PICTURES);  // (without it, the last entry's picture was read past the table)
    }
}

// orig: (none) — enhancement (advanced.h)
uint32_t advanced_text(int32_t id) {
    if (const uint32_t s = graphics_text(id)) return s;
    if (const uint32_t s = controls_text(id)) return s;
    if (const uint32_t s = update_notice_text(id)) return s;
    if (const uint32_t s = language_text(id)) return s;
    if (const uint32_t s = mods_text(id)) return s;
    if (const uint32_t s = skins_text(id)) return s;
    if (const uint32_t s = bug_fixes_text(id)) return s;
    if (const uint32_t s = exit_menu_text(id)) return s;
    if (const uint32_t s = mp_menu_text(id)) return s;
    if (const uint32_t s = level_slots_text(id)) return s;
    if (const uint32_t s = quick_rings_text(id)) return s;
    if (id < TEXT_FIRST || id >= TEXT_FIRST + T_COUNT) return 0;
    uint32_t lang = pages_language();
    if (lang >= 6) lang = 0;
    return STRINGS + (lang * T_COUNT + static_cast<uint32_t>(id - TEXT_FIRST)) * STRING_SIZE;
}

namespace {
uint32_t g_fresh_pictures[6] = {};  // the menu buffers holding a picture just made (at most 5)

// orig: (none) — enhancement: the placeholder picture: "PC+" in big pixel letters with their
// shadow on a blue gradient, framed; drawn in the panel's part of the image (the Options
// picture shows its top left 0x93 x 0x85 texels)
void picture_placeholder(uint32_t buf, uint32_t which) {
    constexpr int W = 256, H = 256, VW = 0x93, VH = 0x85;
    constexpr uint8_t TEXT = 0xf0, SHADOW = 0xf1, FRAME = 0xf2;
    // the header ("2FIP", +8 / +0xc the size), the palette (+0x20: 256 RGBA words, alpha 0x80 =
    // opaque, in the GS's CSM1 order: bits 3 and 4 of an index swapped), the pixels (+0x420)
    for (uint32_t i = 0; i < 0x20; i += 4) sw(buf + i, 0);
    sw(buf, 0x50494632u);
    sw(buf + 8, W);
    sw(buf + 0xc, H);
    auto colour = [buf](uint32_t i, uint32_t r, uint32_t g, uint32_t b) {
        const uint32_t k = (i & 0xe7u) | ((i & 8u) << 1) | ((i & 0x10u) >> 1);
        sw(buf + 0x20 + k * 4, r | (g << 8) | (b << 16) | (0x80u << 24));
    };
    for (uint32_t i = 0; i < 256; ++i) colour(i, 0x10 + i * 0x28 / 128, 0x18 + i * 0x40 / 128, 0x40 + i * 0x50 / 128);
    colour(TEXT, 0x88, 0xa8, 0xff);
    colour(SHADOW, 0x04, 0x06, 0x10);
    colour(FRAME, 0x50, 0x68, 0xa0);
    for (uint32_t o = 0; o < W * H; o += 4096) ee_ram_ptr(buf + 0x420 + o);  // (a journal's pages: every one written below)
    uint8_t* px = static_cast<uint8_t*>(ee_ram_ptr(buf + 0x420));
    for (int y = 0; y < H; ++y)
#if defined(__WIIU__)
        for (int x = 0; x < W; ++x) px[ee_byte_addr(static_cast<uint32_t>(y * W + x))] = static_cast<uint8_t>(y < VH ? (VH - 1 - y) * 127 / VH : 0);
    for (int y = 0; y < VH; ++y)
        for (int x = 0; x < VW; ++x)
            if (x < 3 || y < 3 || x >= VW - 3 || y >= VH - 3) px[ee_byte_addr(static_cast<uint32_t>(y * W + x))] = FRAME;
#else
        for (int x = 0; x < W; ++x) px[y * W + x] = static_cast<uint8_t>(y < VH ? (VH - 1 - y) * 127 / VH : 0);
    for (int y = 0; y < VH; ++y)
        for (int x = 0; x < VW; ++x)
            if (x < 3 || y < 3 || x >= VW - 3 || y >= VH - 3) px[y * W + x] = FRAME;
#endif
    // the letters (5 x 7, rows from the top, bit 4 the left column), 7 texels a dot: "PC+" (the
    // Advanced page), "GFX" (Graphics), "PS2" / "PC+" (the new game's Original / Modern modes), "NEW" (the update notice), "ABC" (Language); Skins has its icon instead
    static constexpr uint8_t P[7] = {0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10}, C[7] = {0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e},
                             PLUS[7] = {0x00, 0x04, 0x04, 0x1f, 0x04, 0x04, 0x00}, G[7] = {0x0e, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0f},
                             F[7] = {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10}, X[7] = {0x11, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x11},
                             S_[7] = {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e}, TWO[7] = {0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f},
                             A[7] = {0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}, B[7] = {0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e}, E[7] = {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f}, D[7] = {0x1e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1e},
                             N[7] = {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, W_[7] = {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0a};
    if (which == PIC_SKINS) {  // the T-shirt of icons/options.svg (its 32 units at 3 texels each), the shadow, then the lines
        constexpr float PTS[][2] = {{11, 4}, {3, 9}, {6, 16}, {10, 14}, {10, 28}, {22, 28}, {22, 14}, {26, 16}, {29, 9}, {21, 4}, {20.3f, 6.5f}, {18.5f, 8.3f}, {16, 9}, {13.5f, 8.3f}, {11.7f, 6.5f}, {11, 4}};
        constexpr float K = 3.0f, HALF = 3.0f;
        for (int pass = 0; pass < 2; ++pass)
            for (int y = 6; y < VH - 6; ++y)
                for (int x = 6; x < VW - 6; ++x) {
                    const float off = pass == 0 ? 3.0f : 0.0f;
                    const float u = static_cast<float>(x) + 0.5f - off - (VW - 32 * K) / 2, v = static_cast<float>(y) + 0.5f - off - (VH - 32 * K) / 2;
                    for (size_t i = 0; i + 1 < std::size(PTS); ++i) {
                        const float ax = PTS[i][0] * K, ay = PTS[i][1] * K, dx = PTS[i + 1][0] * K - ax, dy = PTS[i + 1][1] * K - ay;
                        const float t = std::clamp(((u - ax) * dx + (v - ay) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
                        const float ex = u - ax - t * dx, ey = v - ay - t * dy;
#if defined(__WIIU__)
                        if (ex * ex + ey * ey <= HALF * HALF) px[ee_byte_addr(static_cast<uint32_t>(y * W + x))] = pass == 0 ? SHADOW : TEXT;
#else
                        if (ex * ex + ey * ey <= HALF * HALF) px[y * W + x] = pass == 0 ? SHADOW : TEXT;
#endif
                    }
                }
        return;
    }
    const uint8_t* const WORDS[PIC_COUNT][3] = {{P, C, PLUS}, {G, F, X}, {P, S_, TWO}, {P, C, PLUS}, {P, A, D}, {E, X, P}, {N, E, W_}, {A, B, C}, {P, C, PLUS}};
    const uint8_t* const* GLYPHS = WORDS[which < PIC_COUNT ? which : 0];
    constexpr int S = 7, GW = 5 * S, GAP = S, TW = 3 * GW + 2 * GAP;
    constexpr int X0 = (VW - TW) / 2, Y0 = (VH - 7 * S) / 2;
    for (int pass = 0; pass < 2; ++pass) {  // the shadow, then the letters
        const int off = pass == 0 ? 3 : 0;
        for (int g = 0; g < 3; ++g)
            for (int row = 0; row < 7 * S; ++row)
                for (int col = 0; col < GW; ++col)
                    if ((GLYPHS[g][row / S] >> (4 - col / S)) & 1) {
                        const int x = X0 + g * (GW + GAP) + col + off, y = Y0 + row + off;
#if defined(__WIIU__)
                        px[ee_byte_addr(static_cast<uint32_t>(y * W + x))] = pass == 0 ? SHADOW : TEXT;
#else
                        px[y * W + x] = pass == 0 ? SHADOW : TEXT;
#endif
                    }
    }
}
}  // namespace

// orig: (none) — enhancement (advanced.h)
bool advanced_picture(uint32_t sector, uint32_t buf) {
    if (sector < PICTURE_SECTOR || sector >= PICTURE_SECTOR + PIC_COUNT) {
        advanced_picture_take(buf);  // a game picture read there: no longer ours
        return false;
    }
    picture_placeholder(buf, sector - PICTURE_SECTOR);
    for (uint32_t& b : g_fresh_pictures)
        if (b == 0 || b == buf) {
            b = buf;
            break;
        }
    return true;
}

// orig: (none) — enhancement (advanced.h)
bool advanced_picture_take(uint32_t buf) {
    for (uint32_t& b : g_fresh_pictures)
        if (b == buf) {
            b = 0;
            return true;
        }
    return false;
}

// orig: (none) — the pictures' host side of one pause menu (its buffers holding one of ours), as controls_menu_state
void advanced_menu_state(std::any* out, const std::any* in) {
    using S = std::array<uint32_t, std::size(g_fresh_pictures)>;
    S here;
    std::copy(std::begin(g_fresh_pictures), std::end(g_fresh_pictures), here.begin());
    if (out != nullptr) *out = here;
    const S* const s = in != nullptr ? std::any_cast<S>(in) : nullptr;
    const S v = s != nullptr ? *s : S{};
    std::copy(v.begin(), v.end(), std::begin(g_fresh_pictures));
}

// orig: (none) — enhancement (advanced.h)
void advanced_save_written(int32_t slot) {
    settings_load();
    if (save_system::items_write(slot, save_file_make()))  // (save<N>.pc, or the slot's .r1s: save_system.h)
        std::printf("[advanced] settings saved with save %d (%s)\n", slot, save_file_path(slot).c_str());
}

// orig: (none) — enhancement (advanced.h)
void advanced_save_loaded(int32_t slot) {
    settings_load();
    own_options_forget();
    language_game_state_read();  // (the Subtitles choice over the save's)
    // (each owner's state of the save before is dropped, the items read, then each owner told: level_slots.cpp, mod_code.cpp,
    // quick_rings.cpp, session_runtime.cpp)
    std::vector<uint8_t> d;
    const bool have = save_system::items_read(slot, d);
    if (save_file_apply(have ? &d : nullptr) == save_system::Applied::Ok) {
        if (lbu(CONTROLS) != 0 && lbu(MOVEMENT) == 0) sb(MOVEMENT, 1);  // (Aiming = Modern needs the strafe)
        std::printf("[advanced] settings loaded with save %d (mode %s)\n", slot,
                    g_game_mode == GAME_MODE_ORIGINAL ? "Original" : g_game_mode == GAME_MODE_MODERN ? "Modern" : "unknown");
    }
}

// orig: (none) — enhancement (src/host/level_slots.h)
bool advanced_save_file_read(int32_t slot, std::vector<uint8_t>& out) {
    return save_system::items_read(slot, out);
}

namespace {
void combo_table_sync();  // the wrench section below
void legs_update();       // the strafe's legs, below
void backpedal_show();
void backpedal_restore();
void items_frame();  // the PC's weapon actions, below
bool modern_aim();   // Aiming = Modern, below
}  // namespace

// orig: (none) — enhancement (advanced.h)
void advanced_frame() {
    if (g_advanced_disabled) return;
    settings_load();
    combo_table_sync();
    if (lw(OV(0x0015f5c4)) == 0) quick_rings_sanitize();  // (#178: a place holding an item that cannot be held emptied, in a level)
    items_frame();
    vibration_frame(online::coupled ? online::device.vibration : lbu(VIBRATION),
                        online::coupled ? online::device.triggers : lbu(TRIGGERS), modern_aim());
    if (online::coupled) return;
    for (uint32_t i = 0; i < ROW_COUNT; ++i)
        if (row_value_p1(SETTINGS_ROWS[i]) != g_saved[i]) {
            settings_save();
            break;
        }
}

// orig: (none) — enhancement (src/host/quick_rings.h): Quick Select Rings, a row of the pause menu's Advanced page
int quick_rings_count() {
    if (g_advanced_disabled) return 1;
    settings_load();
    return lbu(QS_RINGS) != 0 ? 3 : 1;
}

// orig: (none) — enhancement (advanced.h)
namespace {
bool g_world_pause_off = false;  // (free mode, F5)
}  // namespace
void advanced_world_pause_off(bool off) { g_world_pause_off = off; }

bool advanced_world_paused() {
    player_parts_need(kPartHud | kPartPad);
    if (g_world_pause_off || (!online::session && mp::players_on())) return false;
    if (lbu(QS_PAUSE) == 0) return false;
    if (online::coupled && mp::players_quick_open()) return true;
    if ((lwu(0x0013c940 + 0x1c0) & 0x10) == 0) return false;  // triangle held
    // the quick select (slot 3 of the HUD's elements, its update +0x14: 0x237ba0, or 0x238b80
    // for the one the hero opens in his other mode)
    const uint32_t update = lwu(OV(0x0017dc50) + 3 * 0x90 + 0x14);
    return update != 0 && (update == OVF(0x00237ba0) || update == OVF(0x00238b80));
}

// orig: (none) — enhancement (advanced.h)
bool advanced_vendor_buy_all() {
    if (g_advanced_disabled) return false;
    settings_load();
    return lbu(VENDOR_ALL) != 0;
}

// orig: (none) — enhancement (advanced.h)
bool advanced_cut_content() {
    if (g_advanced_disabled) return false;
    settings_load();
    return lbu(CUT_CONTENT) != 0;
}

// orig: (none) — enhancement (advanced.h)
bool advanced_corrected_texts() {
    if (g_advanced_disabled) return false;
    settings_load();
    return lbu(CORRECTED_TEXTS) != 0;
}

// orig: (none) — enhancement (advanced.h)
bool advanced_fixes102() {
    if (g_advanced_disabled) return false;
    settings_load();
    return lbu(FIXES102) != 0;
}

// orig: (none) — enhancement (advanced.h)
bool advanced_gameplay102() {
    if (g_advanced_disabled) return false;
    settings_load();
    return lbu(GAMEPLAY102) != 0;
}

// orig: (none) — enhancement (advanced.h)
bool advanced_skip_cutscenes() {
    if (g_advanced_disabled) return false;
    settings_load();
    return lbu(SKIP_SCENES) != 0;
}

// orig: (none) — enhancement (advanced.h)
bool advanced_original_fades() {
    if (g_advanced_disabled) return g_fades_disabled >= 0 ? g_fades_disabled != 0 : fades_env() == 1;
    settings_load();
    return lbu(FADES) != 0;
}

// orig: (none) — enhancement (advanced.h)
void advanced_set_original_fades(bool on) {
    if (g_advanced_disabled) {
        g_fades_disabled = on ? 1 : 0;
        return;
    }
    settings_load();
    sb(FADES, on ? 1u : 0u);
}

// --- The modern controls ----------------------------------------------------------
// With Controls = Modern, in gameplay (game mode 0): L2 held aims — the game no longer sees L2 (no
// first-person view on it: L1 keeps it), Ratchet turns to the camera's heading (0x166dd8, the
// heading the game's own crouch walk turns to with L2 / R2) and keeps facing it while the left
// stick moves him in any direction at a reduced speed; the right stick, which turns the camera in
// the original, turns the aim with it. R2 fires: it is the circle button to the game (circle
// still works). In the menus nothing changes (circle there confirms Quit Game).

namespace {
constexpr uint32_t PAD = 0x0013c940;
constexpr float AIM_SPEED = 1.0f;              // the move speed while aiming, of the stick's (0.7 felt slow)
constexpr float LEG_TWIST_SIGN = 1.0f;         // the turn's sense in the joints' space (see advanced_pose_hook)
constexpr float AIM_SNAP = 0.6f;               // within this of the aim (radians) Ratchet is put on it
constexpr float AIM_DISTANCE = 80.0f;          // the screen's centre ray, this far from the camera
bool g_aim_button = false;                     // L2 held (taken from the game's view)
bool g_aim_turned = false;                     // the hero's turn spring ran this frame
bool g_strafe_flip = false;                    // the flip 0xb under way came from the strafe
bool g_aim_was = false;                        // aiming (as of the camera's update)
float g_aim_yaw = 0.0f;                        // the aim's heading (the camera is held on it)
bool g_pitch_was = false;                      // the modern aim (its pitch) held last frame
AdvancedHostInput g_host_in;                   // the host's input of this game frame (the Direct mouse, the PC actions)

// orig: (none) — enhancement: the Direct mouse's x angle `dx` (right positive) as a heading change that turns the view
// on the screen with the mouse: the heading grows to the left (measured: the game's stick, with its Camera option at 1,
// turns the view against the stick, the way the camera orbits), the other way in the mirrored levels (0x15edb4: the
// screen's left and right swapped). The game's own Camera options are the stick's, not the mouse's: Invert Look is.
float mouse_yaw(float dx) { return lbu(0x0015edb4) != 0 ? dx : -dx; }

// orig: (none) — enhancement: R&C 3's stick tilt (UYA 0x4ea9a8): the mean of the stick's square and
// round lengths, at most 1 (R&C1 0x211830: the round length) — full sooner on the diagonals
float rac3_tilt() {
    const float x = hero_view().stick_move.x, y = hero_view().stick_move.y;
    const float sq = abs_f(x) < abs_f(y) ? abs_f(y) : abs_f(x);
    const float t = (sq + sqrt_f(x * x + y * y)) * 0.5f;
    return t < 1.0f ? t : 1.0f;
}

// orig: (none) — enhancement: the hero's states the aim works in: on the ground, standing or
// moving (0 standing, 2 running, 3 stopping, 0x73 the slower run), and the jump family's
// (jump_update, 0x217970 block 0x21ead0: 7, 9..0x12, 0x1c, 0x3c, 0x49, 0x4c, 0x5e, 0x69)
bool modern_aim() { return (lbu(CONTROLS) == 1 || lbu(CONTROLS) == 2) && lbu(MOVEMENT) != 0; }  // orig: (none) — Aiming = Modern
bool lock_mode() { return lbu(CONTROLS) == 3 && lbu(MOVEMENT) != 0; }  // orig: (none) — the Lock-Strafe Mode (docs/advanced.md)

// orig: (none) — enhancement: the states the strafe works in (#129: also Clank's and Giant Clank's stand and walk, the 0x43
// set's 0x43 / 0x44 / 0x50 and the 0x5a set's 0x5a / 0x5b; their jumps 0x49 / 0x4c / 0x5e are the jump family's)
bool aim_state(int32_t st) {
    if (st == 0 || st == 2 || st == 3 || st == 0x73) return true;
    if (st == 0x43 || st == 0x44 || st == 0x50 || st == 0x5a || st == 0x5b) return true;
    return st == 7 || (st >= 9 && st <= 0x12) || st == 0x1c || st == 0x3c || st == 0x49 || st == 0x4c || st == 0x5e || st == 0x69;
}

// orig: (none) — enhancement: the hero on a magnetic surface with the Magneboots (#136): the ground's surface type 2 with
// the boots on (+0x308, hero_surface_update 0x20b960), or a ground mode of its own (+0x20b3: 1 the magnetic walk along the
// surface's normal, set in the walk 0x3f and its stance / jump 0x70 / 0x71 too, sub_00233440; 2 the down axis toward a
// point). There the hero's frame is the surface's: his heading +0x98 is in it and "horizontal" is along it, so the modern
// controls' rules made for the world's up (the aim's heading and pitch held on the camera's, R&C 3's run speed, turn and
// stop on the world's x / y) are not applied: the original's own rules hold there
bool on_magnet() { return hero_view().move_mode != 0 || hero_view().half_308 != 0; }

// --- The Lock-Strafe Mode of R&C 3 and Deadlocked ("Blocco spostamento") ---
// The mode itself is the engine's (rac::control::Lock: the stick, the limits, the camera's place, the aim assist, the two
// games' numbers); here are RAC1's conditions, its buttons, its collision and its mobys. docs/advanced.md, Lock-Strafe.
struct LockLocal {  // (each hero's own: HeroLocal)
    rac::control::Lock lock;
    rac::control::LockFrame frame;      // the last camera step's
    float view = 0.0f;                  // 0..1: the view eased onto the mode's place
    float height = 0.0f, distance = 0.0f;  // the place's, kept for the ease out
    uint32_t target = 0;                // the aim assist's moby last frame, its place and the hero's
    Vec4 target_at{}, hero_at{};
};
LockLocal g_lock;

// orig: (none) — enhancement: Modern's Aim Height, in units over its own
float aim_height() {
    const int v = lbu(AIM_HEIGHT);
    return static_cast<float>(v < 16 ? v : v - 21) * 0.1f;
}

// orig: (none) — enhancement: Modern's Aim Distance, behind the pivot over the shoulder; centred, the follow distance moved by as
// much as this is from 3
float aim_distance() {
    const int v = lbu(AIM_DISTANCE_ROW);
    return 3.0f + static_cast<float>(v < 7 ? v : v - 8) * 0.5f;
}

// orig: (none) — enhancement: Modern's Side Offset, to the right on the screen (over the shoulder alone)
float aim_side() {
    const int v = lbu(AIM_SIDE);
    return 0.75f + static_cast<float>(v < 4 ? v : v - 9) * 0.15f;
}

// orig: (none) — enhancement: the player's choices as the engine's settings
rac::control::Settings control_settings() {
    rac::control::Rac1Bytes b;
    const uint32_t c = lbu(CONTROLS);
    b.aiming = static_cast<uint8_t>(c == 3 ? 0 : c);
    b.movement = static_cast<uint8_t>(lbu(MOVEMENT));
    b.vibration = static_cast<uint8_t>(lbu(VIBRATION));
    b.triggers = static_cast<uint8_t>(lbu(TRIGGERS));
    rac::control::Settings s = rac::control::from_rac1(b);
    s.aim_height = aim_height();
    s.aim_distance = aim_distance();
    s.aim_side = aim_side();
    if (c != 3) return s;
    s.style = rac::control::Style::kLockStrafe;
    s.lock_layout = lbu(LOCK_BUTTONS) != 0 ? rac::control::LockLayout::kDeadlocked : rac::control::LockLayout::kRac3;
    s.lock_speed = static_cast<int>(lbu(LOCK_SPEED));
    s.lock_invert_pitch = lbu(LOCK_PITCH) != 0;
    s.lock_invert_yaw = lbu(LOCK_YAW) != 0;
    s.aim_assist = lbu(LOCK_ASSIST) != 0;
    return s;
}

// orig: (none) — enhancement: the hero's states the mode is suspended in (the original camera and buttons there): the ones
// with a movement or a camera of their own
bool lock_suspended_state(int32_t st) {
    if (0x18 <= st && st <= 0x1b) return true;                // hanging from a ledge
    if (0x24 <= st && st <= 0x26) return true;                // the Swingshot's aim, pull and swing
    if (0x28 <= st && st <= 0x2f) return true;                // the rails, the swing targets, the skate
    if (0x30 <= st && st <= 0x3a) return true;                // talking, swimming, riding a platform
    if (st == 0x3d || st == 0x3e || st == 0x3f) return true;  // dying, 0x3e, the narrow beam
    if (0x42 <= st && st <= 0x62 && st != 0x51) return true;  // a rail, Clank's and Giant Clank's, wading's set, under water
    if (0x63 <= st && st <= 0x68) return true;                // scripted: walking to a point, the bounce
    if (0x6a <= st && st <= 0x71) return true;                // drowning, the hoverboard, the magnetic stance and jump
    if (0x74 <= st && st <= 0x79) return true;                // a rail, the water, falling out of the level, a slide
    return (0x7b <= st && st <= 0x80) || st == 0x82;          // the warps, dying
}

// orig: (none) — enhancement: the mode wanted now: chosen, in gameplay, as Ratchet, alive, in a state that is not suspended
bool lock_wanted() {
    return lock_mode() && lw(OV(0x0015f5c4)) == 0 && hero_view().form == 0 && hero_view().health != 0 && !on_magnet() &&
           !lock_suspended_state(hero_view().state);
}

// orig: (none) — enhancement: an item that strafes in hand: any but the wrench (R&C 3's rule)
bool lock_weapon() { return hero_view().slots[0].item != 8 && hero_view().slots[0].item != 0; }

// orig: (none) — enhancement: the mode strafes: in force, a weapon in hand, and a state whose heading is the player's to
// hold (not the wrench's attacks, the skid, the side flips, a moby carried, the flight, whose own strafe the pad remap holds)
bool lock_strafing() {
    if (!g_lock.frame.active || !lock_wanted() || !lock_weapon()) return false;
    const int32_t st = hero_view().state;
    if ((0x13 <= st && st <= 0x16) || (0x20 <= st && st <= 0x22)) return false;
    return st != 0x1d && st != 0x40 && st != 0x41 && st != 0x51 && st != 0x72 && st != 0x7a && st != 0x81;
}

// orig: (none) — enhancement: the pad's buttons in the mode (rac::control::lock_remap: L2 looks, R1 fires, L1 jumps, R2
// crouches; or Deadlocked's), onto RAC1's: L1 looks, R1 crouches
uint32_t lock_pad(uint32_t held) {
    if (!lock_wanted()) return held;
    uint32_t out = rac::control::lock_remap(held, true, control_settings());
    // the look is for standing still (RAC1's states 1 and 0x1e, held); Deadlocked's L2 crouches when it does not look
    const int32_t st = hero_view().state;
    const bool standing = st == 0 || st == 1 || st == 0x1d || st == 0x1e || st == 0x72;
    if (!standing) out &= ~0x4u;
    else if ((out & 0x4u) != 0) out &= ~0x8u;
    if (st == 0x81 && lock_weapon()) out |= 0x1u;  // (the Thruster-Pack's flight: the original's own strafe, held)
    return out;
}
}  // namespace

// orig: (none) — decide only at the two original wheel requests. Raw
// Triangle stays available to interactions, the Vendor and Clank.
SelectDecision quick_tap_decide(bool press) {
    player_parts_need(kPartHud | kPartPad);
    // (one history, not one per hero: single player's alone)
    if (g_advanced_disabled || !lbu(TAP_MODE) || mp::players_on()) return {press, true};
    const uint32_t form = hero_view().form;
    if (lw(OV(0x0015f5c4)) || (form != 0 && form != 3) || !aim_state(hero_view().state) ||
        hero_view().slots[0].byte_3c == 2 || lw(OV(0x0015f594)) ||
        ((hero_view().byte_20ac || hero_view().byte_20a7) && !hero_view().half_1b2) ||
        lwu(OV(0x0017dc50) + 3 * 0x90 + 0x14)) {
        tap_state.ticks = 0;
        return {press, false};
    }
    const auto allowed = [](uint32_t item) {
        return item && item < kInventoryItems && inventory_view().owned[item] &&
               quick_rings_equip_ok(item) && mod_code_weapon_allowed(item);
    };
    const auto equipped = hero_view().slots[0].item.as<uint32_t>();
    if (equipped != tap_state.observed && allowed(equipped)) tap_state.observe(equipped);
    const auto action = tap_state.update(press, lwu(PAD + 0x1c0) & 0x10, lwu(PAD + 0x1b8) & 0x10,
                                         std::max(1, frame_scale_i(9)));
    if (action == QuickTap::Tap) {
        const auto item = tap_state.choose(lbu(TAP_MODE) == 1 ? 2 : 3, allowed);
        if (item && item != equipped) {
            if (item == 0x18) hero_view().byte_1ff5 = 1;
            else hero_view().slot_requests[0] = item;
            const auto row = item * 0x18 + OV(0x001c40b0);
            if (lhu(row + 8) && inventory_view().ammo[item] > lhu(row + 0xe))
                inventory_view().ammo[item] = lhu(row + 0xe);
        }
    }
    return {action == QuickTap::Wheel, false};
}

// orig: (none) — enhancement (advanced.h)
uint32_t advanced_pad_remap(uint32_t pad, uint32_t held) {
    if (pad != PAD) return held;
    settings_load();
    g_aim_button = false;
    // only with Movement = RAC 3, in gameplay (circle confirms Quit Game in the menus)
    if (lbu(MOVEMENT) == 0 || lw(OV(0x0015f5c4)) != 0) return held;
    if (lock_mode()) return lock_pad(held);
    // as Ratchet, Clank and Giant Clank (the hero's form +0x20a4: 1 / 2; #129: their stand and walk are aim_state's too,
    // L1 keeps their first-person view 1, R2 is Giant Clank's missiles); not in the Hologuise (3), whose states have no strafe
    if (2 < hero_view().form) return held;
    // on the hoverboard (its states 0x6b..0x6f: Rilgar's and Kalebo III's own code) L2 and R2 stay the game's: they are two
    // of the board's four tricks (its trick code reads R1, L2, R2 and L1 of the pad: L5:0x253850), and the skill point
    // "Tricky" (the Twisty McMarx, 0x13d40f) needs all four in one jump (#28); the board has no strafe or aim
    const int32_t st = hero_view().state;
    if (0x6b <= st && st <= 0x6f) return held;
    // in the Thruster-Pack's flight (state 0x81: crouch_update, 0x21e628, and the follow camera's 0x81 branch read L2 / R2
    // of the pad) the original has a strafe of its own on them, Ratchet held on the camera's heading: it was lost with any
    // Movement but Original. The game sees them there; Aiming = Modern keeps R2 as the fire button, L2 strafes
    if (st == 0x81) {
        if (modern_aim() && (held & 0x2u) != 0) held = (held & ~0x2u) | 0x20u;
        return held;
    }
    if (modern_aim()) {                     // Aiming = Modern: L2 aims (strafing), R2 fires (circle)
        const rac::control::Remapped m = rac::control::remap(held, true, control_settings());
        g_aim_button = m.aim;
        return m.held;
    }
    g_aim_button = (held & 0x3u) != 0;      // R&C 3's strafe on L2 or R2 (UYA hero_tick 0x4ea708: pad & 3)
    return held & ~0x3u;                    // L2 / R2 not seen as such (L1 / R1 keep the view / crouch)
}

// orig: (none) — enhancement (advanced.h)
bool advanced_strafing() {
    if (lock_mode()) return lock_strafing();
    const int32_t st = hero_view().state;
    // (with the modern aim also the gloves' standing throw 0x23: the aim held through it, so the
    // gloves' camera aim and its pitch are those of the reticle when the throw leaves the hand)
    // (not on a magnetic surface, #136: there L2 does nothing, as the original's crouch walk turn does not either)
    return g_aim_button && lbu(MOVEMENT) != 0 && lw(OV(0x0015f5c4)) == 0 && (aim_state(st) || (st == 0x23 && modern_aim())) &&
           !on_magnet();
}

// orig: (none) — enhancement (advanced.h)
// (the Lock-Strafe Mode's shots go to the reticle in every state it is in force, also those without its strafe: hit, for half a
// second (0x16), they left level along his facing, wherever the reticle was, #221)
bool advanced_aiming() {
    if (lock_mode()) return g_lock.frame.active && lock_wanted() && lock_weapon();
    return modern_aim() && advanced_strafing();
}

// orig: (none) — enhancement (advanced.h)
float advanced_throw_yaw(float facing) { return advanced_aiming() && g_aim_was ? g_aim_yaw : facing; }

// orig: (none) — enhancement (advanced.h)
int advanced_lock_heading(float range, float& yaw) {
    const uint32_t item = hero_view().slots[0].item.as<uint32_t>();
    if (range != 11.0f || item == 8 || !g_aim_was) return 0;
    const bool punch = item == 0x12;
    // (Modern's strafe does not cover the punch's state: its button held is enough)
    if (!advanced_aiming() && !(punch && modern_aim() && g_aim_button && !on_magnet())) return 0;
    yaw = g_aim_yaw;
    return punch ? 2 : 1;
}

// orig: (none) — enhancement (advanced.h)
float advanced_turn_target(float target, float& k, float& d, float& vmax) {
    if (!advanced_strafing()) return target;
    g_aim_turned = true;
    // a stiffer spring than the crouch walk's turn to the camera (0x217970, block 0x21e628: k
    // 0.017, d 0.3, 4.7 vm), so that Ratchet keeps up with the aim turned by the right stick
    const float t = lwc1(0x0015ed64);
    k = t * 0.06f;
    d = t * 0.45f;
    vmax = lwc1(0x0015ed6c) * 14.0f;
    const float aim = g_aim_was ? g_aim_yaw : camera_view().angles.z;
    // close to the aim: held on it (a spring trails a turning aim); else the spring turns him
    if (abs_f(angle_sub(aim, hero_view().rot.z)) < AIM_SNAP) {
        hero_view().rot.z = aim;
        hero_view().yaw_vel = 0.0f;
    }
    return aim;
}

// orig: (none) — enhancement (advanced.h)
void advanced_move_speed() {
    if (advanced_rac3_movement()) {
        // R&C 3 (UYA 0x4eadd0): the run's speed proportional to
        // the stick, 6.17 u/s at full tilt (R&C1: the table's two steps, 0.9 / 5.7); state 0x73 as
        // R&C1's (x0.8, at least 2.5); not in state 0x3f
        const int32_t st = hero_view().state;
        if (st != 0x3f && 0.0f < hero_view().target_speed) {
            const float fs = lwc1(0x0015ed6c);
            float v = 6.17f * fs * rac3_tilt();
            if (st == 0x73) {
                v = v * 0.8f;
                if (v < fs * 2.5f) v = fs * 2.5f;
            }
            hero_view().target_speed = v;
        }
    }
    if (advanced_strafing()) hero_view().target_speed = hero_view().target_speed * AIM_SPEED;
}

// orig: (none) — enhancement (advanced.h)
float advanced_strafe_accel(float up) {
    if (hero_view().form == 0 || hero_view().form > 2 || !advanced_strafing()) return up;
    const int32_t st = hero_view().state;
    if (st != 0x44 && st != 0x50 && st != 0x5b) return up;
    return lwc1(0x0015ed70) * 7.5f;  // (the walks' own step, fs70 x 7.5 x their turn cut: wade_update, clank_walk_update)
}

// orig: (none) — enhancement (advanced.h)
void advanced_aim_before_hero() {
    g_aim_turned = false;
    // a strafe flip ends with the state 0xb: any later 0xb (R1's crouch flip) is the original's
    if (hero_view().state != 0xb) g_strafe_flip = false;
    backpedal_restore();
}

namespace {
constexpr float AIM_TURN_RATE = 0.045f;          // radians a frame at full right stick (about 2.7 rad/s)
float g_saved_rx = 0.0f;                         // the right stick's x, kept from the camera while aiming
float g_saved_ry = 0.0f;                         // and its y
float g_aim_pitch = 0.0f;                        // the aim's pitch (the camera is held on it)
constexpr float AIM_PITCH_RATE = 0.03f;          // radians a frame at full right stick
constexpr float AIM_PITCH_MIN = -0.75f, AIM_PITCH_MAX = 0.55f;  // looking down / up
constexpr float AIM_PIVOT_HEIGHT = 1.2f;         // the camera turns in pitch about this point above the hero
constexpr int32_t PITCH_RELEASE_FRAMES = 30;
constexpr float AIM_PITCH_SIGN = -1.0f;          // vec_rotate_axis's sense about the side row (measured)     // after the aim, the pitch eased back to the camera's own
int32_t g_pitch_release = 0;

// orig: (none) — enhancement: the pitch of the camera's forward row (+0) of the camera `cam`
// (atan2_f(x, y) is atan2(y, x), as the game uses it: `yaw = atan2_f(dir.x, dir.y)` in the Blaster)
float camera_pitch(uint32_t cam) { return atan2_f(sqrt_f(lwc1(cam) * lwc1(cam) + lwc1(cam + 4) * lwc1(cam + 4)), lwc1(cam + 8)); }

// orig: (none) — enhancement: the camera `cam` turned rigidly by `a` about its side row (+0x10)
// through the point (px, py, pz): its rows and its position
void camera_pitch_turn(uint32_t cam, float a, float px, float py, float pz) {
    const Vec4 axis = V(cam + 0x10);
    for (uint32_t r = 0; r < 0x30; r += 0x10) vec_rotate_axis(V(cam + r), V(cam + r), axis, a);
    Vec4 rel = Vec4{lwc1(cam + 0x30) - px, lwc1(cam + 0x34) - py, lwc1(cam + 0x38) - pz, 0.0f};
    vec_rotate_axis(rel, rel, axis, a);
    swc1(cam + 0x30, px + rel.x);
    swc1(cam + 0x34, py + rel.y);
    swc1(cam + 0x38, pz + rel.z);
}
constexpr int32_t RELEASE_FRAMES = 60;           // after the aim, the view eased from it to the camera's own heading
int32_t g_release = 0;                           // frames of that left
constexpr float STICK_TURN = 0.2f;               // the right stick's x past this: the player turning the camera

// orig: (none) — enhancement: (x, y) of the vector at `a` turned by `c` / `s` about the up axis
void turn_vec(uint32_t a, float c, float s) {
    const float x = lwc1(a), y = lwc1(a + 4);
    swc1(a, x * c - y * s);
    swc1(a + 4, x * s + y * c);
}
// orig: (none) — enhancement: the point at `a` turned about the up axis through (px, py)
void turn_point(uint32_t a, float px, float py, float c, float s) {
    const float x = lwc1(a) - px, y = lwc1(a + 4) - py;
    swc1(a, px + x * c - y * s);
    swc1(a + 4, py + x * s + y * c);
}
}  // namespace

namespace {
// orig: (none) — enhancement: the mode's pivot, `height` over the hero, under a ceiling where there is one (R&C 3 0x411538)
Vec4 lock_pivot(float height) {
    const Vec4 chest = Vec4{hero_view().pos.x, hero_view().pos.y, hero_view().pos.z + 1.0f, 0.0f};
    Vec4 pivot = Vec4{chest.x, chest.y, hero_view().pos.z + height, 0.0f};
    if (chest.z < pivot.z && segment_collide_v(chest, pivot, 0x94, hero_view().moby, nullptr) != 0) {
        pivot.z = coll_hit_point().z - 0.2f;
        if (pivot.z < chest.z) pivot.z = chest.z;
    }
    return pivot;
}
// orig: (none) — enhancement: the aim's forward (the pitch positive down)
Vec4 lock_forward(float yaw, float pitch) {
    const float c = cos_vu(pitch);
    return Vec4{cos_vu(yaw) * c, sin_vu(yaw) * c, -sin_vu(pitch), 0.0f};
}
// orig: (none) — enhancement: an enemy, as the Devastator's homing takes one (0x1aba00's list: alive, the targets' flag 0x1000,
// the class's kind 5, so no crates), its point to `at`: the position raised by its first pvar block's +0x10, else 0.5
bool lock_enemy(uint32_t m, Vec4& at) {
    if (m == 0 || m == hero_view().moby || static_cast<int8_t>(lbu(m + 0x20)) < 0 || (lhu(m + 0x34) & 0x1000u) == 0) return false;
    const uint32_t info = lwu(m + 0x24);
    if (info == 0 || lh(info + 0x46) != 5) return false;
    const uint32_t pv = moby_pvar_word0(m);
    at = Vec4{lwc1(m + 0x10), lwc1(m + 0x14), lwc1(m + 0x18) + (pv != 0 ? lwc1(pv + 0x10) : 0.5f), 0.0f};
    return true;
}
// orig: (none) — enhancement: the aim assist's target: the enemy the aim's ray meets (score 1), else the best in the cone
// with nothing in between; the measures rac::control::Lock takes
void lock_target(rac::control::LockInput& in, const rac::control::LockTuning& t) {
    const Vec4 eye = camera_view().position.ref(), hero = hero_view().pos.ref();
    const Vec4 f = lock_forward(g_lock.frame.yaw, g_lock.frame.pitch);
    uint32_t best = 0;
    Vec4 at{};
    float score = 0.0f;
    const Vec4 far = Vec4{eye.x + f.x * t.range, eye.y + f.y * t.range, eye.z + f.z * t.range, 0.0f};
    if (segment_collide_v(eye, far, 0, hero_view().moby, nullptr) != 0 && lock_enemy(coll_hit_moby(), at)) {
        best = coll_hit_moby();
        score = 1.0f;
    } else {
        const float cone = cos_vu(rac::control::lock_cone(in.fov, t));
        float cost = 1e9f;
        for (uint32_t p = OV(0x001aba00); lwu(p) != 0; p += 4) {  // (the game's list of live targets, 0-terminated)
            const uint32_t m = lwu(p);
            Vec4 a;
            if (!lock_enemy(m, a)) continue;
            const float dx = a.x - eye.x, dy = a.y - eye.y, dz = a.z - eye.z, d = sqrt_f(dx * dx + dy * dy + dz * dz);
            if (d < 0.5f || t.range < d) continue;
            const float s = rac::control::lock_score((dx * f.x + dy * f.y + dz * f.z) / d, cone);
            if (s <= 0.0f || cost <= d * (2.0f - s)) continue;
            if (segment_collide_v(eye, a, 0, hero_view().moby, nullptr) != 0 && coll_hit_moby() != m) continue;
            cost = d * (2.0f - s);
            best = m;
            score = s;
            at = a;
        }
    }
    if (best != 0) {
        in.target = true;
        in.score = score;
        const float dx = at.x - eye.x, dy = at.y - eye.y, dz = at.z - eye.z;
        in.distance = sqrt_f(dx * dx + dy * dy + dz * dz);
        if (best == g_lock.target) {  // this frame's movement of the hero against the target's, along the aim's left and up
            const float mx = (hero.x - g_lock.hero_at.x) - (at.x - g_lock.target_at.x), my = (hero.y - g_lock.hero_at.y) - (at.y - g_lock.target_at.y),
                        mz = (hero.z - g_lock.hero_at.z) - (at.z - g_lock.target_at.z);
            const float cy = cos_vu(g_lock.frame.yaw), sy = sin_vu(g_lock.frame.yaw), cp = cos_vu(g_lock.frame.pitch), sp = sin_vu(g_lock.frame.pitch);
            in.rel_left = my * cy - mx * sy;
            in.rel_up = (mx * cy + my * sy) * sp + mz * cp;
        }
    }
    g_lock.target = best;
    g_lock.target_at = at;
    g_lock.hero_at = hero;
}

// orig: (none) — enhancement: the mode's step, once a frame before the camera's update: `rx`, `ry` the right stick
void lock_step(float rx, float ry) {
    const uint32_t cam = camera_view().active;
    const rac::control::Settings s = control_settings();
    rac::control::LockTuning t = rac::control::lock_tuning(s.lock_layout);
    t.invert_yaw = t.invert_pitch = false;  // (Normal here: the view turns where the stick points)
    rac::control::LockInput in;
    // (the follow camera only: the level's fixed cameras, the first-person look and the scripted ones suspend it)
    in.allowed = lock_wanted() && cam != 0 && camera_at(cam).type == 0 && lw(OV(0x0016c06c)) == 0;
    if (in.allowed) {
        in.weapon = lock_weapon();
        in.rx = rx;
        in.ry = ry;
        in.mouse_yaw = g_host_in.look_x != 0.0f ? mouse_yaw(g_host_in.look_x) : 0.0f;
        in.mouse_pitch = g_host_in.look_y;
        in.camera_yaw = camera_view().angles.z;
        in.camera_pitch = -camera_pitch(cam);
        const int32_t st = hero_view().state;
        in.airborne = st == 7 || (9 <= st && st <= 0x12) || st == 0x1c || st == 0x3c || st == 0x69;
        in.above_ground = in.airborne ? hero_view().pos.z - hero_view().ground_z : 0.0f;
        if (in.above_ground < 0.0f) in.above_ground = 0.0f;
        if (g_lock.frame.active) {
            // the wall behind: the ray from the pivot along the view's offset, 0.5 longer (R&C 3 0x411538)
            const Vec4 pivot = lock_pivot(g_lock.frame.height), f = lock_forward(g_lock.frame.yaw, g_lock.frame.pitch);
            // and a second one that ends 0.6 lower, so that a ledge just under the camera does not cover the hero (RAC1's
            // ground has many behind him; R&C 3 casts only the first)
            const float len = t.back + 0.5f;
            for (const float low : {0.0f, 0.6f}) {
                const Vec4 end = Vec4{pivot.x - f.x * len, pivot.y - f.y * len, pivot.z - f.z * len - low, 0.0f};
                if (segment_collide_v(pivot, end, 0x94, hero_view().moby, nullptr) == 0) continue;
                Vec4 d;
                vec3_sub(d, coll_hit_point(), pivot);
                const float w = vec3_length(d) - 0.5f, wall = w < 0.0f ? 0.0f : w;
                if (in.wall < 0.0f || wall < in.wall) in.wall = wall;
            }
            if (s.aim_assist && in.weapon) lock_target(in, t);
        }
    }
    if (!in.target) g_lock.target = 0;
    g_lock.frame = g_lock.lock.step(s, in, t);
    if (g_lock.frame.active) {
        g_lock.height = g_lock.frame.height;
        g_lock.distance = g_lock.frame.distance;
    }
}
}  // namespace

// orig: (none) — enhancement (advanced.h)
void advanced_aim_before_camera() {
    player_parts_need(kPartPad);
    if (lock_mode() || g_lock.frame.active) lock_step(lwc1(PAD + 0x100), lwc1(PAD + 0x104));
    const bool lock = g_lock.frame.active;
    // the strafe holds the heading (the right stick's x turns it); the modern aim and the Lock-Strafe Mode also the pitch
    const bool aim = lock || advanced_strafing(), pitch_aim = lock || (aim && modern_aim());
    if (aim && !g_aim_was) {
        g_aim_yaw = camera_view().angles.z;
        g_release = 0;
    }
    if (pitch_aim && !g_pitch_was) {
        const uint32_t cam = camera_view().active;
        g_aim_pitch = cam != 0 ? camera_pitch(cam) : 0.0f;
        g_pitch_release = 0;
    }
    if (!aim && g_aim_was) g_release = RELEASE_FRAMES;
    if (!pitch_aim && g_pitch_was) g_pitch_release = PITCH_RELEASE_FRAMES;
    g_aim_was = aim;
    g_pitch_was = pitch_aim;
    g_saved_rx = lwc1(PAD + 0x100);
    g_saved_ry = lwc1(PAD + 0x104);
    if (!aim) return;
    if (lock) {  // the mode's own aim (lock_step), nothing of the stick and the mouse left to the camera
        g_aim_yaw = g_lock.frame.yaw;
        g_aim_pitch = -g_lock.frame.pitch;
        g_host_in.look_x = g_host_in.look_y = 0.0f;
        swc1(PAD + 0x100, 0.0f);
        swc1(PAD + 0x104, 0.0f);
        return;
    }
    // the right stick turns the aim (the camera's own stick turn, 0x2e89b0, sees no x), the same way
    // as the camera: its input a = x, negated when the option 0x15ede0 is 0, turns the heading by +a
    // (measured: RAC1_SIM_INPUT=stick)
    const float a = lw(0x0015ede0) == 0 ? -g_saved_rx : g_saved_rx;
    g_aim_yaw = angle_add(g_aim_yaw, a * AIM_TURN_RATE);
    // the Direct mouse (#117): its angle added as it is, the view turning with the mouse (mouse_yaw; the modern aim
    // at the aim's sensitivity, the strafe at the camera's); taken from the camera
    const float mx = pitch_aim ? g_host_in.aim_x : g_host_in.look_x;
    if (mx != 0.0f) g_aim_yaw = angle_add(g_aim_yaw, mouse_yaw(mx));
    g_host_in.look_x = 0.0f;
    swc1(PAD + 0x100, 0.0f);
    if (!pitch_aim) return;  // the strafe leaves the pitch to the camera
    // its y the aim's pitch, the same way as the camera (its input b = y, negated unless the option
    // 0x15eddc is 0, pitches the view by -b), held where it is let go (the camera's own pitch springs
    // back to its rest: 0x2e8bb8)
    const float b = lw(0x0015eddc) == 0 ? g_saved_ry : -g_saved_ry;
    float pitch = g_aim_pitch - b * AIM_PITCH_RATE;
    pitch = pitch - g_host_in.aim_y;  // (the Direct mouse: up looks up)
    g_host_in.look_y = 0.0f;
    if (pitch < AIM_PITCH_MIN) pitch = AIM_PITCH_MIN;
    if (AIM_PITCH_MAX < pitch) pitch = AIM_PITCH_MAX;
    g_aim_pitch = pitch;
    swc1(PAD + 0x104, 0.0f);
}

namespace {
// the aiming camera: aim_distance() behind the pivot above the hero, aim_side() to the right (on the screen: shoulder_side),
constexpr float SHOULDER_UP = 0.1f;      // this far up
constexpr float SHOULDER_RATE = 0.125f;  // eased in / out over 8 frames
float g_shoulder = 0.0f;
float g_raise = 0.0f, g_raise_by = 0.0f;  // the Aim Height's weight, eased as the shoulder's, and the height it eases,
float g_back_by = 0.0f;                   // with the Aim Distance's part, centred

// orig: (none) — enhancement: the Side Offset in the world: the mirrored levels (0x15edb4) draw the world's left on the screen's
// right, so the view goes to the world's left to stay over the right shoulder (issue #95)
float shoulder_side() { return lbu(0x0015edb4) != 0 ? -aim_side() : aim_side(); }

// orig: (none) — enhancement: the aiming view over the right shoulder (eased in while aiming, out
// after), and in any case kept out of the walls: when the view turned by the aim (or moved here)
// ends up behind a wall seen from the pivot above the hero, it is put in front of the wall. Only
// the view the renderer reads (0x166dc0) moves: the follow camera's own position is the state its
// springs go on from (writing it there drew the camera in after the aim). `modern`: the aim in either of Modern's views, put at
// the player's Aim Height, and centred moved by his Aim Distance; the wall test starts from the pivot as it was, so no ceiling is passed
void aim_shoulder(uint32_t cam, bool aiming, bool modern) {
    const float target = aiming ? 1.0f : 0.0f;
    if (g_shoulder < target) g_shoulder = g_shoulder + SHOULDER_RATE < target ? g_shoulder + SHOULDER_RATE : target;
    else g_shoulder = target < g_shoulder - SHOULDER_RATE ? g_shoulder - SHOULDER_RATE : target;
    const float w = g_shoulder * g_shoulder * (3.0f - 2.0f * g_shoulder);  // smoothstep
    Vec4 pivot = Vec4{hero_view().pos.x, hero_view().pos.y, hero_view().pos.z + AIM_PIVOT_HEIGHT, 0.0f};
    Vec4 pos = V(cam + 0x30);
    // the Lock-Strafe Mode's place: behind its pivot along the aim, eased in and out as the shoulder's
    if (g_lock.frame.active) g_lock.view = g_lock.view + SHOULDER_RATE < 1.0f ? g_lock.view + SHOULDER_RATE : 1.0f;
    else g_lock.view = 0.0f < g_lock.view - SHOULDER_RATE ? g_lock.view - SHOULDER_RATE : 0.0f;
    if (0.0f < g_lock.view) {
        const float k = g_lock.view * g_lock.view * (3.0f - 2.0f * g_lock.view);
        const Vec4 f = V(cam), at = lock_pivot(g_lock.height);
        pos.x = pos.x + (at.x - f.x * g_lock.distance - pos.x) * k;
        pos.y = pos.y + (at.y - f.y * g_lock.distance - pos.y) * k;
        pos.z = pos.z + (at.z - f.z * g_lock.distance - pos.z) * k;
        pivot = at;
    }
    const float side = shoulder_side();
    if (0.0f < w) {
        const Vec4 f = V(cam);  // the camera's forward row (already on the aim's heading and pitch)
        const float h = g_aim_yaw, dist = aim_distance();
        const Vec4 shoulder = Vec4{pivot.x - f.x * dist + sin_vu(h) * side, pivot.y - f.y * dist - cos_vu(h) * side,
                      pivot.z - f.z * dist + SHOULDER_UP, pos.w};
        pos.x = pos.x + (shoulder.x - pos.x) * w;
        pos.y = pos.y + (shoulder.y - pos.y) * w;
        pos.z = pos.z + (shoulder.z - pos.z) * w;
    }
    const float raise = modern ? aim_height() : 0.0f;
    const float back = modern && !aiming ? aim_distance() - 3.0f : 0.0f;
    if (raise != 0.0f || back != 0.0f) {
        g_raise_by = raise;
        g_back_by = back;
        g_raise = g_raise + SHOULDER_RATE < 1.0f ? g_raise + SHOULDER_RATE : 1.0f;
    } else g_raise = 0.0f < g_raise - SHOULDER_RATE ? g_raise - SHOULDER_RATE : 0.0f;
    if (0.0f < g_raise) {
        const float k = g_raise * g_raise * (3.0f - 2.0f * g_raise);
        pos.z = pos.z + g_raise_by * k;
        if (g_back_by != 0.0f) {
            const Vec4 f = V(cam);
            pos.x = pos.x - f.x * g_back_by * k;
            pos.y = pos.y - f.y * g_back_by * k;
            pos.z = pos.z - f.z * g_back_by * k;
        }
    }
    // out of the walls: the segment from the shoulder (the pivot moved right as far as the view is
    // over the shoulder) to the camera, with the follow camera's own collision flags (0x94,
    // camera_follow.cpp: what blocks the camera, not every plant and pole); backed against a wall,
    // the view ends beside the head, not in it, and is raised when very close
    const float h = g_aim_yaw;
    const Vec4 from = Vec4{pivot.x + sin_vu(h) * side * w, pivot.y - cos_vu(h) * side * w, pivot.z, 0.0f};
    if (segment_collide_v(from, pos, 0x94, hero_view().moby, nullptr) != 0) {
        const Vec4 hit = coll_hit_point();
        Vec4 d;
        vec3_sub(d, from, hit);
        const float len = vec3_length(d);
        const float back = len < 0.3f ? len : 0.3f;  // a margin in front of the wall
        if (0.0f < len) {
            pos.x = hit.x + d.x / len * back;
            pos.y = hit.y + d.y / len * back;
            pos.z = hit.z + d.z / len * back;
        }
        Vec4 r;
        vec3_sub(r, pos, from);
        const float near = vec3_length(r);
        if (near < 1.2f) pos.z = pos.z + (1.2f - near) * 0.6f;
    }
    camera_view().position.copy_from_ee(cam + 0x30);
    camera_view().position.x = pos.x;
    camera_view().position.y = pos.y;
    camera_view().position.z = pos.z;
}

// orig: (none) — enhancement: while aiming the camera held on the aim's pitch, turned about the point
// above the hero; after the aim eased back to its own pitch over PITCH_RELEASE_FRAMES
void aim_pitch_hold(uint32_t cam, bool aiming) {
    float weight = 1.0f;
    if (!aiming) {
        if (g_pitch_release <= 0) return;
        weight = static_cast<float>(g_pitch_release) / static_cast<float>(PITCH_RELEASE_FRAMES);
        weight = weight * weight * (3.0f - 2.0f * weight);  // smoothstep
        --g_pitch_release;
    }
    const float d = (g_aim_pitch - camera_pitch(cam)) * weight;
    if (abs_f(d) < 1e-5f) return;
    camera_pitch_turn(cam, d * AIM_PITCH_SIGN, hero_view().pos.x, hero_view().pos.y, hero_view().pos.z + AIM_PIVOT_HEIGHT);
}
}  // namespace

// orig: (none) — enhancement (advanced.h)
void advanced_aim_after_camera() {
    player_parts_need(kPartPad);
    swc1(PAD + 0x100, g_saved_rx);
    swc1(PAD + 0x104, g_saved_ry);
    // while aiming the camera is held on the aim. When the aim ends the follow camera's own state
    // (its points and offset, which kept following the hero) is turned onto the aim once; its
    // springs then reach the aim's heading in about 30 frames, while the view eases from the aim
    // back to the camera's own heading (a cut back to it was a jolt)
    const bool aiming = g_aim_was && (g_lock.frame.active || advanced_strafing());  // the heading held (strafe or aim)
    const bool modern = aiming && g_pitch_was;              // the pitch and the shoulder view too
    if (!aiming && g_release <= 0 && g_pitch_release <= 0 && g_shoulder <= 0.0f && g_raise <= 0.0f && g_lock.view <= 0.0f) return;
    const uint32_t cam = camera_view().active;
    if (cam == 0 || camera_at(cam).type != 0 || lw(OV(0x0016c06c)) != 0) {  // the follow camera only
        g_release = 0;
        g_pitch_release = 0;
        g_shoulder = 0.0f;
        g_raise = 0.0f;
        g_lock.view = 0.0f;
        return;
    }
    if (aiming || g_release > 0) {
        const bool first = !aiming && g_release == RELEASE_FRAMES;
        // after the aim the view eased from the aim's heading to the camera's own (holding it fully
        // locked the right stick out of the camera for the whole release: the stick kept the
        // camera from catching up); the right stick turning the camera lets go 4 times as fast
        float weight = 1.0f;
        if (!aiming) {
            weight = static_cast<float>(g_release) / static_cast<float>(RELEASE_FRAMES);
            weight = weight * weight * (3.0f - 2.0f * weight);  // smoothstep
            g_release -= abs_f(g_saved_rx) < STICK_TURN ? 1 : 4;
            if (g_release < 0) g_release = 0;
        }
        float d = angle_sub(g_aim_yaw, camera_view().angles.z);
        if (!aiming && abs_f(d) < 0.005f) g_release = 0;  // caught up
        if (!first) d = d * weight;
        if (1e-5f <= abs_f(d)) {
            // the camera turned back onto the aim's heading about the hero: its rows and its
            // position (not the follow camera's own points and offset while aiming: turning those
            // every frame drew it in to the hero, 6.7 to 0.9 in 240 frames of strafing)
            const float c = cos_vu(d), sn = sin_vu(d);
            const float px = hero_view().pos.x, py = hero_view().pos.y;
            for (uint32_t r = 0; r < 0x30; r += 0x10) turn_vec(cam + r, c, sn);
            turn_point(camera_at(cam).position.ee_addr(), px, py, c, sn);
            if (first) {
                const uint32_t w = camera_at(cam).work;  // the points 0x2e46b8 carries with the hero, the offset +0x130
                if (w != 0) {
                    for (const uint32_t o : {0x0u, 0x40u, 0xa0u, 0xd0u}) turn_point(w + o, px, py, c, sn);
                    turn_vec(w + 0x130, c, sn);
                }
            }
        }
    }
    aim_pitch_hold(cam, modern);
    // the view the renderer reads, as camera_update makes it from the active camera (its position
    // moved over the shoulder / out of the walls)
    aim_shoulder(cam, modern && lbu(CONTROLS) == 1, modern && lbu(CONTROLS) != 3);  // (Modern, No Zoom: the view stays at the follow distance, #70)
    camera_view().rows.r0.copy_from_ee(cam);
    camera_view().rows.r1.copy_from_ee(camera_at(cam).rows[1].ee_addr());
    camera_view().rows.r2.copy_from_ee(camera_at(cam).rows[2].ee_addr());
    Mat4 m;
    mat3_copy_affine(m, camera_view().rows.ref());
    mat_to_euler_r(m, camera_view().angles.ref());
    // the Mirrored Levels cheat (0x15edb4): the view's side row the cross product, as camera_update leaves it (copying the
    // camera's rows undid the mirror while aiming: the level drawn unmirrored with the controls still swapped, issue #95)
    if (lbu(0x0015edb4) != 0) vec3_cross_ba(camera_view().rows.r1.ref(), camera_view().rows.r2.ref(), camera_view().rows.r0.ref());
}

// orig: (none) — enhancement (advanced.h)
void advanced_aim_after_hero() {
    legs_update();
    backpedal_show();
    // the reticle at the screen's centre while aiming (the Blaster, item 0xf, draws its own: its
    // first-person reticle, blaster.cpp), for every item in hand but the wrench (8)
    if (advanced_aiming() && hero_view().form == 0) {  // (not as Clank: no weapon of his aims at it)
        const uint32_t item = hero_view().slots[0].item.as<uint32_t>(), m = hero_view().moby;
        if (item != 0xf && item != 8 && m != 0 && hero_view().byte_20ac == 0) cam_effect_add(m, 0xff0f0fffu, nullptr, 0x26, -1, 1.0f, 0.0f, 90.0f);
    }
    if (!advanced_strafing() || g_aim_turned) return;
    // standing still: no state turned the hero this frame, turn him to the camera here
    float k = 0.0f, d = 0.0f, vmax = 0.0f;
    const float target = advanced_turn_target(0.0f, k, d, vmax);
    hero_view().turn_rate = spring_angle_cell(hero_view().rot.z.ref(), hero_view().yaw_vel.cell(), 0, target, k, d, vmax);
}

// orig: (none) — enhancement (advanced.h)
bool advanced_camera_aim(uint32_t pad_held) { return (pad_held & 5u) != 0 || advanced_aiming(); }

namespace {
constexpr float AIM_AHEAD = 0.5f;  // a point aimed at is at least this far ahead of the weapon, along the view

// orig: (none) — enhancement: `to` is ahead of `from` along the view's forward `f`, and not behind it on the ground's plane
// (looking steeply down the ray can meet the ground under the weapon). The camera is up to 6 behind Ratchet: what its ray
// meets before him (a crate, a wall's edge, a slope he backs up) would turn the shot back toward the camera (issue #221)
bool aim_ahead(const Vec4& from, const Vec4& to, const Vec4& f) {
    Vec4 d;
    vec3_sub(d, to, from);
    return AIM_AHEAD < d.x * f.x + d.y * f.y + d.z * f.z && 0.0f <= d.x * f.x + d.y * f.y;
}

// orig: (none) — enhancement: the point of the view's centre ray (`eye`, `f`) just past the weapon at `from`
Vec4 aim_beside(const Vec4& eye, const Vec4& from, const Vec4& f) {
    float along = (from.x - eye.x) * f.x + (from.y - eye.y) * f.y + (from.z - eye.z) * f.z + AIM_AHEAD;
    if (along < 0.0f) along = 0.0f;
    return Vec4{eye.x + f.x * along, eye.y + f.y * along, eye.z + f.z * along, 0.0f};
}

// orig: (none) — enhancement: the shot from `from` toward the point under the screen's centre (the
// first thing the screen's centre ray meets within AIM_DISTANCE ahead of the weapon, not the hero; else that far), of
// length `speed`
Vec4 aim_shot(const Vec4& from, float speed) {
    player_parts_need(kPartView);
    // the camera's forward (the view matrix 0x166c80 transposed, as the blaster's first-person aim)
    Mat4 t;
    mat3_transpose(t, camera_view().view_matrices[0].ref());
    Vec4 f = Vec4{0.0f, 0.0f, 1.0f, 0.0f};
    mat4_transform(f, f, t);
    vec3_set_length(f, f, 1.0f);
    const Vec4 eye = camera_view().position.ref();
    Vec4 aim;
    vec3_scale(aim, f, AIM_DISTANCE);
    vec3_add(aim, aim, eye);
    if (segment_collide_v(eye, aim, 0, hero_view().moby, nullptr) != 0 && coll_hit_moby() != hero_view().moby) {
        const Vec4 hit = coll_hit_point();
        Vec4 to;
        vec3_sub(to, hit, eye);
        if (2.0f < vec3_length(to)) {  // (a hit right at the camera: ignored)
            if (aim_ahead(from, hit, f)) aim = hit;
            else {  // met before the weapon: the ray goes on from beside it
                const Vec4 past = aim_beside(eye, from, f);
                if (segment_collide_v(past, aim, 0, hero_view().moby, nullptr) != 0 && coll_hit_moby() != hero_view().moby) {
                    const Vec4 next = coll_hit_point();
                    if (aim_ahead(from, next, f)) aim = next;
                }
            }
        }
    }
    Vec4 d;
    vec3_sub(d, aim, from);
    vec3_set_length(d, d, speed);
    return d;
}
}  // namespace

// orig: (none) — enhancement (advanced.h)
void advanced_aim_direction(uint32_t from, uint32_t dir, float speed) { V(dir) = aim_shot(V(from), speed); }

// orig: (none) — enhancement (advanced.h)
void advanced_aim_shot(uint32_t from, uint32_t dir) {
    if (!advanced_aiming()) return;
    V(dir) = aim_shot(V(from), vec3_length(V(dir)));
}

// orig: (none) — enhancement (advanced.h)
void advanced_aim_shot_hand(uint32_t hand, uint32_t dir) {
    if (!advanced_aiming()) return;
    Vec4 from;
    moby_chain_point_v(hand, 0, from);
    V(dir) = aim_shot(from, vec3_length(V(dir)));
}

// orig: (none) — enhancement (advanced.h)
void advanced_aim_frame_hand(uint32_t hand, uint32_t rows) {
    if (!advanced_aiming() || hero_view().leaning == 1) return;  // (leaning on a wall: the hand's own frame, as the original)
    Vec4 from;
    moby_chain_point_v(hand, 0, from);
    const Vec4 f = aim_shot(from, 1.0f);  // forward (row 0), the side (row 1) level, up (row 2) square to both
    Vec4 side{-f.y, f.x, 0.0f, 0.0f};
    if (vec2_length(side) < 1e-4f) return;
    vec3_set_length(side, side, 1.0f);
    Vec4 up{f.y * side.z - f.z * side.y, f.z * side.x - f.x * side.z, f.x * side.y - f.y * side.x, 0.0f};
    for (int i = 0; i < 3; ++i) {
        const Vec4& r = i == 0 ? f : i == 1 ? side : up;
        swc1(rows + i * 0x10, r.x);
        swc1(rows + i * 0x10 + 4, r.y);
        swc1(rows + i * 0x10 + 8, r.z);
    }
}

// orig: (none) — enhancement (advanced.h)
Vec4 advanced_throw_eye(const Vec4& from) {
    player_parts_need(kPartView);
    const Vec4 eye = camera_view().position.ref();
    if (!advanced_aiming()) return eye;
    Mat4 t;
    mat3_transpose(t, camera_view().view_matrices[0].ref());
    Vec4 f = Vec4{0.0f, 0.0f, 1.0f, 0.0f};
    mat4_transform(f, f, t);
    vec3_set_length(f, f, 1.0f);
    return aim_beside(eye, from, f);
}

// orig: (none) — enhancement (advanced.h)
bool advanced_aim_angles(uint32_t from, float& yaw, float& pitch) {
    if (!advanced_aiming()) return false;
    const Vec4 d = aim_shot(V(from), 1.0f);
    yaw = atan2_f(d.x, d.y);
    pitch = -atan2_f(vec2_length(d), d.z);
    return true;
}

// --- The mouse and the PC's weapon actions (#117, #61) --------------------------------
// The Direct mouse: the host turns the mouse's movement bound to the right stick into angles (host_input.h,
// direct_look) when the game says it takes them (advanced_mouse_direct: the follow camera ran the last game frame).
// The follow camera's offset is turned by the yaw as it is (no spring, no speed cap, the same sense as the stick's,
// the game's own Camera options included), before the camera's own turn, collision and aim run; the pitch is the
// stick's pitch spring (+0x1a8 +8) held where the mouse puts it (the stick's springs back to its rest), its elevation
// then reached at the camera's own rate. The aim (strafe, modern aim) takes the mouse in advanced_aim_before_camera.
// Without mouse movement nothing here runs; every enhancement off (the oracle, headless runs): nothing at all.

namespace {
constexpr float CAM_PITCH_RANGE = 0.6982f;  // the stick's pitch target at full tilt (0x3f32b8c2, cam0_turn)
constexpr float CAM_PITCH_DEAD = 0.3f;      // its dead zone (cam0_turn)
bool g_follow_ran = false;                  // the follow camera's place ran this game frame (advanced_mouse_camera)
bool g_mouse_pitch_on = false;              // the mouse holds the pitch (since its last movement, until the stick's)
float g_mouse_pitch = 0.0f;                 // its pitch target (the spring's units: -1..1)
bool g_item_was[2] = {};                    // the PC actions held the last gameplay frame (next, previous)

// orig: (none) — enhancement: the quick select's current page's slot `i` (as quick_select.cpp's qs_slot)
uint32_t qs_slot_of(int32_t i) { player_parts_need(kPartHud); return static_cast<uint32_t>(i) * 0x1c + lwu(lwu(OV(0x0015fac0)) + lwu(OV(0x0015f72c)) * 4); }

// orig: (none) — enhancement: the next (`dir` 1) / previous (-1) weapon: while the quick select is open its ring's
// selection moves to the next slot holding an item (equipped when Triangle is let go, the game's way); else the next
// slot's item after the one in hand is equipped, as the quick select equips (0x237ba0: the request +0x20b8, the
// ammo clamped), where the hero could open the quick select (hero_input_update 0x229b70's conditions)
void item_cycle(int32_t dir) {
    player_parts_need(kPartHud);
    if (lw(OV(0x0015f5c4)) != 0) return;
    const uint32_t e = OV(0x0017dc50) + 3 * 0x90;
    if (lwu(e + 0x14) == OVF(0x00237ba0)) {  // the ring open (its start 0x237ae8 made 0x15fa90 slots of the page 0x15fac0)
        const int32_t n = lw(OV(0x0015fa90));
        if (n <= 0 || n > 16 || lwu(OV(0x0015fac0)) == 0) return;
        const int32_t sel = lw(e + 0x74);
        const int32_t base = sel < 0 ? (dir > 0 ? -1 : n) : sel;
        for (int32_t k = 1; k <= n; ++k) {
            const int32_t t = ((base + dir * k) % n + n) % n;
            if (lw(qs_slot_of(t)) != 0 && lwu(qs_slot_of(t) + 0x18) != 0) {
                sw(e + 0x74, static_cast<uint32_t>(t));
                sb(e + 0x71, 0);  // (the choice fades in, as the game's own move)
                return;
            }
        }
        return;
    }
    if (lwu(e + 0x14) != 0) return;  // (another element in the slot)
    const int32_t st = hero_view().state;
    const uint32_t mode = hero_view().form;
    if (!aim_state(st) || hero_view().slots[0].byte_3c == 2 || lw(OV(0x0015f594)) != 0 || (mode != 0 && mode != 3)) return;
    if (!(hero_view().byte_20ac == 0 || hero_view().form == 1 || hero_view().half_1b2 != 0)) return;
    if (!(hero_view().byte_20a7 == 0 || hero_view().form == 1 || hero_view().half_1b2 != 0)) return;
    // the ring closed: its eight items, the quick-select list 0x141ea0 (what quick_select_start puts in the slots); with
    // three rings, the ring it opens on (src/host/quick_rings.h)
    const int ring = quick_rings_shown();
    constexpr int32_t n = 8;
    const uint32_t now = hero_view().slots[0].item.as<uint32_t>();
    int32_t base = dir > 0 ? -1 : n;
    for (int32_t i = 0; i < n; ++i)
        if (quick_rings_item(ring, i) == now) base = i;
    for (int32_t k = 1; k <= n; ++k) {
        const int32_t t = ((base + dir * k) % n + n) % n;
        const uint32_t item = quick_rings_item(ring, t);
        if (item == 0 || item == now || !mod_code_weapon_allowed(item)) continue;
        if (item == 0x18) hero_view().byte_1ff5 = 1;
        else hero_view().slot_requests[0] = item;
        const uint32_t row = item * 0x18 + OV(0x001c40b0);
        if (lhu(row + 8) != 0) {
            const int32_t max = static_cast<int32_t>(lhu(row + 0xe));
            if (max < inventory_view().ammo[item]) inventory_view().ammo[item] = static_cast<uint32_t>(max);
        }
        return;
    }
}

// orig: (none) — enhancement: once a gameplay frame (advanced_frame): the PC's next / previous weapon on their press
void items_frame() {
    player_parts_need(kPartHud);
    const bool held[2] = {g_host_in.next_item, g_host_in.prev_item};
    for (int i = 0; i < 2; ++i) {
        if (held[i] && !g_item_was[i]) item_cycle(i == 0 ? 1 : -1);
        g_item_was[i] = held[i];
    }
}
}  // namespace

// orig: (none) — enhancement (advanced.h)
void advanced_host_input(const AdvancedHostInput& in) {
    if (g_advanced_disabled) return;
    g_host_in = in;
}

// orig: (none) — enhancement (advanced.h)
AdvancedHostInput advanced_host_input_now() { return g_host_in; }

// orig: (none) — enhancement (advanced.h)
bool advanced_mouse_direct() {
    if (g_advanced_disabled) return false;
    if (online::coupled) return online::follows(online::local_hero) && lw(OV(0x0015f5c4)) == 0;
    const bool ran = g_follow_ran;
    g_follow_ran = false;
    if (!ran) g_mouse_pitch_on = false;  // (another camera, a menu: the follow camera's own pitch when it is back)
    return ran && lw(OV(0x0015f5c4)) == 0;
}

// orig: (none) — enhancement (advanced.h)
void advanced_mouse_camera(uint32_t cam, float& b) {
    if (g_advanced_disabled || cam != camera_view().active) return;
    g_follow_ran = true;
    const uint32_t w = camera_at(cam).work, s = w + 0x1a8;
    const float dx = g_host_in.look_x, dy = g_host_in.look_y;
    g_host_in.look_x = g_host_in.look_y = 0.0f;  // (once)
    if (dx != 0.0f) {  // (the offset turned by +a turns the view's heading by +a: cam0_turn)
        Vec4& off = V(w + 0x130);
        vec_rotate_axis(off, off, camera_view().axis.ref(), mouse_yaw(dx));
    }
    if ((lw(s + 0x10) & 2) != 0 || CAM_PITCH_DEAD < abs_f(b)) {  // a scripted pitch, or the stick's: theirs
        g_mouse_pitch_on = false;
        return;
    }
    if (dy != 0.0f) {  // (a positive pitch input raises the camera: the view looks down, as the mouse moved down)
        if (!g_mouse_pitch_on) g_mouse_pitch = lwc1(s + 8);
        g_mouse_pitch_on = true;
        float p = g_mouse_pitch + dy / CAM_PITCH_RANGE;
        if (p < -1.0f) p = -1.0f;
        if (1.0f < p) p = 1.0f;
        g_mouse_pitch = p;
    }
    if (!g_mouse_pitch_on) return;
    // the spring at the target, at rest, and the input that asks for that target (cam0_turn's p = (b -+ 0.3) / 0.7)
    swc1(s + 8, g_mouse_pitch);
    swc1(s + 0xc, 0.0f);
    const float k = 1.0f - CAM_PITCH_DEAD;
    b = g_mouse_pitch == 0.0f ? 0.0f : (0.0f < g_mouse_pitch ? g_mouse_pitch * k + CAM_PITCH_DEAD : g_mouse_pitch * k - CAM_PITCH_DEAD);
}

// --- R&C 3's on-foot movement -------------------------------------------------------
// With Movement = RAC 3: the values and rules UYA's hero code uses where R&C1's differ, from the
// study (UYA level-1 addresses cited). Applied inside the
// ported functions (run_update, run_input, enter_jump, hero_stick_speed), the original's path
// untouched with Movement = Original.

// orig: (none) — enhancement (advanced.h)
// (the original's rules on a magnetic surface, #136: R&C 3's speed, turn, stop and jump rules are for the world's up)
bool advanced_rac3_movement() { return lbu(MOVEMENT) == 2 && !on_magnet(); }

// orig: (none) — enhancement (advanced.h)
void advanced_rac3_along_stick() {
    // UYA: the hero moves along the stick (not the facing) while slower than 1.7 u/s, until the
    // turn left is under 5° (R&C1: under 0.3 u/s with the stick past 0.85, until 3°)
    const float fs = lwc1(0x0015ed6c);
    if (hero_view().float_164 < fs * 1.7f) hero_view().half_3b8 = 1;
    if (abs_f(hero_view().turn_rate) < 0.0873f || hero_view().holds != 0) hero_view().half_3b8 = 0;
}

// orig: (none) — enhancement (advanced.h)
float advanced_rac3_run_turn() {
    // UYA (state 2 block of 0x4f2090): the turn springs per gait (per frame; R&C1 running
    // 0.008 / 0.15 / 0.1658), no acceleration while turning more than 45° with the stick under
    // 0.9, the target cut at a low stick
    const float t = lwc1(0x0015ed64), fs60 = lwc1(0x0015ed6c) * 60.0f;
    const float stick = hero_view().stick_tilt, turn = abs_f(hero_view().turn_rate);
    const bool quick = hero_view().half_3be != 0;
    if (hero_view().word_2088 == 1 && !quick) {
        sub_00211e30(0, t * 0.037f, t * 0.13f, fs60 * 0.2036f);
    } else if (quick) {
        sub_00211e30(0, t * 0.035f, t * 0.27f, fs60 * 0.1949f);
    } else {
        float k = 0.02f * stick, vmax = 0.064f * stick;
        k = k < 0.01f ? 0.01f : (0.022f < k ? 0.022f : k);
        vmax = vmax < 0.032f ? 0.032f : (0.0931f < vmax ? 0.0931f : vmax);
        sub_00211e30(0, t * k, t * 0.27f, fs60 * vmax);
    }
    if (stick < 0.75f && 0.611f < turn) {
        float c = 1.0f - 0.4f * turn;
        if (c < 0.0f) c = 0.0f;
        hero_view().target_speed = hero_view().target_speed * c;
    }
    return stick < 0.9f && 0.785f < turn ? 0.0f : 1.0f;
}

// orig: (none) — enhancement (advanced.h)
void advanced_rac3_stop() {
    // UYA: the stick let go while running: straight to standing, the speed and the drift vector
    // capped to 1.5 u/s (R&C1: 25 frames more running, or the skid state 3 at speed)
    const float cap = lwc1(0x0015ed6c) * 1.5f;
    if (cap < hero_view().speed) hero_view().speed = cap;
    // the drift vector +0x150 and the velocity +0xe0 (0x13f430, horizontal): without the latter the
    // hero still slid 26 frames
    for (const uint32_t v : {offsetof(Hero, push_vel), offsetof(Hero, move_vel), offsetof(Hero, vel), offsetof(Hero, vec_110), offsetof(Hero, move_vel_kept)}) {
        const float dx = hero_view().field_at<float>(v), dy = hero_view().field_at<float>(v + 4);
        const float len = sqrt_f(dx * dx + dy * dy);
        if (cap < len) {
            hero_view().field_at<float>(v) = dx * cap / len;
            hero_view().field_at<float>(v + 4) = dy * cap / len;
        }
    }
}

// orig: (none) — enhancement (advanced.h)
void advanced_rac3_jump() {
    if (!advanced_rac3_movement()) return;
    // UYA (0x4ed860 and the jump 7 / 9 entry): take-off 1 frame after the press (R&C1 5), height
    // 1.42 rising to 2.70 while held over 17 frames (R&C1 1.47 / 2.62 / 15; jump 9 1.0 / 2.7), air
    // speed 6.17 (R&C1 5.7)
    const int32_t st = hero_view().state;
    if (st == 0xe) {  // the double jump: air speed 4.75 (R&C1 3.5; UYA)
        hero_view().float_424 = lwc1(0x0015ed6c) * 4.75f;
        return;
    }
    if (st == 0xb) {  // the flips (R1 + flick + cross): take-off after 1 frame (R&C1 5; UYA)
        hero_view().word_420 = static_cast<uint32_t>(frame_scale_i(1));
        return;
    }
    if (st != 7 && st != 9) return;
    hero_view().float_430 = 1.42f;
    hero_view().float_488 = 1.42f;
    hero_view().float_48c = 2.70f;
    hero_view().word_420 = static_cast<uint32_t>(frame_scale_i(1));
    hero_view().half_498 = static_cast<uint32_t>(frame_scale_i(17));
    hero_view().float_424 = lwc1(0x0015ed6c) * 6.17f;
}

// orig: (none) — enhancement (advanced.h)
bool advanced_rac3_running_jump() {
    // UYA: the running jump 9 when the stick is past 0.85 and not strafing (R&C1: running gait,
    // facing within 60° of the stick, faster than 0.85 × 5.7)
    return 0.85f < rac3_tilt() && !advanced_strafing();
}

// --- the wrench ---

namespace {
// R&C 3's combo table values where R&C1's differ (UYA 0x2f6310 vs R&C1 0x17bc28, rows of 0x2c
// bytes, animation times): row 0 next swing 26 → 23, end 31 → 26; row 1 next 12 → 11, end 23 →
// 15; row 2 restart 23 → 19; row 3 (the throw) jump-cancel 87 → 35
struct ComboPatch {
    uint32_t offset;
    int32_t value;
};
constexpr ComboPatch COMBO_RAC3[] = {
    {0 * 0x2c + 0x10, 23}, {0 * 0x2c + 0x18, 26}, {1 * 0x2c + 0x10, 11}, {1 * 0x2c + 0x18, 15},
    {2 * 0x2c + 0x10, 19}, {3 * 0x2c + 0x14, 35},
};
constexpr uint32_t COMBO_COUNT = sizeof(COMBO_RAC3) / sizeof(ComboPatch);
uint32_t g_combo_table = 0;          // the table patched (the overlay's), 0 none
int32_t g_combo_orig[COMBO_COUNT];   // its values before

// orig: (none) — enhancement: the combo table of the current overlay holds R&C 3's values while
// Movement = RAC 3 (the originals put back otherwise; an overlay loaded again brings its own)
void combo_table_sync() {
    constexpr OvConst<0x0017bc28u> COMBO{};
    const uint32_t table = COMBO;
    if (g_combo_table != 0) {  // still ours? (a level load writes the overlay's data again)
        bool ours = g_combo_table == table;
        for (uint32_t i = 0; ours && i < COMBO_COUNT; ++i) ours = lw(table + COMBO_RAC3[i].offset) == COMBO_RAC3[i].value;
        if (!ours) g_combo_table = 0;
    }
    const bool want = lbu(MOVEMENT) == 2;  // (the setting: the table kept patched on a magnetic surface too)
    if (want && g_combo_table == 0) {
        for (uint32_t i = 0; i < COMBO_COUNT; ++i) {
            g_combo_orig[i] = lw(table + COMBO_RAC3[i].offset);
            sw(table + COMBO_RAC3[i].offset, static_cast<uint32_t>(COMBO_RAC3[i].value));
        }
        g_combo_table = table;
    } else if (!want && g_combo_table != 0) {
        for (uint32_t i = 0; i < COMBO_COUNT; ++i) sw(g_combo_table + COMBO_RAC3[i].offset, static_cast<uint32_t>(g_combo_orig[i]));
        g_combo_table = 0;
    }
}
}  // namespace

// orig: (none) — enhancement (advanced.h)
bool advanced_rac3_swing_exit(uint32_t step) {
    if (!advanced_rac3_movement() || hero_view().word_a9c != 0) return false;
    const int32_t st = hero_view().state;
    if (st != 0x13 && st != 0x15) return false;
    // UYA 0x503b68 (cases 0x13 / 0x15): late in the animation (time > 34; for the throw
    // two frames after the wrench leaves) with the stick past 0.9, or past the row's end with it
    // past 0.8, run instead of standing; the wrench comes back to the hand by itself
    const float t = hero_view().anim_pos, tilt = hero_view().stick_tilt;
    const bool late = 34.0f < t && 0.9f < tilt;
    const bool ended = static_cast<float>(lw(step + 0x18)) < t && 0.8f < tilt;
    if (!late && !ended) return false;
    hero_set_state(2, 0);
    return true;
}

// orig: (none) — enhancement (advanced.h)
int32_t advanced_rac3_swing_jump_back(int32_t back) {
    // UYA 0x503b68 (cases 0x13 / 0x15): the look-back (t - row[+0xc]) * 2, but a fixed 8 in the
    // throw. R&C1's row 3 has +0xc = 83, so with its jump-cancel lowered to 35 (combo_table_sync)
    // the computed look-back stays negative until time 83 and no jump press would count. (UYA's 8 is
    // a plain count of its 60 Hz frames: here frame-scaled, as R&C1's own look-backs - 7 at 50 Hz)
    if (!advanced_rac3_movement() || hero_view().state != 0x15) return back;
    return frame_scale_i(8);
}

// orig: (none) — enhancement (advanced.h)
bool advanced_rac3_wrench_out() {
    // R&C1 needs no such guard: its hero stays in the throw (0x15) until the wrench is back (row 3
    // ends at 91, reached after the catch). Leaving it early (advanced_rac3_swing_exit, the jump
    // cancel at 35) needs UYA's: its item input 0x501678 returns while the thrown flag P+0x121a is
    // set, its crouch (0x503b68 case 4) throws only with it clear, and its throw start 0x4f1a08
    // does nothing while it is set. R&C1's flag: +0x10aa
    // (set by hero_hold_moby_start, cleared by the wrench moby when it is back in the hand).
    return advanced_rac3_movement() && hero_view().slots[0].byte_3a != 0;
}

// orig: (none) — enhancement (advanced.h)
bool advanced_strafe_flip() {
    // UYA: while strafing, cross with the stick past 0.9 and not forward (quadrant 2 of
    // hero_stick_quadrant 0x221df8: 3 back, 1 right, 0 left) is the flip 0xb, its animation by the
    // quadrant (0x1c left, 0x1d right, 0x1f back). With the modern aim, whatever the movement.
    return advanced_strafing() && 0.9f < hero_view().stick_tilt && hero_stick_quadrant() != 2;
}


// orig: (none) — enhancement (advanced.h)
void advanced_strafe_flip_entered() {
    if (hero_view().state != 0xb) return;
    // UYA's strafe flip (its jump entry 0x4fc518 and the
    // velocity 0x4ede80): along the stick's heading (+0x438, set by the entry) only, the run's
    // speed not kept sideways (+0x454 = 0, +0x43c on the same heading), starting at 5 u/s (R&C1 0)
    // and taking off 1 frame after the press (R&C1 5); hero_horizontal_velocity then approaches
    // advanced_strafe_flip_speed at 47 / 3600 (R&C1 4.2 at 8 / 3600). About 5.2 units of ground
    // (R&C1's flip ~3.2)
    hero_view().float_43c = hero_view().float_438;
    hero_view().float_454.set_as<uint32_t>(0);
    if (!advanced_rac3_movement()) return;
    hero_view().float_458 = lwc1(0x0015ed6c) * 5.0f;
    hero_view().word_420 = static_cast<uint32_t>(frame_scale_i(1));
    g_strafe_flip = true;
}

// orig: (none) — enhancement (advanced.h)
bool advanced_strafe_flip_active() {
    if (g_strafe_flip && (hero_view().state != 0xb || !advanced_rac3_movement())) g_strafe_flip = false;
    return g_strafe_flip;
}

// orig: (none) — enhancement (advanced.h)
float advanced_strafe_flip_speed() {
    // UYA: max(5.5 x the stick's tilt, 2) u/s
    float v = 5.5f * rac3_tilt();
    if (v < 2.0f) v = 2.0f;
    return v * lwc1(0x0015ed6c);
}

// --- the strafe's legs -----------------------------------------------------------
// R&C1 has no strafe clips (its flips 0x1c..0x1f were labelled so). While aiming and moving, the
// run's animation is reused: sideways, the pelvis, legs and tail are turned towards the movement
// (their joint matrices turned about the moby's vertical axis after the pose: the chest, arms and
// head stay on the aim); backwards, the run's frames are shown in reverse and the legs turned onto
// the backward line.

namespace {
constexpr float PI_F = 3.14159265f;
float g_leg_twist = 0.0f;  // radians the lower body is turned (eased)
bool g_backpedal = false;
float leg_twist_of(int player, int in_place);  // (below, with the per-hero slots)
void leg_twist_drop_slots();
struct ForwardFrame {      // the run's real frames, kept while the reverse ones are shown
    bool saved = false;
    uint32_t moby = 0;
    uint8_t f0 = 0, f1 = 0;
    float pos = 0.0f;
    uint8_t shown0 = 0, shown1 = 0, clip = 0;  // the reverse frames written, and the clip they belong to
} g_forward;

// orig: (none) — enhancement: the lower body's turn and the backpedal for this frame
void legs_update() {
    float target = 0.0f;
    bool back = false;
    const int32_t st = hero_view().state;
    if (advanced_strafing() && (st == 2 || st == 0x73) && lwc1(0x0015ed6c) * 0.5f < hero_view().float_164) {
        const float d = angle_sub(hero_view().target_yaw, hero_view().rot.z);  // the movement from the facing
        const float ad = abs_f(d);
        if (2.0f < ad) {
            back = true;
            target = angle_sub(d, d < 0.0f ? -PI_F : PI_F);
        } else if (0.3f < ad) {
            target = d;
        }
    }
    const float step = 0.15f;
    if (g_leg_twist < target) g_leg_twist = g_leg_twist + step < target ? g_leg_twist + step : target;
    else g_leg_twist = target < g_leg_twist - step ? g_leg_twist - step : target;
    g_backpedal = back;
}

// orig: (none) — enhancement: the run's frames shown backwards (after the hero's update; the real
// ones put back before the next, so the game's own stepping 0x232670 goes on forward)
void backpedal_show() {
    const uint32_t m = hero_view().moby;
    if (!g_backpedal || m == 0 || lbu(m + 0x52) != lbu(m + 0x53)) return;
    const uint32_t n = lbu(m + 0x7e);  // the clip's frame count
    if (n < 2) return;
    g_forward = {true, m, static_cast<uint8_t>(lbu(m + 0x50)), static_cast<uint8_t>(lbu(m + 0x51)), lwc1(m + 0x54), 0, 0, static_cast<uint8_t>(lbu(m + 0x53))};
    g_forward.shown0 = static_cast<uint8_t>((n - 1 - g_forward.f0 % n) & 0xff);
    g_forward.shown1 = static_cast<uint8_t>((n - 1 - g_forward.f1 % n) & 0xff);
    sb(m + 0x50, g_forward.shown0);
    sb(m + 0x51, g_forward.shown1);
}

// orig: (none) — enhancement: the run's real frames back before the hero's update. Only while the
// moby still shows the reverse frames of the same clip: a scene that started in between (game
// mode 2: no hero update ran, the scene poses him) has changed them, and the frames kept from
// before it are stale (putting them back would change the game's state)
void backpedal_restore() {
    if (!g_forward.saved) return;
    g_forward.saved = false;
    if (hero_view().moby != g_forward.moby) return;
    const uint32_t m = g_forward.moby;
    if (lbu(m + 0x53) != g_forward.clip || lbu(m + 0x50) != g_forward.shown0 || lbu(m + 0x51) != g_forward.shown1) return;
    sb(g_forward.moby + 0x50, g_forward.f0);
    sb(g_forward.moby + 0x51, g_forward.f1);
    swc1(g_forward.moby + 0x54, g_forward.pos);
}
}  // namespace

// orig: (none) — enhancement (advanced.h)
void advanced_pose_hook(uint32_t rec) {
    // the turn is eased by legs_update, after the hero's update: only in gameplay (game mode 0). In
    // a scene, a menu or the ship the hero is posed by them and the turn is dropped (issue #40: a
    // scene started while strafing kept Ratchet's lower body turned, frozen, for the whole scene).
    // With several heroes every player's turn is dropped (the statics in place and the slots')
    if (lw(OV(0x0015f5c4)) != 0) {
        g_leg_twist = 0.0f;
        g_backpedal = false;
        if (mp::players_on()) leg_twist_drop_slots();
        return;
    }
    float twist = g_leg_twist;
    if (mp::players_on()) {
        // each hero's moby gets that hero's own twist, a Ratchet that is nobody's hero none. The record does not name its
        // moby: the draw loop's list does (the MRP scene's pose slot, taken for this record before its pose is noted)
        if (lhu(rec + 0x10) != 111) return;
        uint32_t moby = 0;
        bool far = false;
        if (!mrp_scene_pose_slot(rec, moby, far)) return;
        const int in_place = mp::players_in_place();
        int who = mp::players_hero_number(moby);
        // (players_hero_number takes moby 0 for player 1's: with another's context in place, moby 0 is that player's hero
        // and player 1's record is in that player's moby)
        if (in_place != 1) {
            if (moby == lwu(OV(0x0015ffd8))) who = in_place;
            else if (who == in_place) who = 1;
        }
        if (who == 0) return;
        twist = leg_twist_of(who, in_place);
    }
    if (abs_f(twist) < 0.01f || lhu(rec + 0x10) != 111) return;  // Ratchet: 111 joints
    // the joint matrices on the scratchpad (0x40 each): the pelvis 1, the legs 92..103 and the tail
    // 104..110 turned about the moby's vertical axis
    const float c = cos_vu(twist * LEG_TWIST_SIGN), sn = sin_vu(twist * LEG_TWIST_SIGN);
    auto turn = [c, sn](uint32_t j) {
        const uint32_t mtx = 0x70000000u + j * 0x40;
        for (uint32_t r = 0; r < 0x40; r += 0x10) {
            const float x = lwc1(mtx + r), y = lwc1(mtx + r + 4);
            swc1(mtx + r, x * c - y * sn);
            swc1(mtx + r + 4, x * sn + y * c);
        }
    };
    turn(1);
    for (uint32_t j = 92; j <= 110; ++j) turn(j);
}

bool update_menu_setting_changed(uint32_t byte);
bool update_menu_settings_dpad(uint32_t w, uint32_t e, uint32_t pressed);

// orig: (none) — enhancement (advanced.h)
void advanced_setting_changed(uint32_t byte) {
    if (graphics_setting_changed(byte)) return;  // (a Graphics row)
    if (controls_setting_changed(byte)) return;  // (a Controls row)
    if (update_menu_setting_changed(byte)) {     // (an Updates row)
        if (!g_advanced_disabled && g_loaded) settings_save();
        return;
    }
    if (language_setting_changed(byte)) return;  // (a Language row: saved there)
    if (skins_setting_changed(byte)) return;     // (a Skins row: saved there, skins.txt)
    if (mods_setting_changed(byte)) return;      // (a Mods row: saved there, mods.txt)
    if (bug_fixes_setting_changed(byte)) {       // (a Bug Fixes row: saved with ours)
        if (!g_advanced_disabled && g_loaded) settings_save();
        return;
    }
    // Aiming = Modern needs a strafe (Strafing or RAC 3): turning it on when Movement is Original
    // turns Strafing on; turning Movement back to Original turns Aiming off
    if (byte == CONTROLS && lbu(CONTROLS) != 0 && lbu(MOVEMENT) == 0) sb(MOVEMENT, 1);
    if (byte == MOVEMENT && lbu(MOVEMENT) == 0) sb(CONTROLS, 0);
    if (byte == CORRECTED_TEXTS) corrected_texts_row_changed();  // (the main menu's texts changed at once)
    // saved now: a row changed at the title's main menu would otherwise wait for the next gameplay frame
    // (advanced_frame), and be lost by quitting from the menu (the preferences are loaded by then: the page's
    // install reads them)
    if (!g_advanced_disabled && g_loaded) settings_save();
}

// orig: (none) — enhancement (advanced.h)
AdvancedUpdatePrefs advanced_update_prefs() {
    AdvancedUpdatePrefs p;
    if (g_advanced_disabled) {
        p.check = false;
        return p;
    }
    if (g_loaded) {
        p.check = lbu(UPDATE_OFF) == 0;
        p.development = lbu(UPDATE_DEV) != 0;
        p.skipped = g_update_skip;
        return p;
    }
    // (at start, before the game's memory holds the settings: the file read for these alone - once: the update check asks
    // every host frame, and nothing writes the file before the settings are loaded)
    static bool read = false;
    static AdvancedUpdatePrefs from_file;
    if (!read) {
        read = true;
        std::string skip;
        prefs_lines(prefs_path(), [&skip](const char* name, const char* value) {
            if (std::strcmp(name, "update_check_off") == 0) from_file.check = std::strcmp(value, "0") == 0;
            else if (std::strcmp(name, "update_channel") == 0) from_file.development = std::strcmp(value, "1") == 0;
            else if (std::strcmp(name, "update_skip") == 0) skip = value;
        });
        from_file.skipped = skip;
    }
    return from_file;
}

// orig: (none) — enhancement (advanced.h)
void advanced_update_skip(const std::string& id) {
    if (g_advanced_disabled) return;
    settings_load();
    g_update_skip = id;
    settings_save();
}

// --- Options > Sound: 5.1 / 7.1 ---
// The game's own row is Mono / Stereo, the byte 0x15ede8 (the game's options, in its save; 0 mono). Ours adds 5.1 and
// 7.1 after Stereo: the host's choice (the audio device's channels, kept in the preferences as audio_channels 6 / 8),
// the game's byte left at Stereo, so that nothing the game keeps or reads changes.

// orig: (none) — enhancement (advanced.h)
int advanced_audio_channels() {
    if (const char* e = std::getenv("RAC1_AUDIO_CHANNELS")) {  // (testing, and headless dumps)
        const int v = std::strcmp(e, "5.1") == 0 ? 6 : std::strcmp(e, "7.1") == 0 ? 8 : std::atoi(e);
        return v == 6 || v == 8 ? v : 2;
    }
    if (g_advanced_disabled) return 2;
    if (g_audio_channels == 0) {
        g_audio_channels = 2;
        prefs_lines(prefs_path(), [](const char* name, const char* value) {
            if (std::strcmp(name, "audio_channels") == 0) {
                const int v = std::atoi(value);
                g_audio_channels = v == 6 || v == 8 ? v : 2;
            }
        });
    }
    return g_audio_channels;
}

// orig: (none) — enhancement (advanced.h)
bool advanced_sound_output_cycle(uint32_t mono_byte) {
#if defined(__WIIU__)
    (void)mono_byte;
    return false;
#else
    if (g_advanced_disabled) return false;
    settings_load();
    const int ch = advanced_audio_channels();
    const int now = lw(mono_byte) == 0 ? 0 : ch == 6 ? 2 : ch == 8 ? 3 : 1;  // Mono, Stereo, 5.1, 7.1
    const int next = (now + 1) % 4;
    sw(mono_byte, next == 0 ? 0u : 1u);
    constexpr int kChannels[4] = {2, 2, 6, 8};
    g_audio_channels = kChannels[next];
    if (online::coupled) online::save_preferences(online::read_style(), online::read_device());
    else if (g_loaded) settings_save();
    if (g_advanced_audio_reopen != nullptr) g_advanced_audio_reopen(advanced_audio_channels());  // (RAC1_AUDIO_CHANNELS over the menu)
    return true;
#endif
}

// orig: (none) — enhancement (advanced.h)
int32_t advanced_sound_output_text(int32_t stereo_text) {
    if (g_advanced_disabled) return stereo_text;
    const int ch = advanced_audio_channels();
    return ch == 6 ? TEXT_FIRST + T_SOUND_51 : ch == 8 ? TEXT_FIRST + T_SOUND_71 : stereo_text;
}

// --- Options > Sound: Mix ---
// A row of ours after the output row (the page's fourth: menu_sound_update / menu_sound_draw), the host's choice kept in
// the preferences as audio_mix 1; nothing of the game's own.

// orig: (none) — enhancement (see the top)
bool advanced_audio_hp() {
    if (const char* e = std::getenv("RAC1_AUDIO_MIX")) return std::strcmp(e, "hp") == 0 || std::strcmp(e, "1") == 0;  // (testing, and headless dumps)
    if (g_advanced_disabled) return false;
    return audio_mix_pref() == 1;
}

// orig: (none) — enhancement (see the top)
bool advanced_sound_mix_shown() { return !g_advanced_disabled; }

// orig: (none) — enhancement (see the top)
void advanced_sound_mix_cycle() {
    if (g_advanced_disabled) return;
    settings_load();
    g_audio_mix = audio_mix_pref() == 1 ? 0 : 1;
    if (online::coupled) online::save_preferences(online::read_style(), online::read_device());
    else if (g_loaded) settings_save();
    if (g_advanced_audio_mix != nullptr) g_advanced_audio_mix(advanced_audio_hp());  // (RAC1_AUDIO_MIX over the menu)
}

// orig: (none) — enhancement (see the top)
int32_t advanced_sound_mix_text(int which) {
    if (which == 0) return TEXT_FIRST + T_MIX;
    if (which == 2) return TEXT_FIRST + T_MIX_HELP;
    return TEXT_FIRST + (advanced_audio_hp() ? T_MIX_HP : T_ORIGINAL);
}

// orig: (none) — enhancement (advanced.h)
uint32_t advanced_page() { return PAGE; }
// orig: (none) — enhancement (advanced.h)
uint32_t advanced_main_page() { return ovl_reloc_level() == OVL_FRONT && g_page_rows != 0 ? PAGE : 0u; }
// orig: (none) — enhancement (advanced.h)
int32_t advanced_title_text() { return TEXT_FIRST + (options_ui::enabled() ? T_VERSION : T_ADVANCED); }
int32_t options_ui::gameplay_text() { return TEXT_FIRST + T_GAMEPLAY; }

// orig: (none) — enhancement (graphics.h): Original: every gameplay row off; Modern: on. Fades is not an enhancement but
// a console compromise removed (its 0 is the port's fast fade): left as it is; the global rows (the main menu's) too
void advanced_apply_mode(uint32_t mode) {
    if (g_advanced_disabled) return;
    settings_load();
    own_options_forget();
    g_saved_players = {};  // (a new game)
    g_game_mode = mode == GAME_MODE_MODERN ? GAME_MODE_MODERN : GAME_MODE_ORIGINAL;
    const uint32_t v = mode == GAME_MODE_MODERN ? 1u : 0u;
    sb(QS_PAUSE, v);
    sb(QS_RINGS, v);                  // (Modern: three quick select rings)
    sb(CONTROLS, v);
    sb(MOVEMENT, v != 0 ? 2u : 0u);
    sb(VENDOR_ALL, v);
    sb(VIBRATION, v != 0 ? 2u : 0u);  // (Modern: High)
    sb(TRIGGERS, v != 0 && vibration_dualsense() ? 1u : 0u);  // (and the adaptive triggers when the pad is a DualSense)
    sb(SKIP_SCENES, v);               // (Modern: Always)
    settings_save();
}

// orig: (none) — enhancement (advanced.h)
bool advanced_settings_dpad(uint32_t w, uint32_t e) {
    const uint32_t pressed = lwu(PAD + 0x1c4);
    if (controls_settings_dpad(w, e, pressed)) return true;
    if (graphics_settings_dpad(w, e, pressed)) return true;
    if (update_menu_settings_dpad(w, e, pressed)) return true;
    if (language_settings_dpad(w, e, pressed)) return true;
    if (mods_settings_dpad(w, e, pressed)) return true;
    if (skins_settings_dpad(w, e, pressed)) return true;
    if (bug_fixes_settings_dpad(w, e, pressed)) return true;
    if ((w != ROWS_WIDGET && w != options_ui::gameplay_widget) || (pressed & 0xa000u) == 0) return false;
    // our Advanced rows: left / right step the value back / forward (the widget's cross steps it forward)
    const uint32_t b = lwu(e + 4);
    for (const Row& r : SETTINGS_ROWS)
        if (r.byte == b) {
            const uint32_t n = row_values(r);
            sb(b, (lbu(b) + ((pressed & 0x8000u) != 0 ? n - 1 : 1)) % n);
            advanced_setting_changed(b);
            return true;
        }
    return false;
}

// --- each hero's own controls state (multi-hero) -------------------------------------
// The modern controls and R&C 3's movement keep host state across frames (the aim's button, heading and pitch, the
// release's frames, the shoulder view, the strafe's flip, the legs' twist and the run's kept frames, the mouse's pitch).
// It belongs to the hero whose frame ran: with two or more heroes each player's frame (src/game/net/players.cpp
// swap_player) puts its own in place and back, as its context's EE bytes (docs/multiplayer-modes.md 13.3). The PC's
// next / previous weapon keys (g_item_was) and the mouse's look input stay this machine's player 1's.

namespace {
struct HeroLocal {
    bool aim_button = false, aim_turned = false, strafe_flip = false, aim_was = false, pitch_was = false;
    float aim_yaw = 0.0f, saved_rx = 0.0f, saved_ry = 0.0f, aim_pitch = 0.0f, shoulder = 0.0f, raise = 0.0f, raise_by = 0.0f, back_by = 0.0f;
    int32_t pitch_release = 0, release = 0;
    bool follow_ran = false, mouse_pitch_on = false;
    float mouse_pitch = 0.0f;
    float leg_twist = 0.0f;
    bool backpedal = false;
    ForwardFrame forward{};
    LockLocal lock;
    bool item_was[2] = {};
};
constexpr int kHeroSlots = 8;
HeroLocal g_hero_local[kHeroSlots];

// orig: (none) — enhancement: player `player`'s lower-body turn, `in_place` being the player whose statics the globals hold
// (players.cpp swap_player is an exchange with player 1's: with player N in place, slot[N] holds player 1's values and
// slot[k] each other player's own)
float leg_twist_of(int player, int in_place) {
    if (player == in_place) return g_leg_twist;
    const int slot = (in_place != 1 && player == 1) ? in_place : player;
    return 0 < slot && slot < kHeroSlots ? g_hero_local[slot].leg_twist : 0.0f;
}

// orig: (none) — enhancement: every slot's turn and backpedal dropped (the pose hook, outside play)
void leg_twist_drop_slots() {
    for (HeroLocal& s : g_hero_local) {
        s.leg_twist = 0.0f;
        s.backpedal = false;
    }
}
}  // namespace

// orig: (none) — enhancement (advanced.h)
void advanced_hero_swap(int slot) {
    if (slot < 0 || slot >= kHeroSlots) return;
    HeroLocal& s = g_hero_local[slot];
    using std::swap;
    swap(g_aim_button, s.aim_button);
    swap(g_aim_turned, s.aim_turned);
    swap(g_strafe_flip, s.strafe_flip);
    swap(g_aim_was, s.aim_was);
    swap(g_pitch_was, s.pitch_was);
    swap(g_aim_yaw, s.aim_yaw);
    swap(g_saved_rx, s.saved_rx);
    swap(g_saved_ry, s.saved_ry);
    swap(g_aim_pitch, s.aim_pitch);
    swap(g_shoulder, s.shoulder);
    swap(g_raise, s.raise);
    swap(g_raise_by, s.raise_by);
    swap(g_back_by, s.back_by);
    swap(g_pitch_release, s.pitch_release);
    swap(g_release, s.release);
    swap(g_follow_ran, s.follow_ran);
    swap(g_mouse_pitch_on, s.mouse_pitch_on);
    swap(g_mouse_pitch, s.mouse_pitch);
    swap(g_leg_twist, s.leg_twist);
    swap(g_backpedal, s.backpedal);
    swap(g_forward, s.forward);
    swap(g_lock, s.lock);
    if (online::coupled) swap(g_item_was, s.item_was);
}

// --- the controls state over the network (docs/multiplayer-modes.md 13.3, 18 December 2026) -------------------------
// What a machine that joins a running game, or is resynced after a checksum mismatch, must take from the host with the
// emulated memory: the host statics the simulation reads (class (a) of the audit: computed only from the pad records and the
// game's memory, so equal on every machine by construction). Written word by word, each a little endian 32-bit word (a bool
// 0 / 1, a float its bit pattern, a byte widened), field by field from one list (`hero_fields`, `globals_fields`) that the
// writer, the reader and the length all use. Never a struct copied as bytes (padding).
// - the hero in place (the globals: player 1's, or the player's whose context is in place: players.cpp `g.upd_player`, which
//   travels with the state) and all kHeroSlots slots as they lie (with another player in place, his slot holds player 1's): the
//   receiver sets the same arrangement, so no exchange is needed here
// - the globals no slot holds: the PC weapon keys' edge (g_item_was: set from player 1's record over the network), the combo
//   table kept (g_combo_table / g_combo_orig: the patched table is in the memory, the values to put back are here) and the quick tap's list
// Not in it: the legs' twist and backpedal (drawing only; a joiner's ease from 0), g_aim_turned (written, never read), g_host_in
// (set from the record before every game frame) and the pose memo. The lock springs travel with each hero.
namespace {
constexpr uint32_t kControlsVersion = 2;

struct WordPut {
    std::vector<uint8_t>& out;
    void w(uint32_t v) {
        for (int k = 0; k < 4; ++k) out.push_back(static_cast<uint8_t>(v >> (8 * k)));
    }
    void operator()(bool& x) { w(x ? 1u : 0u); }
    void operator()(float& x) {
        uint32_t v;
        std::memcpy(&v, &x, 4);
        w(v);
    }
    void operator()(int32_t& x) { w(static_cast<uint32_t>(x)); }
    void operator()(uint32_t& x) { w(x); }
    void operator()(uint8_t& x) { w(x); }
};
struct WordGet {
    const uint8_t* p;
    size_t n, at = 0;
    bool ok = true;
    uint32_t w() {
        if (at + 4 > n) return ok = false, 0u;
        const uint32_t v = static_cast<uint32_t>(p[at]) | static_cast<uint32_t>(p[at + 1]) << 8 | static_cast<uint32_t>(p[at + 2]) << 16 |
                           static_cast<uint32_t>(p[at + 3]) << 24;
        at += 4;
        return v;
    }
    void operator()(bool& x) { x = w() != 0; }
    void operator()(float& x) {
        const uint32_t v = w();
        std::memcpy(&x, &v, 4);
    }
    void operator()(int32_t& x) { x = static_cast<int32_t>(w()); }
    void operator()(uint32_t& x) { x = w(); }
    void operator()(uint8_t& x) { x = static_cast<uint8_t>(w()); }
};
struct WordCount {
    size_t words = 0;
    template <class T>
    void operator()(T&) {
        ++words;
    }
};

template <class V>
void vec_fields(V& v, Vec4& a) {
    v(a.x);
    v(a.y);
    v(a.z);
    v(a.w);
}

// one hero's words (HeroLocal's, but the legs' twist and backpedal, g_aim_turned and the lock's springs)
template <class V>
void hero_fields(V& v, HeroLocal& h) {
    v(h.aim_button);
    v(h.strafe_flip);
    v(h.aim_was);
    v(h.pitch_was);
    v(h.aim_yaw);
    v(h.saved_rx);
    v(h.saved_ry);
    v(h.aim_pitch);
    v(h.shoulder);
    v(h.raise);
    v(h.raise_by);
    v(h.back_by);
    v(h.pitch_release);
    v(h.release);
    v(h.follow_ran);
    v(h.mouse_pitch_on);
    v(h.mouse_pitch);
    v(h.forward.saved);
    v(h.forward.moby);
    v(h.forward.f0);
    v(h.forward.f1);
    v(h.forward.pos);
    v(h.forward.shown0);
    v(h.forward.shown1);
    v(h.forward.clip);
    h.lock.lock.visit_state(v);
    v(h.item_was[0]);
    v(h.item_was[1]);
    rac::control::LockFrame& f = h.lock.frame;
    v(f.active);
    v(f.strafe);
    v(f.first_person);
    v(f.started);
    v(f.ended);
    v(f.yaw);
    v(f.pitch);
    v(f.distance);
    v(f.height);
    v(h.lock.view);
    v(h.lock.height);
    v(h.lock.distance);
    v(h.lock.target);
    vec_fields(v, h.lock.target_at);
    vec_fields(v, h.lock.hero_at);
}

struct ControlsGlobals {
    bool item_was[2] = {};
    uint32_t combo_table = 0;
    int32_t combo_orig[COMBO_COUNT] = {};
    QuickTap tap;
};
template <class V>
void globals_fields(V& v, ControlsGlobals& g) {
    v(g.item_was[0]);
    v(g.item_was[1]);
    v(g.combo_table);
    for (int32_t& x : g.combo_orig) v(x);
    for (uint32_t& x : g.tap.recent) v(x);
    v(g.tap.observed);
    v(g.tap.pending);
    v(g.tap.triple);
    v(g.tap.ticks);
}

HeroLocal hero_in_place() {
    HeroLocal h;
    h.aim_button = g_aim_button, h.aim_turned = g_aim_turned, h.strafe_flip = g_strafe_flip, h.aim_was = g_aim_was, h.pitch_was = g_pitch_was;
    h.aim_yaw = g_aim_yaw, h.saved_rx = g_saved_rx, h.saved_ry = g_saved_ry, h.aim_pitch = g_aim_pitch, h.shoulder = g_shoulder;
    h.raise = g_raise, h.raise_by = g_raise_by, h.back_by = g_back_by;
    h.pitch_release = g_pitch_release, h.release = g_release;
    h.follow_ran = g_follow_ran, h.mouse_pitch_on = g_mouse_pitch_on, h.mouse_pitch = g_mouse_pitch;
    h.leg_twist = g_leg_twist, h.backpedal = g_backpedal;
    h.forward = g_forward;
    h.lock = g_lock;
    return h;
}
void hero_put_in_place(const HeroLocal& h) {
    g_aim_button = h.aim_button, g_aim_turned = h.aim_turned, g_strafe_flip = h.strafe_flip, g_aim_was = h.aim_was, g_pitch_was = h.pitch_was;
    g_aim_yaw = h.aim_yaw, g_saved_rx = h.saved_rx, g_saved_ry = h.saved_ry, g_aim_pitch = h.aim_pitch, g_shoulder = h.shoulder;
    g_raise = h.raise, g_raise_by = h.raise_by, g_back_by = h.back_by;
    g_pitch_release = h.pitch_release, g_release = h.release;
    g_follow_ran = h.follow_ran, g_mouse_pitch_on = h.mouse_pitch_on, g_mouse_pitch = h.mouse_pitch;
    g_leg_twist = h.leg_twist, g_backpedal = h.backpedal;
    g_forward = h.forward;
    g_lock = h.lock;
}
ControlsGlobals controls_globals() {
    ControlsGlobals g;
    g.item_was[0] = g_item_was[0], g.item_was[1] = g_item_was[1];
    g.combo_table = g_combo_table;
    std::copy(std::begin(g_combo_orig), std::end(g_combo_orig), g.combo_orig);
    g.tap = tap_state;
    return g;
}
size_t controls_hero_words() {
    WordCount c;
    HeroLocal h;
    hero_fields(c, h);
    return c.words;
}
size_t controls_global_words() {
    WordCount c;
    ControlsGlobals g;
    globals_fields(c, g);
    return c.words;
}
}  // namespace

// orig: (none) — enhancement (advanced.h)
void advanced_heroes_state(std::vector<uint8_t>& out) {
    WordPut put{out};
    put.w(kControlsVersion);
    put.w(static_cast<uint32_t>(controls_hero_words()));
    put.w(kHeroSlots);
    put.w(static_cast<uint32_t>(controls_global_words()));
    HeroLocal cur = hero_in_place();  // (a copy: the visitors take references)
    hero_fields(put, cur);
    for (int k = 0; k < kHeroSlots; ++k) {
        HeroLocal s = g_hero_local[k];
        hero_fields(put, s);
    }
    ControlsGlobals g = controls_globals();
    globals_fields(put, g);
}

// orig: (none) — enhancement (advanced.h)
bool advanced_heroes_set_state(const uint8_t* p, size_t n) {
    WordGet get{p, n};
    const size_t hw = controls_hero_words(), gw = controls_global_words();
    if (get.w() != kControlsVersion || get.w() != hw || get.w() != kHeroSlots || get.w() != gw) return false;
    if (n != 4 * (4 + (1 + kHeroSlots) * hw + gw)) return false;
    // (read whole into copies, then put in place: a refused blob changes nothing; the fields it does not carry are kept)
    HeroLocal cur = hero_in_place();
    hero_fields(get, cur);
    HeroLocal slots[kHeroSlots];
    for (int k = 0; k < kHeroSlots; ++k) {
        slots[k] = g_hero_local[k];
        hero_fields(get, slots[k]);
    }
    ControlsGlobals g = controls_globals();
    globals_fields(get, g);
    if (!get.ok || get.at != n) return false;
    hero_put_in_place(cur);
    for (int k = 0; k < kHeroSlots; ++k) g_hero_local[k] = slots[k];
    g_item_was[0] = g.item_was[0], g_item_was[1] = g.item_was[1];
    g_combo_table = g.combo_table;
    std::copy(std::begin(g.combo_orig), std::end(g.combo_orig), g_combo_orig);
    tap_state = g.tap;
    return true;
}

// orig: (none) — enhancement: another player's hero frame and camera (players.cpp, his context in place) with the modern
// controls' steps around them, as gameplay_frame runs them around player 1's.
// A network hero has its own confirmed mouse input. Local split shares one mouse.
void advanced_other_hero_frame() {
    if (g_advanced_disabled) {
        hero_frame_update();
        camera_update();
        return;
    }
    const AdvancedHostInput mouse = g_host_in;
    if (online::coupled) items_frame();
    else g_host_in.look_x = g_host_in.look_y = g_host_in.aim_x = g_host_in.aim_y = 0.0f;
    advanced_aim_before_hero();
    hero_frame_update();
    advanced_aim_after_hero();
    advanced_aim_before_camera();
    camera_update();
    advanced_aim_after_camera();
    g_host_in = mouse;
}

// orig: (none) — enhancement: the vibration of the player whose context is in place, after his frame (players.cpp).
// Declared there
void advanced_other_vibration() {
    if (!g_advanced_disabled) vibration_frame(online::coupled ? online::device.vibration : lbu(VIBRATION),
                        online::coupled ? online::device.triggers : lbu(TRIGGERS), modern_aim());
}

namespace {
std::filesystem::path own_pad_path(int slot) {
    const std::filesystem::path p = prefs_path();
    return p.parent_path() / (p.stem().string() + "_player" + std::to_string(slot) + p.extension().string());
}
const char* own_pad_key(uint32_t byte) {
    for (const Row& r : SETTINGS_ROWS)
        if (r.byte == byte) return r.key;
    return "";
}
// orig: (none) — enhancement: the pad's rows of player `slot` put in place (`in`) or taken out, kept when he changed one
void own_pad_swap(int slot, bool in) {
    PadOptions& o = g_own_pad[slot];
    constexpr size_t n = std::size(PAD_BYTES);
    if (in) {
        for (size_t i = 0; i < n; ++i) o.player1[i] = static_cast<uint8_t>(lbu(PAD_BYTES[i]));
        if (!o.looked) {
            o.looked = true;
            std::copy(std::begin(o.player1), std::end(o.player1), o.bytes);
            o.own = prefs_lines(own_pad_path(slot), [&o](const char* name, const char* value) {
                for (size_t i = 0; i < n; ++i)
                    if (std::strcmp(name, own_pad_key(PAD_BYTES[i])) == 0)
                        o.bytes[i] = static_cast<uint8_t>(std::clamp(std::atoi(value), 0, PAD_BYTES[i] == VIBRATION ? 2 : 1));
            });
        }
        for (size_t i = 0; i < n; ++i) {
            o.in[i] = o.own ? o.bytes[i] : o.player1[i];
            sb(PAD_BYTES[i], o.in[i]);
        }
        return;
    }
    bool changed = false;
    for (size_t i = 0; i < n; ++i) {
        o.bytes[i] = static_cast<uint8_t>(lbu(PAD_BYTES[i]));
        changed |= o.bytes[i] != o.in[i];
        sb(PAD_BYTES[i], o.player1[i]);
    }
    if (!changed) return;
    o.own = true;
    std::string text;
    for (size_t i = 0; i < n; ++i) text += std::string(own_pad_key(PAD_BYTES[i])) + " " + std::to_string(o.bytes[i]) + "\n";
    const std::filesystem::path path = own_pad_path(slot);
    if (!platform::write_file_replace(path, text)) std::fprintf(stderr, "[advanced] cannot write %s\n", path.string().c_str());
}
}  // namespace

// orig: (none) — enhancement: player `slot`'s own options exchanged with those in place: its own inverse, called with his
// context going in and out (players.cpp swap_player, a split screen's alone: online they are the session's). Declared there
void advanced_options_swap(int slot) {
    if (g_advanced_disabled || slot < 1 || slot >= kOwnPlayers) return;
    settings_load();
    OwnOptions& o = g_own[slot];
    if (!o.set) {
        for (size_t i = 0; i < std::size(OWN_BYTES); ++i) o.bytes[i] = static_cast<uint8_t>(lbu(OWN_BYTES[i]));
        for (size_t i = 0; i < std::size(OWN_WORDS); ++i) o.words[i] = lwu(OWN_WORDS[i]);
        own_options_from_save(slot, o);
        o.set = true;
    }
    for (size_t i = 0; i < std::size(OWN_BYTES); ++i) {
        const uint8_t was = static_cast<uint8_t>(lbu(OWN_BYTES[i]));
        sb(OWN_BYTES[i], o.bytes[i]);
        o.bytes[i] = was;
    }
    for (size_t i = 0; i < std::size(OWN_WORDS); ++i) {
        const uint32_t was = lwu(OWN_WORDS[i]);
        sw(OWN_WORDS[i], o.words[i]);
        o.words[i] = was;
    }
    own_pad_swap(slot, g_own_in != slot);
    g_own_in = g_own_in == slot ? 0 : slot;
    combo_table_sync();  // (the wrench's table, by Movement)
}
// orig: (none) — enhancement: the player whose options are in place (0: player 1's)
int advanced_options_in() { return g_own_in; }
// orig: (none) — enhancement: the options of the players other than the first forgotten (a split screen begun)
void advanced_options_forget() { own_options_forget(); }

extern bool (*g_menu_guest_hook)();  // pause_menu.cpp
// orig: (none) — enhancement: a settings row (its byte) refused to a split screen's players other than the first: one of
// the game's, not his own. The Camera's and the Controls page's rows are not among these bytes
bool advanced_row_refused(uint32_t byte) {
    if (online::locked(byte)) return true;
    if (g_menu_guest_hook == nullptr || !g_menu_guest_hook()) return false;
    for (const uint32_t b : OWN_BYTES)
        if (b == byte) return false;
    for (const uint32_t b : PAD_BYTES)
        if (b == byte) return false;
    for (const Row& r : SETTINGS_ROWS)
        if (r.byte == byte) return true;
    return false;
}

// orig: (none) — enhancement (advanced.h)
void advanced_hero_reset(int slot) {
    if (0 <= slot && slot < kHeroSlots) g_hero_local[slot] = HeroLocal{};
}

}  // namespace rac1

namespace rac1::online {
bool rules_locked() { return session && !host; }
bool locked(uint32_t address) { return rules_locked() && rule_bit(address) >= 0; }

uint8_t read_rules() {
    uint8_t mask = 0;
    for (int i = 0; i < 4; ++i) if (lbu(world_bytes[i])) mask |= 1u << i;
    return mask;
}

void write_rules(uint8_t rules) {
    for (int i = 0; i < 4; ++i) sb(world_bytes[i], (rules >> i) & 1);
}

Style read_style() {
    Style s{};
    static_assert(std::size(OWN_BYTES) + std::size(OWN_WORDS) == s.size());
    size_t i = 0;
    for (uint32_t a : OWN_BYTES) s[i++] = static_cast<uint8_t>(lbu(a));
    for (uint32_t a : OWN_WORDS) s[i++] = static_cast<uint8_t>(lwu(a));
    return s;
}
bool valid(const Style& s) {
    for (size_t i = 0; i < std::size(OWN_BYTES); ++i)
        if (s[i] >= row_values(*own_row(i))) return false;
    for (size_t i = 0; i < std::size(OWN_WORDS); ++i)
        if (s[i + std::size(OWN_BYTES)] >= OWN_WORD_VALUES[i]) return false;
    return s[0] == 0 || s[1] != 0;
}
void write_style(const Style& s, bool gameplay) {
    size_t i = 0;
    const bool change = lbu(MOVEMENT) != s[1];
    for (uint32_t a : OWN_BYTES) sb(a, s[i++]);
    for (uint32_t a : OWN_WORDS) sw(a, s[i++]);
    if (change && gameplay && !g_advanced_disabled) combo_table_sync();
}
Device read_device() {
    return {static_cast<uint8_t>(lbu(VIBRATION)), static_cast<uint8_t>(lbu(TRIGGERS)), lwu(0x15edec), lwu(0x15edf0), lwu(stereo),
            static_cast<uint8_t>(lbu(0x15ee40))};
}
void write_device(const Device& d) {
    sb(VIBRATION, d.vibration);
    sb(TRIGGERS, d.triggers);
    sb(GRID, graphics_grid_menus() ? 1 : 0);
    sw(stereo, d.stereo);
    sb(0x15ee40, d.subtitles);
    sw(0x15edec, d.music);
    sw(0x15edf0, d.effects);
}

// Hardware sampling may run many times while the tick is held. Read the local
// hero without consuming the follow flag. Advance all cameras at a tick only.
bool follows(int hero) {
    if (hero == in_place) return g_follow_ran;
    return g_hero_local[hero == 1 ? in_place : hero].follow_ran;
}
void advance_camera_input() {
    auto advance = [](bool& ran, bool& pitch) {
        if (!ran) pitch = false;
        ran = false;
    };
    advance(g_follow_ran, g_mouse_pitch_on);
    for (auto& h : g_hero_local) advance(h.follow_ran, h.mouse_pitch_on);
}

Style local_style(int player) {
    auto s = read_style();
    OwnOptions o;
    std::copy_n(s.begin(), std::size(OWN_BYTES), o.bytes);
    std::copy_n(s.begin() + std::size(OWN_BYTES), std::size(OWN_WORDS), o.words);
    own_options_from_save(player, o);
    std::copy_n(o.bytes, std::size(OWN_BYTES), s.begin());
    std::copy_n(o.words, std::size(OWN_WORDS), s.begin() + std::size(OWN_BYTES));
    return s;
}

void neutral_device() {
    sb(GRID, 0);
    sb(VIBRATION, 0);
    sb(TRIGGERS, 0);
    sw(stereo, 1);
    sb(0x15ee40, 0);
    sw(0x15edec, 1024);
    sw(0x15edf0, 1024);
}

bool save_value(uint16_t id, uint8_t& value) {
    for (size_t i = 0; i < std::size(OWN_BYTES); ++i)
        if (own_row(i)->id == id) {
            value = owner.style[i];
            return true;
        }
    return false;
}

// Only patch rows owned by this player. Keep unrelated preferences, including
// language, unknown keys and world rules, out of the private menu's EE copy.
void save_preferences(const Style& style, const Device& d, bool language_changed) {
    const auto path = prefs_path();
    std::string text;
    prefs_lines(path, [&](const char* key, const char* value) {
        if (g_audio_mix >= 0 && std::strcmp(key, "audio_mix") == 0) return;
        if (language_changed && (!std::strcmp(key, "voice_language") || !std::strcmp(key, "subtitles") ||
                                 !std::strcmp(key, "movie_subtitles"))) return;
        if (g_audio_channels && std::strcmp(key, "audio_channels") == 0) return;
        for (const Row& row : SETTINGS_ROWS) {
            if (std::strcmp(key, row.key) != 0) continue;
            if (row.byte == VIBRATION || row.byte == TRIGGERS || (host && rule_bit(row.byte) >= 0)) return;
            for (auto byte : OWN_BYTES) if (row.byte == byte) return;
        }
        text += std::string(key) + " " + value + "\n";
    });
    for (size_t i = 0; i < std::size(OWN_BYTES); ++i)
        text += std::string(own_row(i)->key) + " " + std::to_string(style[i]) + "\n";
    if (host) {
        for (const Row& row : SETTINGS_ROWS)
            if (int bit = rule_bit(row.byte); bit >= 0)
                text += std::string(row.key) + " " + std::to_string((desired >> bit) & 1) + "\n";
    }
    if (language_changed) text += language_prefs_text();
    if (g_audio_mix == 1) text += "audio_mix 1\n";
    if (g_audio_channels > 2) text += "audio_channels " + std::to_string(g_audio_channels) + "\n";
    text += "vibration " + std::to_string(d.vibration) + "\nadaptive_triggers " + std::to_string(d.triggers) + "\n";
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    if (!platform::write_file_replace(path, text)) std::fprintf(stderr, "[advanced] cannot update %s\n", path.string().c_str());
}
}  // namespace rac1::online
