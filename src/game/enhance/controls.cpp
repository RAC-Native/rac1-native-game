// The Controls page (see controls.h). Not a port: everything here is new, written on top of the
// original's menu data so that the page
// looks and behaves like the game's own, as the Graphics page (graphics.cpp) it is made like:
// a copy of the Camera page (0x1b5a60) with its settings widget (0x27ef00 / 0x27f0a8) in the tall
// box of page 0x1b6678 and a copy of the Options help label (0x1b4b68) in the Options help box.
//
// Rows: the device (gamepad / keyboard and mouse), the PS2 pad's controls (their names with the
// game font's button glyphs), look inversion, the mouse's sensitivity, reset to defaults. Each row's
// byte is a "step" byte (two values, both the row's value text, made at each lookup): cross steps
// it, controls_setting_changed acts and puts it back to 0. The rows are more than the widget's box
// shows at once: the widget is given a window of them (ROWS), moved when up / down go past its
// ends (controls_settings_dpad). The help label (flag 0x80: the focused widget's +0x40, where the
// selection +0x38 is mirrored) shows one text made from the selected row and what is happening
// (the input awaited, the result of a rebinding, a swap).
//
// EE RAM block CTL (0xf6000..0xf8000): the end of the Graphics page's block (graphics.cpp: up to
// 0xf6000 used), in the PS2 kernel's first megabyte: nothing of the game or the runtime lives there.
#include <game/enhance/options_ui.hpp>
#include <game/enhance/ee_text.h>  // (the menus' strings as the PS2's bytes)
#include <game/enhance/controls.h>
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_buttons.h>
#include <game/ovl/pause_menu.h>
#include <ui/atlas.h>
#endif

#include <game/enhance/advanced.h>
#include <game/enhance/voice_language.h>  // (pages_language)
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

#include <algorithm>
#include <cstdio>
#include <any>
#include <cstring>
#include <string>

namespace rac1 {
// orig: (none) — enhancement: the player whose Controls page is open and the device to open it on (-1 the page's own choice):
// the host's (orig_main.cpp); none: player 1
int (*g_controls_player_hook)(int* device) = nullptr;

namespace {
constexpr uint32_t CTL = 0x000f6000u;
constexpr uint32_t PAGE = CTL;                 // the page (a copy of Camera's)
constexpr uint32_t TITLE = CTL + 0x90;         // its title (a copy of Camera's label)
constexpr uint32_t ROWS_WIDGET = CTL + 0xe0;   // its settings widget (a copy of Camera's)
constexpr uint32_t HELP_WIDGET = CTL + 0x130;  // its help label (a copy of Options')
constexpr uint32_t STEPS = CTL + 0x180;        // the shown rows' step bytes (the settings widget writes them)
constexpr uint32_t ROW_HELP = CTL + 0x1a0;     // the help label's texts, one per shown row
constexpr uint32_t ROWS = CTL + 0x200;         // the settings widget's rows (0x18 bytes, ended by text 0)
constexpr uint32_t STRINGS = CTL + 0x480;      // the texts, made at each lookup (..0xf7400)

// The game's data the page is made from (Veldin's addresses, relocated: also in the boot module)
constexpr OvConst<0x001b4950u> OPTIONS_PAGE{};
constexpr OvConst<0x001b4b68u> OPTIONS_HELP{};
constexpr OvConst<0x001b5a60u> CAMERA_PAGE{};
constexpr OvConst<0x001b5ae8u> CAMERA_TITLE{};
constexpr OvConst<0x001b5ba0u> CAMERA_SETTINGS{};
constexpr OvConst<0x001b6678u> TALL_PAGE{};  // its slot 3 box: the Graphics page's settings box
constexpr uint32_t PAD = 0x0013c940;          // g_pad_state (+0x1c4 the buttons pressed this frame)

#if defined(__WIIU__)
// The page's rows: the device, the controller, the host's 17 remap rows and the chat's key, then five settings (the Wii U:
// the GamePad alone, no device, controller or mouse rows)
enum : int { R_FIRST_CONTROL = 0, CONTROL_ROWS = 18, R_INVERT = R_FIRST_CONTROL + CONTROL_ROWS, R_RESET, ROW_COUNT, R_DEVICE = -1, R_MOUSE_MODE = -2, R_SENS = -3, R_AIM_SENS = -4, R_CONTROLLER = -5, R_MENU_MOUSE = -6 };
#else
// The page's rows: the device, the host's 17 remap rows and the chat's key, then six settings
enum : int { R_DEVICE = 0, R_CONTROLLER = 1, R_FIRST_CONTROL = 2, CONTROL_ROWS = 18, R_INVERT = R_FIRST_CONTROL + CONTROL_ROWS, R_MOUSE_MODE, R_SENS, R_AIM_SENS, R_MENU_MOUSE, R_RESET, ROW_COUNT };
#endif
constexpr int C_FIRST_GROUP = 12, C_LAST_GROUP = 14;  // the remap rows of four (the D-pad, the sticks)
constexpr int VISIBLE = 10;  // the rows the box shows at once (the widget spreads its rows over the box's height)
constexpr int SENS[] = {25, 50, 75, 100, 125, 150, 200, 250, 300, 400};  // the mouse's sensitivity, percent

// The texts. Ids from TEXT_FIRST (after the Graphics page's 0x7f40..0x7f9f); per language (0x15ed88:
// 0 English, 2 French (in English for now), 3 German, 4 Spanish, 5 Italian)
constexpr int32_t TEXT_FIRST = 0x7fa0;
enum : int32_t {
    T_TITLE, T_OPTIONS_HELP, T_DEVICE, T_GAMEPAD, T_KBM, T_INVERT, T_SENS, T_RESET, T_OFF, T_ON,
    T_CROSS, T_CIRCLE, T_SQUARE, T_TRIANGLE, T_START, T_SELECT, T_DPAD, T_LSTICK, T_RSTICK, T_NEXT, T_PREV,
    T_MOUSE_MODE, T_DIRECT, T_STICK, T_AIM_SENS, H_MOUSE_MODE, H_AIM_SENS, A_NEXT, A_PREV,
    A_CROSS, A_CIRCLE, A_SQUARE, A_TRIANGLE, A_L1, A_R1, A_L3, A_START, A_SELECT, A_LSTICK, A_RSTICK,
    H_DEVICE, H_NO_PAD, H_BUTTON, H_KEY, H_GROUP_PAD, H_GROUP_KEY, H_INVERT, H_SENS, H_RESET,
    W_BUTTON, W_KEY, W_GROUP_PAD, W_GROUP_KEY, W_MOUSE, W_CANCEL, D_UP, D_DOWN, D_LEFT, D_RIGHT,
    M_DONE, M_SWAPPED, M_CANCELLED, M_RESET,
    T_CONTROLLER, T_AUTO, T_PRESS, T_AWAY, H_CONTROLLER, H_LISTEN,  // (2026-12-15: the Controller row)
    T_CHAT, A_CHAT,  // (2026-12-17: the multiplayer chat's key)
    T_MENU_MOUSE, H_MENU_MOUSE,  // (2026-12-21: Mouse in Menus)
    T_COUNT
};
// (the ids of the page's own strings: the title, the Options help, the shown rows' names and values, the help), from ID_FIRST:
// 0x7fdf..0x7ff5 (TEXT_FIRST + the 63 texts the page had until the Controller row's six: the ids kept where they were, under
// 0x8000 and after the Language page's 0x7fc0..)
constexpr int32_t ID_FIRST = TEXT_FIRST + 63;
static_assert(T_COUNT == 63 + 10, "the texts' table grew: ID_FIRST stays (the ids are not the texts' indexes)");
enum : int32_t { I_TITLE = 0, I_OPTIONS_HELP = 1, I_NAME = 2, I_VALUE = I_NAME + VISIBLE, I_HELP = I_VALUE + VISIBLE, I_COUNT };
constexpr uint32_t STRING_SIZE[] = {0x40, 0x80, 0x40, 0x80, 0x200};  // title, Options help, names, values, help

// %1 / %2: replaced (the font's '%' is a button glyph: never shown)
constexpr const char* TEXTS[5][T_COUNT] = {
    {"Controls", "The buttons, keys and mouse that play the game, changed for each PS2 control",
     "Device", "Gamepad", "Keyboard / Mouse", "Invert Look", "Mouse Sensitivity", "Reset to Defaults", "Off", "On",
     "Cross", "Circle", "Square", "Triangle", "Start", "Select", "D-pad", "Left Stick", "Right Stick", "Next Weapon", "Previous Weapon",
     "Mouse Mode", "Direct", "Stick", "Aim Sensitivity",
     "Direct: the mouse turns the camera and the aim by its movement. Stick: the mouse as the right stick.",
     "How far the mouse turns the aim with Modern aiming, of the mouse sensitivity.", "The quick select's next item; its ring's next slot while it is open.", "The quick select's previous item.",
     "Jump.", "Fire the equipped item.", "Swing the wrench.", "Quick select.", "First-person view.", "Crouch.", "Show the HUD.", "Pause menu.", "Map.", "Move.", "Camera.",
     "The device whose controls are shown and changed.", "No gamepad connected.",
     "Press %1 to change it, then press the new button.", "Press %1 to change it, then press the new key or mouse button.",
     "Press %1 to change it, then move a stick or press the D-pad.", "Press %1 to change it, then press the keys for up, down, left and right, or move the mouse.",
     "Up and down of the camera swapped (right stick and mouse).", "How far the mouse turns the camera.", "Puts back the default controls of this device.",
     "Press the new button for %1.", "Press the new key or mouse button for %1.", "Move a stick or press the D-pad for %1.", "Press the key for %1: %2.",
     " Or move the mouse.", " Nothing for 5 seconds cancels.", "up", "down", "left", "right",
     "%1: %2.", " Swapped with %1.", "Nothing pressed: unchanged.", "Default controls back for the %1.",
     "Controller", "Auto", "Press a button", "away",
     "The gamepad that plays. Left / right: Auto (every pad you play with) or one pad. %1: press a button on the pad you want.",
     "Press a button on the gamepad that should play.", "Chat", "Multiplayer: write to the other players on the keyboard.",
     "Mouse in Menus", "The mouse's pointer in the menus. Off: the menus by gamepad and keyboard only."},
    {"Steuerung", "Tasten, Maus und Gamepad f\xa7r jede PS2-Taste \x87ndern",
     "Ger\x87t", "Gamepad", "Tastatur / Maus", "Blick umkehren", "Mausempfindlichkeit", "Standard", "Aus", "An",
     "Kreuz", "Kreis", "Quadrat", "Dreieck", "Start", "Select", "Steuerkreuz", "Linker Stick", "Rechter Stick", "N\x87" "chste Waffe", "Vorherige Waffe",
     "Mausmodus", "Direkt", "Stick", "Zielempfindlichkeit",
     "Direkt: die Maus dreht Kamera und Zielen mit ihrer Bewegung. Stick: die Maus als rechter Stick.",
     "Wie weit die Maus beim modernen Zielen dreht, von der Mausempfindlichkeit.", "Das n\x87" "chste Objekt der Schnellauswahl.", "Das vorherige Objekt der Schnellauswahl.",
     "Springen.", "Ausger\xa7stetes benutzen.", "Schraubenschl\xa7ssel.", "Schnellauswahl.", "Ego-Ansicht.", "Ducken.", "HUD zeigen.", "Pausenmen\xa7.", "Karte.", "Bewegen.", "Kamera.",
     "Das Ger\x87t, dessen Steuerung gezeigt und ge\x87ndert wird.", "Kein Gamepad verbunden.",
     "%1 zum \x83ndern, dann die neue Taste dr\xa7" "cken.", "%1 zum \x83ndern, dann die neue Taste oder Maustaste dr\xa7" "cken.",
     "%1 zum \x83ndern, dann einen Stick bewegen oder das Steuerkreuz dr\xa7" "cken.", "%1 zum \x83ndern, dann die Tasten f\xa7r oben, unten, links und rechts dr\xa7" "cken oder die Maus bewegen.",
     "Kamera oben und unten vertauscht (rechter Stick und Maus).", "Wie weit die Maus die Kamera dreht.", "Die Standardsteuerung dieses Ger\x87ts.",
     "Die neue Taste f\xa7r %1 dr\xa7" "cken.", "Die neue Taste oder Maustaste f\xa7r %1 dr\xa7" "cken.", "Einen Stick bewegen oder das Steuerkreuz dr\xa7" "cken f\xa7r %1.", "Die Taste f\xa7r %1 dr\xa7" "cken: %2.",
     " Oder die Maus bewegen.", " 5 Sekunden nichts: Abbruch.", "oben", "unten", "links", "rechts",
     "%1: %2.", " Getauscht mit %1.", "Nichts gedr\xa7" "ckt: unver\x87ndert.", "Standardsteuerung f\xa7r %1 zur\xa7" "ck.",
     "Controller", "Auto", "Taste dr\xa7" "cken", "weg",
     "Das Gamepad, das spielt. Links / rechts: Auto (jedes benutzte Gamepad) oder eines. %1: eine Taste auf dem gew\xa7nschten dr\xa7" "cken.",
     "Eine Taste auf dem Gamepad dr\xa7" "cken, das spielen soll.", "Chat", "Mehrspieler: den anderen mit der Tastatur schreiben.",
     "Maus in Men\xa7s", "Der Mauszeiger in den Men\xa7s. Aus: nur Gamepad und Tastatur."},
    {"Controles", "Botones, teclas y rat\x9cn para cada control de PS2",
     "Dispositivo", "Mando", "Teclado / Rat\x9cn", "Invertir vista", "Sensibilidad del rat\x9cn", "Restablecer", "No", "S\x94",
     "Equis", "C\x94rculo", "Cuadrado", "Tri\x84ngulo", "Start", "Select", "Cruceta", "Stick izquierdo", "Stick derecho", "Arma siguiente", "Arma anterior",
     "Modo del rat\x9cn", "Directo", "Stick", "Sensibilidad al apuntar",
     "Directo: el rat\x9cn gira la c\x84mara y la mira con su movimiento. Stick: el rat\x9cn como stick derecho.",
     "Cu\x84nto gira la mira el rat\x9cn con el apuntado moderno, de la sensibilidad del rat\x9cn.", "El objeto siguiente de la selecci\x9cn r\x84pida.", "El objeto anterior de la selecci\x9cn r\x84pida.",
     "Saltar.", "Usar lo equipado.", "Llave.", "Selecci\x9cn r\x84pida.", "Vista en primera persona.", "Agacharse.", "Mostrar el HUD.", "Men\xa4 de pausa.", "Mapa.", "Moverse.", "C\x84mara.",
     "El dispositivo cuyos controles se muestran y cambian.", "No hay mando conectado.",
     "Pulsa %1 para cambiarlo y luego el nuevo bot\x9cn.", "Pulsa %1 para cambiarlo y luego la nueva tecla o bot\x9cn del rat\x9cn.",
     "Pulsa %1 para cambiarlo y luego mueve un stick o pulsa la cruceta.", "Pulsa %1 para cambiarlo y luego las teclas de arriba, abajo, izquierda y derecha, o mueve el rat\x9cn.",
     "Arriba y abajo de la c\x84mara invertidos (stick derecho y rat\x9cn).", "Cu\x84nto gira la c\x84mara el rat\x9cn.", "Vuelven los controles por defecto de este dispositivo.",
     "Pulsa el nuevo bot\x9cn para %1.", "Pulsa la nueva tecla o bot\x9cn del rat\x9cn para %1.", "Mueve un stick o pulsa la cruceta para %1.", "Pulsa la tecla para %1: %2.",
     " O mueve el rat\x9cn.", " 5 segundos sin nada: se cancela.", "arriba", "abajo", "izquierda", "derecha",
     "%1: %2.", " Intercambiado con %1.", "Nada pulsado: sin cambios.", "Controles por defecto para %1.",
     "Mando", "Auto", "Pulsa un bot\x9cn", "fuera",
     "El mando que juega. Izquierda / derecha: Auto (cada mando que usas) o uno. %1: pulsa un bot\x9cn en el que quieras.",
     "Pulsa un bot\x9cn en el mando que debe jugar.", "Chat", "Multijugador: escribe a los dem\x84s con el teclado.",
     "Rat\x9cn en men\xa4s", "El puntero del rat\x9cn en los men\xa4s. No: solo mando y teclado."},
    {"Controlli", "Tasti, mouse e gamepad per ogni comando della PS2",
     "Dispositivo", "Gamepad", "Tastiera / Mouse", "Inverti visuale", "Sensibilit\x85 mouse", "Ripristina", "No", "S\x95",
     "Croce", "Cerchio", "Quadrato", "Triangolo", "Start", "Select", "Croce direzionale", "Levetta sinistra", "Levetta destra", "Arma successiva", "Arma precedente",
     "Modo mouse", "Diretto", "Levetta", "Sensibilit\x85 mira",
     "Diretto: il mouse gira telecamera e mira col suo movimento. Levetta: il mouse come levetta destra.",
     "Quanto il mouse gira la mira moderna, della sensibilit\x85 del mouse.", "L'oggetto successivo della selezione rapida.", "L'oggetto precedente della selezione rapida.",
     "Salto.", "Usa l'oggetto equipaggiato.", "Chiave inglese.", "Selezione rapida.", "Visuale in prima persona.", "Accucciati.", "Mostra l'HUD.", "Menu di pausa.", "Mappa.", "Movimento.", "Telecamera.",
     "Il dispositivo di cui si vedono e cambiano i controlli.", "Nessun gamepad collegato.",
     "Premi %1 per cambiarlo, poi il nuovo tasto.", "Premi %1 per cambiarlo, poi il nuovo tasto o tasto del mouse.",
     "Premi %1 per cambiarlo, poi muovi una levetta o premi la croce direzionale.", "Premi %1 per cambiarlo, poi i tasti per su, gi\xa5, sinistra e destra, o muovi il mouse.",
     "Su e gi\xa5 della telecamera invertiti (levetta destra e mouse).", "Quanto il mouse gira la telecamera.", "Rimette i controlli predefiniti di questo dispositivo.",
     "Premi il nuovo tasto per %1.", "Premi il nuovo tasto o tasto del mouse per %1.", "Muovi una levetta o premi la croce direzionale per %1.", "Premi il tasto per %1: %2.",
     " Oppure muovi il mouse.", " 5 secondi senza nulla: annulla.", "su", "gi\xa5", "sinistra", "destra",
     "%1: %2.", " Scambiato con %1.", "Niente premuto: invariato.", "Controlli predefiniti per %1.",
     "Controller", "Auto", "Premi un tasto", "assente",
     "Usa sinistra e destra per scegliere il controller. Premi %1 per rilevarlo con un tasto.",
     "Premi un tasto sul controller da usare.", "Chat", "Multigiocatore: scrivi agli altri con la tastiera.",
     "Mouse nei menu", "Il puntatore del mouse nei menu. No: solo gamepad e tastiera."},
    {"Commandes", "Configurer les commandes de jeu.",
     "Appareil", "Manette", "Clavier / Souris", "Inverser la vue", "Sensibilit\x8c", "R\x8ctablir", "Non", "Oui",
     "Croix", "Rond", "Carr\x8c", "Triangle", "Start", "Select", "Croix directionnelle", "Stick gauche", "Stick droit", "Arme suivante", "Arme pr\x8c" "c\x8c" "dente",
     "Mode souris", "Direct", "Stick", "Vis\x8c" "e",
     "Direct fait tourner la cam\x8cra. Stick simule le stick droit.",
     "Vitesse de la souris en vis\x8c" "e moderne.", "Objet suivant du menu rapide.", "Objet pr\x8c" "c\x8c" "dent du menu rapide.",
     "Saut.", "Utiliser.", "Cl\x8c.", "Menu rapide.", "Vue subjective.", "Se baisser.", "Afficher le HUD.", "Pause.", "Carte.", "Mouvement.", "Cam\x8cra.",
     "Choisir les commandes \x85 modifier.", "Aucune manette.",
     "Appuie sur %1 puis sur le nouveau bouton.", "Appuie sur %1 puis sur la nouvelle touche.",
     "Appuie sur %1 puis utilise un stick ou la croix.", "Appuie sur %1 puis indique les quatre directions.",
     "Inverser la cam\x8cra sur son axe vertical.", "Vitesse de la cam\x8cra.", "R\x8ctablir les commandes de cet appareil.",
     "Nouveau bouton pour %1.", "Nouvelle touche pour %1.", "Utilise un stick ou la croix pour %1.", "Touche pour %1 vers %2.",
     " Ou bouge la souris.", " Annulation apr\x8ds 5 secondes.", "le haut", "le bas", "la gauche", "la droite",
     "%1 - %2.", " \x88" "chang\x8c avec %1.", "Aucun changement.", "Commandes de %1 r\x8ctablies.",
     "Manette", "Auto", "Appuie sur un bouton", "hors ligne",
     "Gauche ou droite pour choisir une manette. %1 pour la choisir en appuyant sur un bouton.",
     "Appuie sur un bouton de la manette voulue.", "Chat", "Multijoueur. \x88" "cris aux autres au clavier.",
     "Souris dans les menus", "Le pointeur dans les menus. Non pour la manette et le clavier seuls."},
};

// The PS2 controls' names (the host's remap rows) and what the game does with them (-1: no one action), the game font's
// glyph before the name (0: none)
struct ControlRow {
    int32_t name;  // a text, or -1: `fixed`
    const char* fixed;
    int32_t action;
    char glyph;
};
constexpr ControlRow CONTROL_DEF[CONTROL_ROWS] = {
    {T_CROSS, "", A_CROSS, '\x10'},    {T_CIRCLE, "", A_CIRCLE, '\x11'}, {T_SQUARE, "", A_SQUARE, '\x13'}, {T_TRIANGLE, "", A_TRIANGLE, '\x12'},
    {-1, "L1", A_L1, '\x14'},           {-1, "R1", A_R1, '\x15'},         {-1, "L2", -1, '\x16'},           {-1, "R2", -1, '\x17'},
    {-1, "L3", A_L3, 0},                {-1, "R3", -1, 0},                {T_START, "", A_START, 0},         {T_SELECT, "", A_SELECT, 0},
    {T_DPAD, "", -1, 0},                {T_LSTICK, "", A_LSTICK, '\x19'}, {T_RSTICK, "", A_RSTICK, '\x18'},
    {T_NEXT, "", A_NEXT, 0},            {T_PREV, "", A_PREV, 0},         {T_CHAT, "", A_CHAT, 0},
};

struct PageState {  // (a menu's: a split screen's players each have the page in theirs, controls_menu_state)
    int top = 0;      // the first row shown
    int prev_sel = 0;  // the widget's selection the last frame
    int waiting_row = -1;  // a rebinding's row (page row)
    int msg_row = -1;      // the row the message is about (-1: none)
    std::string msg;
    int rebind = 0;        // its last rebinding (Rebind::id)
};
struct State : PageState {
    ControlsHost* host = nullptr;
    int devices[5] = {-1, -1, -1, -1, -1};  // by player (device_shown): 0 the gamepad, 1 the keyboard / mouse (-1: not chosen yet)
} cs_;
// the host rebinds one control at a time, whichever menu asked: its result kept for the page that did
struct Rebind {
    int last = 0, id = 0;  // the number given last; the one under way (0: none)
    int done = 0, result = 0;
    std::vector<int> swapped;
    void collect() {
        if (id == 0 || cs_.host == nullptr) return;
        std::vector<int> s;
        const int r = cs_.host->rebind_result(&s);
        if (r == 0) return;
        done = id, result = r, swapped = std::move(s), id = 0;
    }
} rebind_;

// orig: (none) — enhancement: the device the page shows, for the player whose page it is (a split screen's other players:
// the one each plays with at first; player 1: the pad when one is connected)
int& device_shown() {
    int first = -1;
    const int player = g_controls_player_hook != nullptr ? g_controls_player_hook(&first) : 1;
    int& d = cs_.devices[player >= 1 && player <= 4 ? player : 1];
    if (d < 0) d = first >= 0 ? first : cs_.host != nullptr && !cs_.host->pad_name().empty() ? 0 : 1;
    return d;
}

// orig: (none) — enhancement: the language's texts
const char* const* texts() {
    switch (pages_language()) {
        case 2: return TEXTS[4];
        case 3: return TEXTS[1];
        case 4: return TEXTS[2];
        case 5: return TEXTS[3];
        default: return TEXTS[0];
    }
}

// orig: (none) — enhancement: `fmt` with %1 / %2 replaced
std::string fill(const char* fmt, const std::string& a, const std::string& b = "") {
    std::string out;
    for (const char* p = fmt; *p != 0; ++p) {
        if (p[0] == '%' && (p[1] == '1' || p[1] == '2')) {
            out += p[1] == '1' ? a : b;
            ++p;
        } else {
            out += *p;
        }
    }
    return out;
}

#if defined(__WIIU__)
// The Wii U: its pads have no Cross and no Triangle. A row says what the control does and its value is the pads' own button, a picture
// (ports/wiiu/game/wiiu_buttons.h). The original's L2, R2 and R3 do what L1, R1 and Select do; the Style page's other controls give the
// shoulder buttons another use, as its own line says
enum : int32_t { A_AIM = -2, A_FIRE = -3 };
int32_t control_action(int c) {
    static constexpr int32_t kActions[CONTROL_ROWS] = {A_CROSS, A_CIRCLE, A_SQUARE, A_TRIANGLE, A_L1, A_R1, A_L1, A_R1, A_L3, A_SELECT, A_START, A_SELECT, T_DPAD, A_LSTICK, A_RSTICK, T_NEXT, T_PREV, T_CHAT};
    if (c >= 4 && c <= 7) {
        const int aiming = options_ui::setting(2);
        const bool deadlocked = aiming == 3 && options_ui::setting(20) != 0;
        if (aiming == 3) return c == 4 ? A_CROSS : c == 5 ? A_FIRE : c == 6 ? (deadlocked ? A_R1 : A_L1) : deadlocked ? A_TRIANGLE : A_R1;
        if (aiming != 0 && c >= 6) return c == 6 ? A_AIM : A_FIRE;
    }
    return kActions[c];
}
std::string action_text(int32_t a) {
    static constexpr const char* kOwn[2][5] = {{"Aim", "Zielen", "Apuntar", "Mira", "Viser"}, {"Fire", "Feuern", "Disparar", "Spara", "Tirer"}};  // (TEXTS' languages)
    const char* const* const t = texts();
    static constexpr const char* kShort[2][5] = {{"Use the item", "Benutzen", "Usar lo equipado", "Usa l'oggetto", "Utiliser"},  // (these two are too long for a row)
                                                 {"First-person view", "Ego-Ansicht", "Primera persona", "Prima persona", "Vue subjective"}};
    const auto language = (t - TEXTS[0]) / T_COUNT;
    std::string s = a == A_CIRCLE ? kShort[0][language] : a == A_L1 ? kShort[1][language] : a >= 0 ? t[a] : kOwn[a == A_FIRE][language];
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}
std::string control_does(int c) {
    const int32_t a = control_action(c);
    const std::string s = action_text(a);
    int same = 1;  // (a second button for it: numbered; Select's map before R3's)
    const auto turn = [](int i) { return i == 9 ? CONTROL_ROWS : i; };
    for (int i = 0; i < CONTROL_ROWS; ++i) same += turn(i) < turn(c) && control_action(i) == a;
    return same > 1 ? s + " " + std::to_string(same) : s;
}
constexpr uint8_t kGlyphs[15] = {wiiu_buttons::kCross, wiiu_buttons::kCircle, wiiu_buttons::kSquare, wiiu_buttons::kTriangle, wiiu_buttons::kL1, wiiu_buttons::kR1,
                                 wiiu_buttons::kL2, wiiu_buttons::kR2, wiiu_buttons::kL3, wiiu_buttons::kR3, wiiu_buttons::kStart, wiiu_buttons::kSelect,
                                 wiiu_buttons::kDirections, wiiu_buttons::kLeft, wiiu_buttons::kRight};
// a control's value: its picture when one button of the pads does it, else its buttons' names
std::string control_value(int c, const std::string& label) {
    if (!ui_atlas::enabled() || c >= 15 || label.find(", ") != std::string::npos) return label;
    if (label == "-" && !wiiu_buttons::assigned(kGlyphs[c])) return label;  // (nothing does it; the button minus is called "-" too)
    if (c >= C_FIRST_GROUP && label != "D-pad" && label != "Left Stick" && label != "Right Stick") return label;
    if (c < C_FIRST_GROUP && label.rfind("D-pad ", 0) == 0) return label;  // (which way: said)
    return std::string(1, static_cast<char>(kGlyphs[c]));
}
#endif
// orig: (none) — enhancement: a PS2 control's name (the glyph first when the font has one)
std::string control_name(int c, bool glyph) {
#if defined(__WIIU__)
    if (ui_atlas::enabled()) return control_does(c);
#endif
    const ControlRow& r = CONTROL_DEF[c];
    std::string s = r.name >= 0 ? texts()[r.name] : r.fixed;
    if (glyph && r.glyph != 0) s = std::string(1, r.glyph) + " " + s;
    return s;
}

// orig: (none) — enhancement: a page row's name
std::string row_name(int row) {
    const char* const* t = texts();
    if (row == R_DEVICE) return t[T_DEVICE];
    if (row == R_CONTROLLER) return t[T_CONTROLLER];
    if (row == R_INVERT) return t[T_INVERT];
    if (row == R_SENS) return t[T_SENS];
    if (row == R_MOUSE_MODE) return t[T_MOUSE_MODE];
    if (row == R_AIM_SENS) return t[T_AIM_SENS];
    if (row == R_MENU_MOUSE) return t[T_MENU_MOUSE];
    if (row == R_RESET) return t[T_RESET];
    return control_name(row - R_FIRST_CONTROL, true);
}

std::string device_name(int d) { return texts()[d == 0 ? T_GAMEPAD : T_KBM]; }

// orig: (none) — enhancement: a page row's value
std::string row_value(int row) {
    const char* const* t = texts();
    if (row == R_DEVICE) return device_name(device_shown());
    if (row == R_RESET) return "";
    if (cs_.host == nullptr) return "-";
    if (row == R_CONTROLLER) {  // Auto (the pad it reads now), the pad chosen (not connected: said), or the wait for a press
        std::string label;
        const int k = cs_.host->controller(&label);
        if (k == 3) return t[T_PRESS];
        if (k == 0) return label.empty() ? std::string(t[T_AUTO]) : std::string(t[T_AUTO]) + " (" + label + ")";
        return k == 1 ? label : label + " (" + t[T_AWAY] + ")";
    }
    if (row == R_INVERT) return t[cs_.host->invert_look() ? T_ON : T_OFF];
    if (row == R_MENU_MOUSE) return t[cs_.host->menu_mouse() ? T_ON : T_OFF];
    if (row == R_MOUSE_MODE) return t[cs_.host->mouse_direct() ? T_DIRECT : T_STICK];
    if (row == R_SENS || row == R_AIM_SENS) {
        const int p = static_cast<int>((row == R_SENS ? cs_.host->mouse_sensitivity() : cs_.host->aim_sensitivity()) * 100.0f + 0.5f);
        char b[16];
        std::snprintf(b, sizeof b, "x%d.%02d", p / 100, p % 100);  // (the font's '%' is a button)
        return b;
    }
    if (row == cs_.waiting_row) return "...";
#if defined(__WIIU__)
    return control_value(row - R_FIRST_CONTROL, cs_.host->row_value(row - R_FIRST_CONTROL, device_shown()));
#else
    return cs_.host->row_value(row - R_FIRST_CONTROL, device_shown());
#endif
}

// orig: (none) — enhancement: the selected row's help, or what is happening on it
std::string help_text(int row) {
    const char* const* t = texts();
    if (cs_.host != nullptr && cs_.waiting_row >= 0) {  // a new input awaited
        const int c = cs_.waiting_row - R_FIRST_CONTROL;
        const bool group = c >= C_FIRST_GROUP && c <= C_LAST_GROUP, pad = device_shown() == 0;
        int step = 0;
        cs_.host->rebind_waiting(&step);
        std::string s;
        if (!group) s = fill(t[pad ? W_BUTTON : W_KEY], control_name(c, true));
        else if (pad) s = fill(t[W_GROUP_PAD], control_name(c, true));
        else s = fill(t[W_GROUP_KEY], control_name(c, true), t[D_UP + std::clamp(step, 0, 3)]) + (step == 0 && c != 12 ? t[W_MOUSE] : "");
        return s + t[W_CANCEL];
    }
    if (row == cs_.msg_row && !cs_.msg.empty()) return cs_.msg;
    switch (row) {
        case R_DEVICE: {
            std::string s = t[H_DEVICE];
            const std::string pad = cs_.host != nullptr ? cs_.host->pad_name() : "";
            return s + " " + (pad.empty() ? std::string(t[H_NO_PAD]) : device_name(0) + ": " + pad + ".");
        }
        case R_CONTROLLER: {
            std::string label;
            if (cs_.host != nullptr && cs_.host->controller(&label) == 3) return t[H_LISTEN];
            return fill(t[H_CONTROLLER], cs_.host != nullptr ? cs_.host->row_value(0, 0) : "-");  // (what presses Cross on the pad)
        }
        case R_INVERT: return t[H_INVERT];
        case R_SENS: return t[H_SENS];
        case R_MOUSE_MODE: return t[H_MOUSE_MODE];
        case R_AIM_SENS: return t[H_AIM_SENS];
        case R_MENU_MOUSE: return t[H_MENU_MOUSE];
        case R_RESET: return t[H_RESET];
        default: break;
    }
    const int c = row - R_FIRST_CONTROL;
#if defined(__WIIU__)
    const std::string confirm = control_value(0, cs_.host != nullptr ? cs_.host->row_value(0, device_shown()) : "-");
    std::string s;
    if (CONTROL_DEF[c].action >= 0 && (c > C_LAST_GROUP || !ui_atlas::enabled())) s = std::string(t[CONTROL_DEF[c].action]) + " ";  // (else the row's name says it)
#else
    const std::string confirm = cs_.host != nullptr ? cs_.host->row_value(0, device_shown()) : "-";  // (what presses Cross now)
    std::string s;
    if (CONTROL_DEF[c].action >= 0) s = std::string(t[CONTROL_DEF[c].action]) + " ";
#endif
    const bool pad = device_shown() == 0;
    if (c >= C_FIRST_GROUP && c <= C_LAST_GROUP) return s + fill(t[pad ? H_GROUP_PAD : H_GROUP_KEY], confirm);
    return s + fill(t[pad ? H_BUTTON : H_KEY], confirm);
}

// orig: (none) — enhancement: the widget's rows for the window from cs_.top
void rows_write() {
    uint32_t row = ROWS;
    for (int i = 0; i < VISIBLE; ++i, row += 0x18) {
        const uint32_t vt = static_cast<uint32_t>(ID_FIRST + I_VALUE + i);
        sw(row, static_cast<uint32_t>(ID_FIRST + I_NAME + i));
        sw(row + 4, STEPS + static_cast<uint32_t>(i));
        sw(row + 8, vt);  // (two values, both the value's text: cross steps the byte, controls_setting_changed acts)
        sw(row + 0xc, vt);
        sw(row + 0x10, 0);
        sw(row + 0x14, 0);
        sb(STEPS + static_cast<uint32_t>(i), 0);
        sw(ROW_HELP + static_cast<uint32_t>(i) * 4, static_cast<uint32_t>(ID_FIRST + I_HELP));
    }
    for (uint32_t i = 0; i < 0x18; i += 4) sw(row + i, 0);
}

// orig: (none) — enhancement: n bytes (a multiple of 4) copied in EE RAM
void ee_copy(uint32_t dst, uint32_t src, uint32_t n) {
    for (uint32_t i = 0; i < n; i += 4) sw(dst + i, lwu(src + i));
}
// orig: (none) — enhancement: the page `page`'s slots holding `from` pointed at `to`
void slot_replace(uint32_t page, uint32_t from, uint32_t to) {
    for (uint32_t i = 0; i < 14; ++i)
        if (lwu(page + 0x44 + i * 4) == from) sw(page + 0x44 + i * 4, to);
}

// orig: (none) — enhancement: a row's value stepped by d (cross: +1, `cross` set; left / right: -1 / +1)
void row_step(int row, int d, bool cross = false) {
    ControlsHost* h = cs_.host;
    cs_.msg_row = -1;
    if (row == R_DEVICE) {
        device_shown() ^= 1;
        return;
    }
    if (h == nullptr) return;
    if (row == R_CONTROLLER) {  // left / right: the choices; Cross: the next pad pressed
        h->controller_step(cross ? 0 : d);
        return;
    }
    if (row == R_INVERT) {
        h->set_invert_look(!h->invert_look());
        return;
    }
    if (row == R_MOUSE_MODE) {
        h->set_mouse_direct(!h->mouse_direct());
        return;
    }
    if (row == R_MENU_MOUSE) {
        h->set_menu_mouse(!h->menu_mouse());
        return;
    }
    if (row == R_SENS || row == R_AIM_SENS) {
        const int p = static_cast<int>((row == R_SENS ? h->mouse_sensitivity() : h->aim_sensitivity()) * 100.0f + 0.5f);
        constexpr int n = sizeof(SENS) / sizeof(int);
        int i = 0;
        while (i < n - 1 && SENS[i] < p) ++i;  // (the nearest at or above)
        i = (i + d + n) % n;
        if (row == R_SENS) h->set_mouse_sensitivity(static_cast<float>(SENS[i]) / 100.0f);
        else h->set_aim_sensitivity(static_cast<float>(SENS[i]) / 100.0f);
        return;
    }
    if (d < 0) return;  // (the controls and reset: cross only)
    if (row == R_RESET) {
        h->reset(device_shown());
        cs_.msg_row = row;
        cs_.msg = fill(texts()[M_RESET], device_name(device_shown()));
        return;
    }
    rebind_.collect();
    if (rebind_.id != 0 && h->rebind_waiting(nullptr)) return;  // (another player's under way)
    cs_.waiting_row = row;
    cs_.rebind = rebind_.id = ++rebind_.last;
    h->rebind_begin(row - R_FIRST_CONTROL, device_shown());
}

// orig: (none) — enhancement: the host's rebinding ended: the message
void rebind_poll() {
    if (cs_.host == nullptr || cs_.waiting_row < 0) return;
    rebind_.collect();
    if (rebind_.done != cs_.rebind) return;
    const int r = rebind_.result;
    const std::vector<int>& swapped = rebind_.swapped;
    const char* const* t = texts();
    const int row = cs_.waiting_row, c = row - R_FIRST_CONTROL;
    cs_.waiting_row = -1;
    cs_.msg_row = row;
    if (r == 2) {
        cs_.msg = t[M_CANCELLED];
        return;
    }
#if defined(__WIIU__)
    cs_.msg = fill(t[M_DONE], control_name(c, true), control_value(c, cs_.host->row_value(c, device_shown())));
#else
    cs_.msg = fill(t[M_DONE], control_name(c, true), cs_.host->row_value(c, device_shown()));
#endif
    if (!swapped.empty()) {
        std::string names;
        for (const int s : swapped) names += (names.empty() ? "" : ", ") + control_name(s, true);
        cs_.msg += fill(t[M_SWAPPED], names);
    }
}
}  // namespace

// orig: (none) — enhancement (controls.h)
void controls_set_host(ControlsHost* host) { cs_.host = host; }

// orig: (none) — the page's host side of one pause menu (players.cpp's menu layers): the one in place put in `out`, `in`'s in
// place; a null `in`, or an empty one: a new page's
void controls_menu_state(std::any* out, const std::any* in) {
    PageState& here = cs_;
    if (out != nullptr) *out = here;
    const PageState* const s = in != nullptr ? std::any_cast<PageState>(in) : nullptr;
    here = s != nullptr ? *s : PageState{};
}

// orig: (none) — enhancement (controls.h)
uint32_t controls_page_install(uint32_t parent) {
#if defined(__WIIU__)
    for (int& d : cs_.devices) d = 0;  // (the GamePad)
#endif
    cs_.top = 0;
    cs_.prev_sel = 0;
    cs_.msg_row = -1;
    ee_copy(PAGE, CAMERA_PAGE, 0x84);
    ee_copy(TITLE, CAMERA_TITLE, 0x50);
    ee_copy(ROWS_WIDGET, CAMERA_SETTINGS, 0x50);
    ee_copy(HELP_WIDGET, OPTIONS_HELP, 0x50);
    sw(TITLE + 0x34, static_cast<uint32_t>(ID_FIRST + I_TITLE));
    rows_write();
    sw(ROWS_WIDGET + 0x34, ROWS);
    sw(ROWS_WIDGET + 0x38, 0);
    sw(ROWS_WIDGET + 0x40, 0);
    // the help label: the focused widget's +0x40 (the selection, mirrored) as the index into its texts (flag 0x80); its
    // box the Options page's help box (slot 1), the settings in page 0x1b6678's taller box (as graphics.cpp)
    sw(HELP_WIDGET + 0x30, 0x80);
    sw(HELP_WIDGET + 0x34, ROW_HELP);
    sw(PAGE + 0x38, parent);
    sw(PAGE + 0x40, ROWS_WIDGET);
    slot_replace(PAGE, CAMERA_TITLE, TITLE);
    slot_replace(PAGE, CAMERA_SETTINGS, ROWS_WIDGET);
    sw(PAGE + 0xc, lwu(TALL_PAGE + 0xc));
    sw(PAGE + 4, lwu(OPTIONS_PAGE + 4));
    sw(PAGE + 0x44 + 4, HELP_WIDGET);
    sw(PAGE + 0x80, 0);
    return PAGE;
}

// orig: (none) — enhancement (controls.h)
uint32_t controls_page() { return PAGE; }

// orig: (none) — enhancement (controls.h)
uint32_t controls_text(int32_t id) {
    // (the ids the widgets are given: ID_FIRST + I_*; T_* index the TEXTS tables only)
    const int32_t i = id - ID_FIRST;
    if (i < 0 || i >= I_COUNT) return 0;
    std::string s;
    int kind = 0, slot = 0;  // (the string's kind: title, Options help, name, value, help; its slot)
    if (i == I_TITLE) {
        s = texts()[T_TITLE];
        kind = 0;
    } else if (i == I_OPTIONS_HELP) {
        s = texts()[T_OPTIONS_HELP];
        kind = 1;
    } else if (i < I_VALUE) {
        slot = i - I_NAME;
        s = row_name(cs_.top + slot);
        kind = 2;
    } else if (i < I_HELP) {
        slot = i - I_VALUE;
        s = row_value(cs_.top + slot);
        kind = 3;
    } else {
        s = help_text(cs_.top + lw(ROWS_WIDGET + 0x38));
        kind = 4;
    }
    // the slots: title, Options help, names, values, help
    uint32_t at = STRINGS;
    for (int i = 0; i < kind; ++i) at += STRING_SIZE[i] * (i >= 2 && i <= 3 ? VISIBLE : 1);
    at += STRING_SIZE[kind] * static_cast<uint32_t>(slot);
    ee_put_text(at, s.c_str(), STRING_SIZE[kind]);
    return at;
}

// orig: (none) — enhancement (controls.h)
int32_t controls_title_text() { return ID_FIRST + I_TITLE; }
// orig: (none) — enhancement (controls.h)
int32_t controls_help_text() { return ID_FIRST + I_OPTIONS_HELP; }

// orig: (none) — enhancement (controls.h)
bool controls_setting_changed(uint32_t byte) {
    if (byte < STEPS || byte >= STEPS + VISIBLE) return false;
    sb(byte, 0);
    if (cs_.waiting_row < 0) row_step(cs_.top + static_cast<int>(byte - STEPS), 1, true);
    return true;
}

// orig: (none) — enhancement (controls.h)
bool controls_settings_dpad(uint32_t w, uint32_t e, uint32_t pressed) {
    if (w != ROWS_WIDGET) return false;
    rebind_poll();
    int sel = lw(w + 0x38);
    // the window moved when up / down go past its ends (the widget stops there: its rows end)
    if ((pressed & 0x4000u) != 0 && cs_.prev_sel == VISIBLE - 1 && sel == VISIBLE - 1 && cs_.top + VISIBLE < ROW_COUNT) {
        ++cs_.top;
        moby_sound_start(1, 0x11, lwu(w + 0x14));
    } else if ((pressed & 0x1000u) != 0 && cs_.prev_sel == 0 && sel == 0 && cs_.top > 0) {
        --cs_.top;
        moby_sound_start(1, 0x11, lwu(w + 0x14));
    }
    sel = lw(w + 0x38);
    if (cs_.top + sel != cs_.msg_row && cs_.waiting_row < 0) cs_.msg_row = -1;  // (a message is about its row: gone when another is chosen)
    cs_.prev_sel = sel;
    sw(w + 0x40, static_cast<uint32_t>(sel));  // (the help label's index)
    if ((pressed & 0xa000u) == 0 || cs_.waiting_row >= 0) return false;
    const uint32_t b = lwu(e + 4);
    if (b < STEPS || b >= STEPS + VISIBLE) return false;
    row_step(cs_.top + static_cast<int>(b - STEPS), (pressed & 0x8000u) != 0 ? -1 : 1);
    return true;
}


// The section view uses the same host, rebinding lifecycle and row numbers
// as the original scrolling widget. Never step a binding on a direction.
namespace options_ui {
// Show the first actual keyboard binding. The PS2 glyphs remain the default on a pad.
std::string prompt(int row, const char* pad) {
    if (!cs_.host || !cs_.host->keyboard_active()) return pad;
    const auto keys = cs_.host->row_value(row, 1);
    auto first = keys.substr(0, keys.find(", "));
    if (first == "Escape") return "Esc";
    if (first == "Left Shift") return "Shift";
    return first;
}
static int control_row(int section, int i) {
    if (section == 0) return R_CONTROLLER;
    if (section == 3) return R_INVERT + i;
    if (i == 0) return R_DEVICE;
    return i > CONTROL_ROWS ? R_RESET : R_FIRST_CONTROL + i - 1;
}
std::string binding(int section, int i, int field) {
    int r = control_row(section, i);
#if defined(__WIIU__)
    if (field == 0 && r >= R_FIRST_CONTROL + 4 && r <= R_FIRST_CONTROL + 7 && !ui_atlas::enabled())
#else
    if (field == 0 && r >= R_FIRST_CONTROL + 4 && r <= R_FIRST_CONTROL + 7)
#endif
        return control_name(r - R_FIRST_CONTROL, true).substr(0, 1);
    return field == 0 ? row_name(r) : field == 1 ? row_value(r) : help_text(r);
}
void step(int section, int i, int dir, bool confirm) {
    if (!confirm && section == 2 && i != 0) return;
    row_step(control_row(section, i), dir, confirm);
}
bool poll() {
    rebind_poll();
    return cs_.waiting_row >= 0;
}
} // namespace options_ui
#if defined(__WIIU__)
// orig: (none) — enhancement (controls.h)
int32_t controls_gamepad_draw(uint32_t w, int32_t width, int32_t top) {
    // (its 768 x 400 on the game's pixels: 512 across a 4:3 screen, 0x13e504 lines down it)
    const int32_t height = width * 400 * lw(0x0013e504) / (768 * 384), x = (lw(w + 0x20) - width) / 2;
    if (top < 0) top = (lw(w + 0x24) - height) / 2;
    gs_flat_rect(x, top, x + width, top + height, ui_atlas::ink(0x80808080u, ui_atlas::first(wiiu_buttons::kGamePad, 0, 0)), 0);
    return height;
}

// orig: (none) — enhancement (controls.h)
int32_t controls_help_draw(uint32_t w) {
    struct Line {
        std::string keys;
        int32_t action;
    };
    // (left: the stick, the four buttons, the stick pressed; right: the stick, the shoulders and the triggers, +, - and the stick pressed)
    static constexpr int8_t kSides[2][8] = {{13, 0, 1, 2, 3, 8, -1, -1}, {14, 4, 6, 5, 7, 10, 11, 9}};
    std::vector<Line> side[2];
    for (int k = 0; k < 2; ++k)
        for (const int c : kSides[k]) {
            if (c < 0) continue;
            const int32_t a = control_action(c);
            if (side[k].empty() || side[k].back().action != a) side[k].push_back({"", a});  // (two buttons for one thing: one line)
            side[k].back().keys += static_cast<char>(kGlyphs[c]);
        }
    const int32_t wide = lw(w + 0x20), high = lw(w + 0x24), top = 8 + controls_gamepad_draw(w, wide * 38 / 100, 6) + 6;
    const int32_t step = std::min<int32_t>(23, (high - top - 6) / static_cast<int32_t>(std::max(side[0].size(), side[1].size())));
    const uint32_t at = ee_stack_alloc(0x100);
    texture_block_begin(0);
    for (int k = 0; k < 2; ++k) {
        const int32_t x = k == 0 ? 16 : wide * 52 / 100, end = k == 0 ? wide * 52 / 100 - 8 : wide - 14;
        int32_t keys = 0;
        for (const Line& l : side[k]) {
            ee_put_text(at, l.keys, 0x100);
            keys = std::max(keys, text_width_small(at, -1));
        }
        int32_t y = top;
        for (const Line& l : side[k]) {
            const auto print = [&](const std::string& s, int32_t left, int32_t room) {
                ee_put_text(at, s, 0x100);
                const int32_t natural = text_width_small(at, -1);
                const float scale = natural > room ? static_cast<float>(room) / static_cast<float>(natural) : 1.0f, down = 8.0f * (1.0f - scale);
                for (const uint32_t shadow : {1u, 0u})
                    text_draw_f(shadow != 0 ? 0x80000000u : 0x80ffa888u, at, -1, effect_tex0(1), OV(0x001c3150), static_cast<float>(left) + static_cast<float>(shadow),
                                static_cast<float>(y) + static_cast<float>(shadow) + down, scale);
            };
            print(l.keys, x, keys + 1);
            print(action_text(l.action), x + keys + 6, end - (x + keys + 6));
            y += step;
        }
    }
    texture_block_end();
    ee_stack_free(0x100);
    return 2;  // (a unit a pixel of the box)
}
#endif
}  // namespace rac1
