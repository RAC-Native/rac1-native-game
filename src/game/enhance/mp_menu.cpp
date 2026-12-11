// Multiplayer in the game's own menus (see mp_menu.h; docs/multiplayer-menus.md 6). Pages of ours, each a copy of the Options
// page (title, help label, picture, list), as New Game's windows are made (graphics.cpp window_build):
//
// - G4, the pause menu: its Options list gets "Multiplayer" (after Advanced), opening a page whose list is
//     - on the host's machine or alone: Off / Open: together / Open: free, the current one selected;
//     - on a guest's: Leave alone (only the host opens or closes the game; a guest leaves and joins again).
//   Cross on one gives the choice to the multiplayer code (MpMenuHooks::choose) and goes back to Options. The entries
//   follow the state while the page is shown (mp_menu_list_frame, at the list's update).
// - G2 / G3, the main menu (the boot module): the Multiplayer button's pages (the button itself is G1's):
//     Multiplayer: Online / Local
//       Online: Host: together / Host: free (back to the main menu: New Game or Load Game, and the game opens to friends at
//               its first frame in play) / Join (the Multiplayer page on the title: recent, LAN, code, address)
//       Local:  2 / 3 / 4 players (two: then Split screen: Side by side / Top and bottom / Grid; three or four: the grid),
//               back to the main menu: New Game or Load Game, the players on from the first frame in play
//
// Only with the multiplayer code built in (RAC1_NET_LOBBY: its hooks set) and the enhancements on.
//
// EE RAM block MPM (0xda000..0xdf000; 0xdb000.. until the Online page's Independent entry needed two more texts): below the level mods' block (0xdf000, leveldata.cpp), in the PS2 kernel's first
// megabyte, where nothing of the game or the runtime lives (docs/multiplayer-menus.md 6).
#include <game/enhance/mp_menu.h>

#include <game/enhance/advanced.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac1 {

// (exit_menu.cpp's, update_notice.cpp's: the headers of src/game are the generated code's fingerprint)
void exit_menu_page_slot(uint32_t page);
uint32_t exit_menu_root_widget();
uint32_t updates_root_widget();

namespace {
MpMenuHooks g_hooks;

// the pages
enum : uint32_t { P_PAUSE, P_MAIN, P_ONLINE, P_PLAYERS, P_SPLIT, P_JOIN, P_CONTROLLERS, P_NETPLAYERS, P_COUNT };
constexpr uint32_t MPM = 0x000da000u;
constexpr uint32_t MPM_END = 0x000df000u;  // (the level mods' block)
constexpr uint32_t PAGE_SIZE = 0x200;          // a page: +0 the page, +0x90 title, +0xe0 list, +0x130 help label, +0x180 picture
constexpr uint32_t LISTS = MPM + P_COUNT * 0x200 + 0x80;  // each page's entries (+0), helps (+0x60), pictures (+0x80), 0x100 each
constexpr uint32_t LIST_SIZE = 0x100;
constexpr uint32_t STRINGS = LISTS + P_COUNT * LIST_SIZE;  // the texts, made at each lookup
constexpr uint32_t STRING_SIZE = 0xa0;
constexpr uint32_t page_at(uint32_t k) { return MPM + k * PAGE_SIZE; }
constexpr uint32_t list_of(uint32_t k) { return page_at(k) + 0xe0; }
constexpr uint32_t entries_of(uint32_t k) { return LISTS + k * LIST_SIZE; }
constexpr uint32_t helps_of(uint32_t k) { return entries_of(k) + 0x60; }
constexpr uint32_t pictures_of(uint32_t k) { return entries_of(k) + 0x80; }
constexpr uint32_t MAX_ENTRIES = 6;
constexpr uint32_t BUTTON = MPM + P_COUNT * PAGE_SIZE;  // G1: the root page's Multiplayer button (a copy of Options')
constexpr uint32_t BUTTON_ENTRY = BUTTON + 0x60;         // its one-entry list (0x18)
static_assert(page_at(P_COUNT) <= BUTTON && BUTTON_ENTRY + 0x18 <= LISTS, "the pages, the button and the lists do not overlap");
static_assert((MAX_ENTRIES + 1) * 0xc <= 0x60 && 0x60 + (MAX_ENTRIES + 1) * 4 <= 0x80 && 0x80 + MAX_ENTRIES * 8 <= LIST_SIZE, "a list's blocks fit");

constexpr OvConst<0x001b4950u> OPTIONS_PAGE{};  // (the pause menu's; the boot module holds a copy: the main menu's windows)
constexpr OvConst<0x001b4af8u> OPTIONS_LIST{};
constexpr OvConst<0x001b86c8u> ROOT_PAGE{};     // the main menu's root page (the boot module's)
constexpr uint32_t LANGUAGE = 0x0015ed88u;
constexpr uint32_t PICTURE_SECTOR = 0xadf00000u;  // (advanced.cpp's: our pictures; 0 the "PC+" placeholder)

// The texts: ids 0x7900.. (free: below the quick rings' 0x7a00)
constexpr int32_t TEXT_FIRST = 0x7900;
enum : int32_t {
    I_ENTRY, I_ENTRY_HELP, I_TITLE, I_OFF, I_TOGETHER, I_FREE, I_LEAVE, I_HELP_OFF, I_HELP_TOGETHER, I_HELP_FREE, I_HELP_LEAVE,
    I_ONLINE, I_LOCAL, I_HELP_ONLINE, I_HELP_LOCAL,
    I_HOST_TOGETHER, I_HOST_FREE, I_JOIN, I_HELP_HOST_TOGETHER, I_HELP_HOST_FREE, I_HELP_JOIN,
    I_PLAYERS_2, I_PLAYERS_3, I_PLAYERS_4, I_HELP_PLAYERS,
    I_SPLIT, I_SIDE, I_STACKED, I_GRID, I_HELP_SIDE, I_HELP_STACKED, I_HELP_GRID,
    I_TYPED, I_HELP_TYPED, I_HELP_RECENT, I_HELP_LAN, I_CONTROLLERS, I_HELP_CONTROLLERS, I_HELP_ASSIGN, I_PLAYER_N,
    I_DEV_KEYBOARD, I_DEV_AUTO, I_DEV_PRESS, I_KEEP_PLAYING, I_HOST_OPEN, I_HELP_KEEP, I_HELP_HOST_OPEN,
    I_PLAYERS_NET, I_HELP_PLAYERS_NET, I_EMPTY_SLOT, I_HELP_REMOVE, I_CODE_FMT, I_HOST_INDEPENDENT, I_HELP_HOST_INDEPENDENT,
    I_STATIC_COUNT,
    I_DYN = I_STATIC_COUNT,  // (the entries made at each showing: games to join, players' devices; their text from g_dyn)
    I_PDYN = I_DYN + static_cast<int32_t>(MAX_ENTRIES),  // (the Players page's rows, this machine's words: g_pdyn)
    I_PHELP = I_PDYN + 4,                                   // (its help: the game's code, what Cross does)
    I_COUNT = I_PHELP + 1
};
static_assert(STRINGS + static_cast<uint32_t>(I_COUNT) * STRING_SIZE <= MPM_END, "the texts end where the block does");
static_assert(TEXT_FIRST + I_COUNT <= 0x7a00, "the text ids end where the quick rings' begin");
// per language (0x15ed88: 0 English, 2 French, 3 German, 4 Spanish, 5 Italian)
constexpr const char* TEXTS[5][I_STATIC_COUNT] = {
    {"Multiplayer", "Open this game to friends, or close it", "Multiplayer", "Off", "Co-op", "Free", "Leave",
     "Nobody can join. Players already here go on alone.",
     "Friends join this game: one world, everything shared but health.",
     "Friends join with their own game: progress shared, each on any planet.",
     "Leave the host's game and go on alone. Only the host opens or closes it.",
     "Online", "Local", "Play with friends over the internet or the local network.",
     "Play together on this computer, the screen split.",
     "Host co-op", "Host free", "Join",
     "Start or load a game: friends join it. One world, everything shared but health.",
     "Start or load a game: friends join with their own. Progress shared, each on any planet.",
     "Join a friend's game: recent games, the local network, a code or an address.",
     "2 players", "3 players", "4 players", "Players on this computer, each with a controller or the keyboard.",
     "Split screen", "Side by side", "Top/bottom", "Grid",
     "The screen split left and right: for wide screens.", "The screen split top and bottom: for tall screens.",
     "Four parts, two by two.",
     "Code / IP", "Type a game's code or a host's address.", "A game you joined before.",
     "A game on your local network.", "Controllers", "Choose the device each player on this computer plays with.",
     "Choose, then press any button on the player's controller, or a key for the keyboard.", "P%d: %s",
     "Keyboard", "Auto", "Press...",
     "Keep playing", "Game open", "Back to the game.", "Only the host opens or closes the game to friends.",
     "Players", "Who plays in this game, and the game's code.", "-", "Cross removes that player from the game.", "Code %s. ", "Independent", "Start or load a game: friends join with their own. Nothing shared: you see who is on which planet."},
    {"Multijoueur", "Ouvrir cette partie aux amis, ou la fermer", "Multijoueur", "Ferme", "Coop", "Libre",
     "Quitter", "Personne ne peut rejoindre. Les joueurs deja la continuent seuls.",
     "Les amis rejoignent cette partie : un seul monde, tout partage sauf la sante.",
     "Les amis rejoignent avec leur partie : progression partagee, chacun sur sa planete.",
     "Quitter la partie de l'hote et continuer seul. Seul l'hote l'ouvre ou la ferme.",
     "En ligne", "Local", "Jouer avec des amis sur internet ou le reseau local.",
     "Jouer ensemble sur cet ordinateur, ecran partage.",
     "Hote coop", "Hote libre", "Rejoindre",
     "Commencez ou chargez une partie : les amis la rejoignent. Un seul monde, tout partage sauf la sante.",
     "Commencez ou chargez une partie : les amis viennent avec la leur. Progression partagee.",
     "Rejoindre la partie d'un ami : parties recentes, reseau local, code ou adresse.",
     "2 joueurs", "3 joueurs", "4 joueurs", "Joueurs sur cet ordinateur, chacun avec une manette ou le clavier.",
     "Ecran partage", "Cote a cote", "Haut/bas", "Grille",
     "L'ecran partage a gauche et a droite : pour les ecrans larges.",
     "L'ecran partage en haut et en bas : pour les ecrans hauts.", "Quatre parties, deux par deux.",
     "Code / IP", "Tapez le code d'une partie ou l'adresse d'un hote.", "Une partie deja rejointe.",
     "Une partie sur votre reseau local.", "Manettes", "Choisissez l'appareil de chaque joueur sur cet ordinateur.",
     "Choisissez, puis appuyez sur un bouton de la manette du joueur, ou une touche pour le clavier.", "J%d: %s",
     "Clavier", "Auto", "Appuyez...",
     "Continuer", "Ouverte", "Retour au jeu.", "Seul l'hote ouvre ou ferme la partie aux amis.",
     "Joueurs", "Qui joue dans cette partie, et son code.", "-", "Croix retire ce joueur de la partie.", "Code %s. ", "Independant", "Lancer ou charger une partie : les amis viennent avec la leur. Rien de partage : vous voyez qui est sur quelle planete."},
    {"Mehrspieler", "Dieses Spiel fuer Freunde oeffnen oder schliessen", "Mehrspieler", "Aus", "Koop", "Frei",
     "Verlassen", "Niemand kann beitreten. Wer schon da ist, spielt allein weiter.",
     "Freunde treten diesem Spiel bei: eine Welt, alles geteilt ausser Gesundheit.",
     "Freunde treten mit ihrem Spiel bei: Fortschritt geteilt, jeder auf jedem Planeten.",
     "Das Spiel des Hosts verlassen und allein weiterspielen. Nur der Host oeffnet oder schliesst es.",
     "Online", "Lokal", "Mit Freunden ueber das Internet oder das lokale Netz spielen.",
     "Zusammen an diesem Computer spielen, der Bildschirm geteilt.",
     "Host Koop", "Host frei", "Beitreten",
     "Ein Spiel beginnen oder laden: Freunde treten bei. Eine Welt, alles geteilt ausser Gesundheit.",
     "Ein Spiel beginnen oder laden: Freunde kommen mit ihrem eigenen. Fortschritt geteilt.",
     "Dem Spiel eines Freundes beitreten: letzte Spiele, lokales Netz, Code oder Adresse.",
     "2 Spieler", "3 Spieler", "4 Spieler", "Spieler an diesem Computer, jeder mit Controller oder Tastatur.",
     "Geteilter Bildschirm", "Seitlich", "Oben/unten", "Raster",
     "Der Bildschirm links und rechts geteilt: fuer breite Bildschirme.",
     "Der Bildschirm oben und unten geteilt: fuer hohe Bildschirme.", "Vier Teile, zwei mal zwei.",
     "Code / IP", "Den Code eines Spiels oder die Adresse eines Hosts eingeben.", "Ein Spiel, dem du schon beigetreten bist.",
     "Ein Spiel in deinem lokalen Netz.", "Controller", "Waehle das Geraet jedes Spielers an diesem Computer.",
     "Waehlen, dann eine Taste am Controller des Spielers druecken, oder eine Taste der Tastatur.", "S%d: %s",
     "Tastatur", "Auto", "Druecken...",
     "Weiter", "Spiel offen", "Zurueck zum Spiel.", "Nur der Host oeffnet oder schliesst das Spiel fuer Freunde.",
     "Spieler", "Wer in diesem Spiel spielt, und sein Code.", "-", "Kreuz entfernt diesen Spieler aus dem Spiel.", "Code %s. ", "Unabhaengig", "Spiel starten oder laden: Freunde kommen mit ihrem eigenen. Nichts geteilt: ihr seht, wer auf welchem Planeten ist."},
    {"Multijugador", "Abrir esta partida a amigos, o cerrarla", "Multijugador", "Cerrada", "Coop", "Libre",
     "Salir", "Nadie puede unirse. Los que ya estan siguen solos.",
     "Los amigos se unen a esta partida: un mundo, todo compartido menos la salud.",
     "Los amigos se unen con su partida: progreso compartido, cada uno en cualquier planeta.",
     "Salir de la partida del anfitrion y seguir solo. Solo el anfitrion la abre o la cierra.",
     "En linea", "Local", "Jugar con amigos por internet o la red local.",
     "Jugar juntos en este ordenador, con la pantalla dividida.",
     "Crear coop", "Crear libre", "Unirse",
     "Empieza o carga una partida: los amigos se unen. Un mundo, todo compartido menos la salud.",
     "Empieza o carga una partida: los amigos vienen con la suya. Progreso compartido.",
     "Unirse a la partida de un amigo: recientes, red local, codigo o direccion.",
     "2 jugadores", "3 jugadores", "4 jugadores", "Jugadores en este ordenador, cada uno con un mando o el teclado.",
     "Pantalla dividida", "Lado a lado", "Arriba/abajo", "Cuadricula",
     "La pantalla dividida a izquierda y derecha: para pantallas anchas.",
     "La pantalla dividida arriba y abajo: para pantallas altas.", "Cuatro partes, dos por dos.",
     "Codigo / IP", "Escribe el codigo de una partida o la direccion de un anfitrion.", "Una partida a la que ya te uniste.",
     "Una partida en tu red local.", "Mandos", "Elige el dispositivo de cada jugador en este ordenador.",
     "Elige y pulsa un boton del mando del jugador, o una tecla para el teclado.", "J%d: %s",
     "Teclado", "Auto", "Pulsa...",
     "Seguir", "Abierta", "Volver al juego.", "Solo el anfitrion abre o cierra la partida a los amigos.",
     "Jugadores", "Quien juega en esta partida, y su codigo.", "-", "Equis quita a ese jugador de la partida.", "Codigo %s. ", "Por separado", "Empieza o carga una partida: los amigos vienen con la suya. Nada compartido: veis quien esta en que planeta."},
    {"Multiplayer", "Apri questa partita agli amici, o chiudila", "Multigiocatore", "Chiusa", "Coop",
     "Libera", "Esci", "Nessuno puo entrare. Chi c'e gia continua da solo.",
     "Gli amici entrano in questa partita: un mondo, tutto condiviso tranne la salute.",
     "Gli amici entrano con la loro partita: progressi condivisi, ognuno su qualsiasi pianeta.",
     "Esci dalla partita dell'host e continua da solo. Solo l'host la apre o la chiude.",
     "Online", "Locale", "Gioca con gli amici su internet o sulla rete locale.",
     "Giocate insieme su questo computer, a schermo diviso.",
     "Host coop", "Host libera", "Entra",
     "Inizia o carica una partita: gli amici entrano. Un mondo, tutto condiviso tranne la salute.",
     "Inizia o carica una partita: gli amici entrano con la loro. Progressi condivisi.",
     "Entra nella partita di un amico: recenti, rete locale, codice o indirizzo.",
     "2 giocatori", "3 giocatori", "4 giocatori", "Giocatori su questo computer, ognuno con un controller o la tastiera.",
     "Schermo diviso", "Affiancati", "Sopra/sotto", "Griglia",
     "Lo schermo diviso a sinistra e a destra: per schermi larghi.",
     "Lo schermo diviso sopra e sotto: per schermi verticali.", "Quattro parti, due per due.",
     "Codice / IP", "Scrivi il codice di una partita o l'indirizzo di un host.", "Una partita in cui sei gia entrato.",
     "Una partita sulla tua rete locale.", "Controller", "Scegli il dispositivo di ogni giocatore su questo computer.",
     "Scegli, poi premi un tasto sul controller del giocatore, o un tasto per la tastiera.", "G%d: %s",
     "Tastiera", "Auto", "Premi...",
     "Continua", "Aperta", "Torna al gioco.", "Solo l'host apre o chiude la partita agli amici.",
     "Giocatori", "Chi gioca in questa partita, e il suo codice.", "-", "Croce rimuove quel giocatore dalla partita.", "Codice %s. ", "Indipendente", "Avvia o carica una partita: gli amici entrano con la loro. Niente in comune: vedete chi e su quale pianeta."},
};

struct Entry {
    int32_t name, help;
    uint32_t to;  // the page cross opens (action 3)
};

bool g_built[P_COUNT] = {};

// G1: the main menu's column (docs/multiplayer-menus.md 6, G1). The root page's buttons sit on rows given by their
// animations' first frame (the 7-frame sets 0x10..0x14: New Game, Load Game, Options, Updates, Exit, 49.5 units of the
// menu's 640 x 448 screen apart, y 144 + (set - 0x10) * 49.5; the RAC1_MENU_PROBE run of 206be42). The Multiplayer button
// takes slot 1 (kept off the screen by every page the probe saw, its widget the empty one) with Load Game's set 0x11, and
// each button of the column is moved, by its moby's height, to its row of a column centred on the screen: the whole move
// on the root page, none on the others, in between over a page change's 12 frames, so the boxes still go from the column
// to the other pages' places smoothly
constexpr uint32_t BUTTON_SLOT = 1;
constexpr uint32_t BUTTON_SET = 0x11;
constexpr uint32_t HIDDEN_SET = 0x01;  // (slot 1's set on the root and Options pages: off the screen)
constexpr float ROW = 49.5f, ROW_TOP = 144.0f, BOX_H = 35.0f, SCREEN_H = 448.0f;
constexpr float Z_PER_UNIT = 0.70f / 49.5f;  // (the rows' world heights: 0.69..0.71 apart)
bool g_button = false;  // the button is on the root page
float g_lift[14] = {};  // each slot's move up at its root place (world units)
int32_t g_shown = -1;   // the pause page's entries: the state they were made for (-1 none yet)
int32_t g_players = 2;  // Local: the players chosen (its split chosen next)
char g_dyn[MAX_ENTRIES][64] = {};  // G6: the texts of the entries made at each showing (I_DYN..)
char g_pdyn[4][64] = {};           // the Players page's rows (I_PDYN..), this machine's words
int32_t g_dyn_count = 0;
uint32_t g_dyn_sum[P_COUNT] = {};  // (each dynamic page's entries as last made: made again when they change)
int32_t g_join_kinds[MAX_ENTRIES] = {};
uint32_t dyn_sum() {
    uint32_t h = 2166136261u + static_cast<uint32_t>(g_dyn_count);
    for (int32_t i = 0; i < g_dyn_count; ++i)
        for (const char* c = g_dyn[i]; *c != 0; ++c) h = (h ^ static_cast<uint8_t>(*c)) * 16777619u;
    return h;
}

// orig: (none) — enhancement: n bytes (a multiple of 4) copied in EE RAM
void ee_copy(uint32_t dst, uint32_t src, uint32_t n) {
    for (uint32_t i = 0; i < n; i += 4) sw(dst + i, lwu(src + i));
}
// orig: (helper) every slot of page `p` holding `from` made `to`
void slot_replace(uint32_t p, uint32_t from, uint32_t to) {
    for (uint32_t i = 0; i < 14; ++i)
        if (lwu(p + 0x44 + i * 4) == from) sw(p + 0x44 + i * 4, to);
}

// orig: (none) — enhancement: page k's list entries made (at most MAX_ENTRIES), `sel` selected
void entries_make(uint32_t k, const Entry* e, uint32_t n, int32_t sel) {
    if (n > MAX_ENTRIES) n = MAX_ENTRIES;
    const uint32_t tmpl = lwu(OPTIONS_LIST + 0x34);  // (an Options entry: its flags)
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t d = entries_of(k) + i * 0xc;
        if (tmpl != 0) ee_copy(d, tmpl, 0xc);
        sh(d, static_cast<uint32_t>(TEXT_FIRST + e[i].name));
        sh(d + 2, 3);  // action 3: a page (mp_menu_choice acts first)
        sw(d + 4, e[i].to);
        sh(d + 8, 0);
        sh(d + 0xa, 0);
        sw(helps_of(k) + i * 4, static_cast<uint32_t>(TEXT_FIRST + e[i].help));
        sw(pictures_of(k) + i * 8, PICTURE_SECTOR);
        sw(pictures_of(k) + i * 8 + 4, 1);
    }
    for (uint32_t i = 0; i < 0xc; i += 4) sw(entries_of(k) + n * 0xc + i, 0);
    sw(helps_of(k) + n * 4, 0);
    sw(list_of(k) + 0x40, static_cast<uint32_t>(sel >= 0 && static_cast<uint32_t>(sel) < n ? sel : 0));
}

// orig: (none) — enhancement: page k built from the Options page (this module's: the pause menu's, or its boot module
// copy), its title text `title_text`, its parent `parent`; false when the Options page is not there
bool page_build(uint32_t k, int32_t title_text, uint32_t parent) {
    g_built[k] = false;
    const uint32_t opt = OPTIONS_PAGE, page = page_at(k);
    const uint32_t title = lwu(opt + 0x44), label = lwu(opt + 0x48), picture = lwu(opt + 0x4c), list = lwu(opt + 0x50);
    if (title == 0 || label == 0 || picture == 0 || list == 0) return false;
    const uint32_t ptitle = page + 0x90, plist = page + 0xe0, plabel = page + 0x130, ppicture = page + 0x180;
    ee_copy(page, opt, 0x84);
    ee_copy(ptitle, title, 0x50);
    ee_copy(plabel, label, 0x50);
    ee_copy(ppicture, picture, 0x50);
    ee_copy(plist, list, 0x50);
    sw(ptitle + 0x34, static_cast<uint32_t>(TEXT_FIRST + title_text));
    sw(plist + 0x34, entries_of(k));
    sw(plist + 0x38, 0);
    sw(plist + 0x3c, 0);
    sw(plabel + 0x34, helps_of(k));
    sw(ppicture + 0x30, pictures_of(k));
    sw(page + 0x38, parent);
    sw(page + 0x40, plist);
    slot_replace(page, title, ptitle);
    slot_replace(page, label, plabel);
    slot_replace(page, picture, ppicture);
    slot_replace(page, list, plist);
    sw(page + 0x80, 0);
    g_built[k] = true;
    return true;
}

// orig: (none) — enhancement: the pause page's entries for state `st`: the host's three, or a guest's Leave; the current
// state selected
// (shared: the world's pause menu, together over the network) the rows' words for this machine's role, as dynamic texts:
// the rows themselves (count, targets, selection) the same on every machine
// (from EE memory, not from this machine's flags: a guest gets the host's pages with the game's state, built where it
// never built them; the menus run in the shared simulation, so every machine must see the same pages: G4b)
bool page_in_ee(uint32_t k) { return lwu(page_at(k) + 0x40) == list_of(k) && lwu(list_of(k) + 0x34) == entries_of(k); }
constexpr int32_t SHARED_ROWS = 3;
bool shared_pause() { return g_hooks.shared != nullptr && g_hooks.shared(); }
void shared_texts(MpMenuState st) {
    static constexpr int32_t HOST[SHARED_ROWS] = {I_OFF, I_TOGETHER, I_FREE};
    static constexpr int32_t GUEST[SHARED_ROWS] = {I_LEAVE, I_HOST_OPEN, I_KEEP_PLAYING};
    for (int32_t i = 0; i < SHARED_ROWS; ++i)
        std::snprintf(g_dyn[i], sizeof g_dyn[i], "\x1e%d", st == MpMenuState::kGuest ? GUEST[i] : HOST[i]);
    g_dyn_count = SHARED_ROWS;
}
void pause_entries(MpMenuState st) {
    const uint32_t back = OPTIONS_PAGE;
    if (shared_pause()) {
        shared_texts(st);
        const Entry e[] = {{I_DYN, I_DYN + SHARED_ROWS, back}, {I_DYN + 1, I_DYN + SHARED_ROWS + 1, back}, {I_DYN + 2, I_DYN + SHARED_ROWS + 2, back},
                           {I_PLAYERS_NET, I_HELP_PLAYERS_NET, page_at(P_NETPLAYERS)}};
        entries_make(P_PAUSE, e, page_in_ee(P_NETPLAYERS) ? 4 : 3, 0);
        g_shown = 0x100 + static_cast<int32_t>(st);
        return;
    }
    // (G6: Controllers last, while players on this computer share the screen)
    const bool local = !shared_pause() && g_built[P_CONTROLLERS] && g_hooks.local_players != nullptr && g_hooks.local_players() >= 2;
    const Entry pads = {I_CONTROLLERS, I_HELP_CONTROLLERS, page_at(P_CONTROLLERS)};
    const Entry people = {I_PLAYERS_NET, I_HELP_PLAYERS_NET, page_at(P_NETPLAYERS)};
    const bool net = st != MpMenuState::kOff && page_in_ee(P_NETPLAYERS);  // (the Players page while a game is open)
    Entry e[6];
    uint32_t n = 0;
    if (st == MpMenuState::kGuest) {
        e[n++] = {I_LEAVE, I_HELP_LEAVE, back};
    } else {
        e[n++] = {I_OFF, I_HELP_OFF, back};
        e[n++] = {I_TOGETHER, I_HELP_TOGETHER, back};
        e[n++] = {I_FREE, I_HELP_FREE, back};
    }
    if (net) e[n++] = people;
    if (local) e[n++] = pads;
    entries_make(P_PAUSE, e, n, st == MpMenuState::kGuest ? 0 : static_cast<int32_t>(st));
    g_shown = static_cast<int32_t>(st) + (local ? 0x10 : 0);
}

// orig: (none) — enhancement: G6, the Join page's entries: the games to join (recent, the local network's), then "Code or
// address..." (the Multiplayer page, to type it); made again when the games change (`force`: at once)
void join_entries(bool force) {
    char names[MAX_ENTRIES][64] = {};
    int32_t n = g_hooks.join_games != nullptr ? g_hooks.join_games(names, g_join_kinds, static_cast<int32_t>(MAX_ENTRIES) - 1) : 0;
    if (n < 0) n = 0;
    g_dyn_count = n;
    for (int32_t i = 0; i < n; ++i) std::memcpy(g_dyn[i], names[i], sizeof g_dyn[i]);
    const uint32_t sum = dyn_sum();
    if (!force && sum == g_dyn_sum[P_JOIN]) return;
    g_dyn_sum[P_JOIN] = sum;
    Entry e[MAX_ENTRIES];
    uint32_t c = 0;
    for (int32_t i = 0; i < n; ++i) e[c++] = {I_DYN + i, g_join_kinds[i] == 1 ? I_HELP_LAN : I_HELP_RECENT, ROOT_PAGE};
    e[c++] = {I_TYPED, I_HELP_TYPED, ROOT_PAGE};
    const int32_t sel = force ? 0 : lw(list_of(P_JOIN) + 0x40);
    entries_make(P_JOIN, e, c, sel < static_cast<int32_t>(c) ? sel : static_cast<int32_t>(c) - 1);
}
// orig: (none) — enhancement: G6, the Controllers page's entries: "Player n: <device>" for players 2.. (cross: that player
// takes the next device pressed; the page stays)
void controllers_entries(bool force) {
    const int32_t players = g_hooks.local_players != nullptr ? g_hooks.local_players() : 0;
    g_dyn_count = 0;
    for (int32_t n = 2; n <= players && g_dyn_count < static_cast<int32_t>(MAX_ENTRIES); ++n) {
        char pad[48] = {};
        const int32_t d = g_hooks.device != nullptr ? g_hooks.device(n, pad, sizeof pad) : 1;
        // (formatted at the text's lookup, in the language then: "n\x1f" and the device, a text of ours "\x1e<id>" or a name)
        if (d >= 3) std::snprintf(g_dyn[g_dyn_count], sizeof g_dyn[0], "%d\x1fPad %d", n, d - 2);  // (a short name: the box is narrow)
        else std::snprintf(g_dyn[g_dyn_count], sizeof g_dyn[0], "%d\x1f\x1e%d", n, d == 2 ? I_DEV_KEYBOARD : d < 0 ? I_DEV_PRESS : I_DEV_AUTO);
        ++g_dyn_count;
    }
    const uint32_t sum = dyn_sum();
    if (!force && sum == g_dyn_sum[P_CONTROLLERS]) return;
    g_dyn_sum[P_CONTROLLERS] = sum;
    Entry e[MAX_ENTRIES];
    for (int32_t i = 0; i < g_dyn_count; ++i) e[i] = {I_DYN + i, I_HELP_ASSIGN, 0};  // (target 0: the page stays)
    const int32_t sel = force ? 0 : lw(list_of(P_CONTROLLERS) + 0x40);
    entries_make(P_CONTROLLERS, e, static_cast<uint32_t>(g_dyn_count), sel < g_dyn_count ? sel : 0);
}

// orig: (none) — enhancement: the page whose list is `w`, P_COUNT for none of ours
uint32_t page_of_list(uint32_t w) {
    for (uint32_t k = 0; k < P_COUNT; ++k)
        if (w == list_of(k) && page_in_ee(k)) return k;
    return P_COUNT;
}
// orig: (none) — enhancement: G1, the root page's Multiplayer button (slot 1, opening `first`, the Multiplayer page)
// between Load Game and Options, and the column's moves (g_lift)
void button_install(uint32_t first) {
    const uint32_t root = ROOT_PAGE;
    const uint32_t w_new = lwu(root + 0x44 + 2 * 4), w_load = lwu(root + 0x44 + 3 * 4), w_opt = lwu(root + 0x44 + 4 * 4);
    const uint32_t w_slot = lwu(root + 0x44 + BUTTON_SLOT * 4);
    if (w_new == 0 || w_load == 0 || w_opt == 0 || lwu(w_opt + 0x34) == 0) return;
    // the slot must be the empty one the original gives it (no update, no drawing), or ours already
    if (w_slot != BUTTON && (w_slot == 0 || lwu(w_slot) != 0 || lwu(w_slot + 4) != 0)) return;
    if (w_slot != BUTTON && lwu(root + BUTTON_SLOT * 4) != HIDDEN_SET) return;
    ee_copy(BUTTON, w_opt, 0x50);
    ee_copy(BUTTON_ENTRY, lwu(w_opt + 0x34), 0x18);
    sh(BUTTON_ENTRY, static_cast<uint32_t>(TEXT_FIRST + I_TITLE));
    sh(BUTTON_ENTRY + 2, 3);  // action 3: the Multiplayer page
    sw(BUTTON_ENTRY + 4, first);
    sh(BUTTON_ENTRY + 0xa, 0);
    sw(BUTTON + 0x34, BUTTON_ENTRY);
    sw(BUTTON + 0x40, 0);
    sw(BUTTON + 0x38, w_load);  // (up)
    sw(BUTTON + 0x3c, w_opt);   // (down)
    sw(w_load + 0x3c, BUTTON);
    sw(w_opt + 0x38, BUTTON);
    sw(root + BUTTON_SLOT * 4, BUTTON_SET);
    sw(root + 0x44 + BUTTON_SLOT * 4, BUTTON);
    // the column, top to bottom: each slot and the set its row comes from
    struct Row { uint32_t slot, set; };
    Row rows[6];
    uint32_t n = 0;
    rows[n++] = {2, lwu(root + 2 * 4)};
    rows[n++] = {3, lwu(root + 3 * 4)};
    rows[n++] = {BUTTON_SLOT, BUTTON_SET};
    rows[n++] = {4, lwu(root + 4 * 4)};
    if (lwu(root + 0x44 + 5 * 4) != 0 && lwu(root + 0x44 + 5 * 4) == updates_root_widget()) rows[n++] = {5, lwu(root + 5 * 4)};
    if (exit_menu_root_widget() != 0 && lwu(root + 0x44 + 7 * 4) == exit_menu_root_widget()) rows[n++] = {7, lwu(root + 7 * 4)};
    const float top = (SCREEN_H - ((static_cast<float>(n) - 1.0f) * ROW + BOX_H)) * 0.5f;
    for (float& l : g_lift) l = 0.0f;
    for (uint32_t i = 0; i < n; ++i) {
        if (rows[i].set < 0x10 || rows[i].set > 0x14) {  // (not one of the probed rows: the column left as it is)
            for (float& l : g_lift) l = 0.0f;
            std::printf("[mp] main menu: slot %u's set 0x%x is not a known row: the column not moved\n", rows[i].slot, rows[i].set);
            break;
        }
        const float now = ROW_TOP + static_cast<float>(rows[i].set - 0x10) * ROW, want = top + static_cast<float>(i) * ROW;
        g_lift[rows[i].slot] = (now - want) * Z_PER_UNIT;
    }
    if (!g_button) std::printf("[mp] main menu: the Multiplayer button added (%u rows, the column from y %.1f)\n", n, top);
    g_button = true;
}
}  // namespace

// orig: (none) — enhancement: G1, the main menu's frame, before its mobys' updates (title_menu_update): each button's moby
// at its height, from the menu's height `base_z`: its slot's lift times `root`, how much the root page is shown (1 on it,
// 0 on the others, in between over a page change's 12 frames: title_menu.cpp)
void mp_menu_title_frame(uint32_t mobys, float base_z, float root) {
    if (!g_button) return;
    for (uint32_t i = 0; i < 14; ++i) {
        const uint32_t m = lwu(mobys + i * 4);
        if (m == 0) continue;
        swc1(m + 0x18, base_z + g_lift[i] * root);
    }
}

// orig: (none) — enhancement: G1, a page change of the main menu from `cur` to `to` (title_menu_update, before the mobys'
// animations): leaving the root page, the Multiplayer button's box leaves with the others (the page's slot 1 off the
// screen: Load Game's row's animation instead, as the Exit button's slot 7 does)
void mp_menu_page_leave(uint32_t cur, uint32_t to) {
    if (!g_button || cur != static_cast<uint32_t>(ROOT_PAGE) || to == 0 || to == cur) return;
    if (lwu(to + BUTTON_SLOT * 4) == HIDDEN_SET) sw(to + BUTTON_SLOT * 4, BUTTON_SET);
}

// orig: (none) — enhancement: G1, a page change of the main menu back from `cur` to `to` (title_menu_update, after the
// mobys' animations are set to play back): coming back to the root page, the Multiplayer button's moby plays its row's
// animation back to its place whatever page it comes from (a page further down than the root's own children, such as
// Load Game's, left it posed off the screen: as the Updates and Exit buttons, graphics_menu_back)
void mp_menu_page_back(uint32_t cur, uint32_t to, uint32_t mobys) {
    if (!g_button || cur == 0 || to != static_cast<uint32_t>(ROOT_PAGE)) return;
    if (lwu(ROOT_PAGE + 0x44 + BUTTON_SLOT * 4) != BUTTON) return;
    const uint32_t m = lwu(mobys + BUTTON_SLOT * 4);
    if (m == 0) return;
    const uint32_t seq = lwu(lwu(m + 0x24) + 0x48 + BUTTON_SET * 4);
    moby_set_anim(m, BUTTON_SET, static_cast<int32_t>(lbu(seq + 0x10)) - 1);
    swc1(m + 0x58, -1.0f);
}

// orig: (none) — enhancement: G1, a page change of the main menu forward from `cur` to `to` (title_menu_update, after the
// mobys' animations are set to play forward): our pages' choices that end on the root page (Host, Join, Local) open it
// forward, which would play the root's sets from their first frame to their last, the boxes' places off the screen
// (PC run g1d on ae69aac: every row gone, the page still taking input). The root is entered by playing its sets back
// to their first frame instead, as the game does coming back to it
bool mp_menu_is_page(uint32_t page);
void mp_menu_page_forward(uint32_t cur, uint32_t to, uint32_t mobys) {
    if (to != static_cast<uint32_t>(ROOT_PAGE) || !mp_menu_is_page(cur)) return;
    for (uint32_t i = 0; i < 0xe; ++i) {
        const uint32_t m = lwu(mobys + i * 4);
        if (m == 0) continue;
        const uint32_t set = lwu(ROOT_PAGE + i * 4);
        const uint32_t seq = lwu(lwu(m + 0x24) + 0x48 + set * 4);
        moby_set_anim(m, set, static_cast<int32_t>(lbu(seq + 0x10)) - 1);
        swc1(m + 0x58, -1.0f);
    }
}

void mp_menu_set_hooks(const MpMenuHooks& h) { g_hooks = h; }
bool mp_menu_available() { return g_hooks.state != nullptr && g_hooks.choose != nullptr; }

// orig: (none) — enhancement: the pause menu's Multiplayer page built (advanced_menu_install, the pause menu's alone), its
// parent `parent` (the Options page); its address, 0 when there is none (no multiplayer, the enhancements off)
uint32_t mp_menu_pause_install(uint32_t parent) {
    if (g_advanced_disabled || !mp_menu_available() || !page_build(P_PAUSE, I_TITLE, parent)) return 0;
    if (g_hooks.local_players != nullptr && page_build(P_CONTROLLERS, I_CONTROLLERS, page_at(P_PAUSE))) controllers_entries(true);
    if (g_hooks.net_players != nullptr && page_build(P_NETPLAYERS, I_PLAYERS_NET, page_at(P_PAUSE))) {
        // (four rows always, the same on every machine: the menu may be the world's, G4b; each machine's words in them)
        const Entry e[] = {{I_PDYN, I_PHELP, 0}, {I_PDYN + 1, I_PHELP, 0}, {I_PDYN + 2, I_PHELP, 0}, {I_PDYN + 3, I_PHELP, 0}};
        entries_make(P_NETPLAYERS, e, 4, 0);
    }
    pause_entries(g_hooks.state());
    static bool logged = false;
    if (!logged) std::printf("[mp] pause menu: the Multiplayer page built\n");
    logged = true;
    return page_at(P_PAUSE);
}

// orig: (none) — enhancement: the main menu's Multiplayer pages built (graphics_main_menu_install, the boot module): the
// first page's address (the Multiplayer button opens it: G1), 0 when there is none
uint32_t mp_menu_main_install() {
    if (g_advanced_disabled || !mp_menu_available() || g_hooks.title_host == nullptr) return 0;
    g_shown = -1;  // (the pause page's rows: made again at its next showing)
    const uint32_t root = ROOT_PAGE;
    if (!page_build(P_MAIN, I_TITLE, root) || !page_build(P_ONLINE, I_ONLINE, page_at(P_MAIN)) ||
        !page_build(P_PLAYERS, I_LOCAL, page_at(P_MAIN)) || !page_build(P_SPLIT, I_SPLIT, page_at(P_PLAYERS)))
        return 0;
    const bool join_page = g_hooks.join_games != nullptr && g_hooks.join_pick != nullptr && page_build(P_JOIN, I_JOIN, page_at(P_ONLINE));
    const Entry m[] = {{I_ONLINE, I_HELP_ONLINE, page_at(P_ONLINE)}, {I_LOCAL, I_HELP_LOCAL, page_at(P_PLAYERS)}};
    entries_make(P_MAIN, m, g_hooks.local_setup != nullptr ? 2 : 1, 0);
    // (Independent, multiplayer-modes.md 16: free mode with nothing shared; last of the hosts, before Join)
    const Entry o[] = {{I_HOST_TOGETHER, I_HELP_HOST_TOGETHER, root}, {I_HOST_FREE, I_HELP_HOST_FREE, root},
                       {I_HOST_INDEPENDENT, I_HELP_HOST_INDEPENDENT, root}, {I_JOIN, I_HELP_JOIN, join_page ? page_at(P_JOIN) : root}};
    if (join_page) {
        g_dyn_count = 0;  // (its games looked for once it is opened)
        const Entry j[] = {{I_TYPED, I_HELP_TYPED, root}};
        entries_make(P_JOIN, j, 1, 0);
        g_dyn_sum[P_JOIN] = 0;
    }
    entries_make(P_ONLINE, o, 4, 0);
    // (two players choose their split; three or four are the grid: back to the main menu)
    const Entry pl[] = {{I_PLAYERS_2, I_HELP_PLAYERS, page_at(P_SPLIT)}, {I_PLAYERS_3, I_HELP_PLAYERS, root}, {I_PLAYERS_4, I_HELP_PLAYERS, root}};
    entries_make(P_PLAYERS, pl, 3, 0);
    const Entry sp[] = {{I_SIDE, I_HELP_SIDE, root}, {I_STACKED, I_HELP_STACKED, root}, {I_GRID, I_HELP_GRID, root}};
    entries_make(P_SPLIT, sp, 3, 0);
    for (uint32_t k = P_MAIN; k <= P_JOIN; ++k) {
        if (!g_built[k]) continue;
        sw(page_at(k) + 5 * 4, 0x13);  // (slot 5: the root page's Updates button, held as the root leaves it: window_build)
        exit_menu_page_slot(page_at(k));
    }
    static bool logged = false;
    if (!logged) std::printf("[mp] main menu: the Multiplayer pages built\n");
    logged = true;
    button_install(page_at(P_MAIN));
    return page_at(P_MAIN);
}

// orig: (none) — enhancement: whether `page` is one of ours (graphics_menu_back: leaving it, the parent's boxes)
bool mp_menu_is_page(uint32_t page) {
    for (uint32_t k = 0; k < P_COUNT; ++k)
        if (page == page_at(k) && page_in_ee(k)) return true;
    return false;
}

// orig: (none) — enhancement: the pause menu's Options entry (its text, help text), for advanced.cpp's list
int32_t mp_menu_entry_text() { return TEXT_FIRST + I_ENTRY; }
int32_t mp_menu_entry_help() { return TEXT_FIRST + I_ENTRY_HELP; }

// orig: (none) — enhancement: the list `w`'s update starts (menu_button_update): the pause page's entries made again when
// the state changed (a guest joined, the game closed) while it is shown
void mp_menu_list_frame(uint32_t w) {
    const uint32_t k = page_of_list(w);
    if (k == P_COUNT || !mp_menu_available()) return;
    if (k == P_JOIN) join_entries(false);
    if (k == P_CONTROLLERS) controllers_entries(false);
    if (k != P_PAUSE) return;
    const MpMenuState st = g_hooks.state();
    if (shared_pause()) {  // (the rows stay: only this machine's words follow its role)
        // (whether the rows are there yet: from EE, the same on every machine; this machine's words made if not yet)
        if (static_cast<int32_t>(lhu(entries_of(P_PAUSE))) != TEXT_FIRST + I_DYN) pause_entries(st);
        else if (g_shown != 0x100 + static_cast<int32_t>(st)) shared_texts(st), g_shown = 0x100 + static_cast<int32_t>(st);
        return;
    }
    const bool local = g_built[P_CONTROLLERS] && g_hooks.local_players != nullptr && g_hooks.local_players() >= 2;
    if (static_cast<int32_t>(st) + (local ? 0x10 : 0) != g_shown) pause_entries(st);
}

// orig: (none) — enhancement: the list `w` runs its entry's action 3 (menu_button_update): ours acts (then the entry's
// page is opened as for any action 3); true for our lists
bool mp_menu_choice(uint32_t w) {
    const uint32_t k = page_of_list(w);
    if (k == P_COUNT || !mp_menu_available()) return false;
    const int32_t sel = lw(w + 0x40);
    switch (k) {
        case P_PAUSE: {
            if (static_cast<int32_t>(lhu(entries_of(P_PAUSE))) == TEXT_FIRST + I_DYN) {  // (shared rows, from EE: the row;
                // the multiplayer code acts where the Cross was this machine's)
                if (g_shown < 0x100) shared_texts(g_hooks.state()), g_shown = 0x100 + static_cast<int32_t>(g_hooks.state());
                std::printf("[mp] pause menu (shared): row %d chosen\n", sel);
                g_hooks.choose(0x100 + sel);
                break;
            }
            const bool guest = (g_shown & 0xf) == static_cast<int32_t>(MpMenuState::kGuest);
            if ((guest && sel == 1) || (!guest && sel == 3)) break;  // (G6: Controllers, a page)
            const int32_t choice = guest ? 3 : sel;
            static constexpr const char* NAMES[] = {"Off", "Open: together", "Open: free", "Leave"};
            std::printf("[mp] pause menu: Multiplayer %s chosen\n", NAMES[choice >= 0 && choice <= 3 ? choice : 0]);
            g_hooks.choose(choice);
            g_shown = -1;  // (made again at the next showing, from the state then)
            break;
        }
        case P_ONLINE:
            if (sel <= 2) {
                static constexpr const char* MODES[] = {"together", "free", "independent"};
                std::printf("[mp] main menu: Host %s chosen (opened once the game plays)\n", MODES[sel < 0 ? 0 : sel]);
                if (g_hooks.title_host != nullptr) g_hooks.title_host(sel < 0 ? 0 : sel);
            } else if (!g_built[P_JOIN]) {
                std::printf("[mp] main menu: Join chosen\n");
                if (g_hooks.title_join != nullptr) g_hooks.title_join();
            } else {
                join_entries(true);  // (the Join page: its games now)
            }
            break;
        case P_JOIN:
            if (sel >= 0 && sel < g_dyn_count) {
                std::printf("[mp] main menu: Join %s chosen\n", g_dyn[sel]);
                g_hooks.join_pick(sel);
            } else {
                std::printf("[mp] main menu: Join with a code or an address chosen\n");
                if (g_hooks.title_join != nullptr) g_hooks.title_join();
            }
            break;
        case P_NETPLAYERS:
            std::printf("[mp] pause menu: Players row %d chosen\n", sel);
            if (g_hooks.net_remove != nullptr) g_hooks.net_remove(sel);
            break;
        case P_CONTROLLERS:
            if (sel >= 0 && sel < g_dyn_count && g_hooks.device_listen != nullptr) {
                std::printf("[mp] pause menu: player %d's controller to choose\n", sel + 2);
                g_hooks.device_listen(sel + 2);
            }
            break;
        case P_PLAYERS:
            g_players = 2 + (sel >= 0 && sel <= 2 ? sel : 0);
            if (g_players > 2) {
                std::printf("[mp] main menu: Local, %d players (grid) chosen\n", g_players);
                if (g_hooks.local_setup != nullptr) g_hooks.local_setup(g_players, 2);
            }
            break;
        case P_SPLIT:
            std::printf("[mp] main menu: Local, %d players, split %d chosen\n", g_players, sel);
            if (g_hooks.local_setup != nullptr) g_hooks.local_setup(g_players, sel);
            break;
        default: break;
    }
    std::fflush(stdout);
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
    if (static_cast<int32_t>(k) >= I_DYN && static_cast<int32_t>(k) < I_DYN + 2 * SHARED_ROWS && g_shown < 0x100 && shared_pause() &&
        static_cast<int32_t>(lhu(entries_of(P_PAUSE))) == TEXT_FIRST + I_DYN) {
        shared_texts(g_hooks.state());  // (the rows came with the host's state: this machine's words for them)
        g_shown = 0x100 + static_cast<int32_t>(g_hooks.state());
    }
    if (static_cast<int32_t>(k) >= I_PDYN && static_cast<int32_t>(k) <= I_PHELP) {  // (the Players page: this machine's words)
        char code[32] = {};
        if (g_hooks.net_players != nullptr) g_hooks.net_players(g_pdyn, code, sizeof code);
        if (static_cast<int32_t>(k) == I_PHELP) {
            char lead[48] = {};
            if (code[0] != 0) std::snprintf(lead, sizeof lead, t[I_CODE_FMT], code);
            const MpMenuState st = g_hooks.state();
            std::snprintf(p, STRING_SIZE, "%s%s", lead, st == MpMenuState::kTogether || st == MpMenuState::kFree ? t[I_HELP_REMOVE] : t[I_HELP_PLAYERS_NET]);
        } else {
            const char* row = g_pdyn[k - static_cast<uint32_t>(I_PDYN)];
            std::snprintf(p, STRING_SIZE, "%s", row[0] != 0 ? row : t[I_EMPTY_SLOT]);
        }
        return STRINGS + k * STRING_SIZE;
    }
    if (static_cast<int32_t>(k) >= I_DYN + SHARED_ROWS && static_cast<int32_t>(k) < I_DYN + 2 * SHARED_ROWS && g_shown >= 0x100) {
        // (shared pause rows' helps: the row's word's own help)
        const int32_t row = static_cast<int32_t>(k) - I_DYN - SHARED_ROWS;
        const int32_t word = std::atoi(g_dyn[row] + 1);
        int32_t help = I_HELP_KEEP;
        switch (word) {
            case I_OFF: help = I_HELP_OFF; break;
            case I_TOGETHER: help = I_HELP_TOGETHER; break;
            case I_FREE: help = I_HELP_FREE; break;
            case I_LEAVE: help = I_HELP_LEAVE; break;
            case I_HOST_OPEN: help = I_HELP_HOST_OPEN; break;
            default: break;
        }
        std::snprintf(p, STRING_SIZE, "%s", t[help]);
        return STRINGS + k * STRING_SIZE;
    }
    if (static_cast<int32_t>(k) >= I_DYN) {  // (G6: an entry made at the showing; a player's "n\x1fdevice" formatted)
        const char* d = g_dyn[k - static_cast<uint32_t>(I_DYN)];
        const char* sep = std::strchr(d, '\x1f');
        if (sep != nullptr) {
            const char* dev = sep + 1;
            if (*dev == '\x1e') {
                const int32_t i = std::atoi(dev + 1);
                dev = i >= 0 && i < I_STATIC_COUNT ? t[i] : "";
            }
            std::snprintf(p, STRING_SIZE, t[I_PLAYER_N], std::atoi(d), dev);
        }
        else if (*d == '\x1e') {
            const int32_t i = std::atoi(d + 1);
            std::snprintf(p, STRING_SIZE, "%s", i >= 0 && i < I_STATIC_COUNT ? t[i] : "");
        } else std::snprintf(p, STRING_SIZE, "%s", d);
        return STRINGS + k * STRING_SIZE;
    }
    std::strncpy(p, t[k], STRING_SIZE - 1);
    p[STRING_SIZE - 1] = 0;
    return STRINGS + k * STRING_SIZE;
}

}  // namespace rac1
