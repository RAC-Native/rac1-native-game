// Multiplayer in the game's own menus (see mp_menu.h; docs/multiplayer-menus.md 6). Pages of ours, each a copy of the Options
// page (title, help label, picture, list), as New Game's windows are made (graphics.cpp window_build):
//
// - G4, the pause menu: its Options list gets "Multiplayer" (after Advanced), opening a page whose list is
//     - on the host's machine or alone: Off / Open: together / Open: free, the current one selected;
//     - on a guest's: Leave alone (only the host opens or closes the game; a guest leaves and joins again).
//   Cross on one gives the choice to the multiplayer code (MpMenuHooks::choose) and goes back to Options. The entries
//   follow the state while the page is shown (mp_menu_list_frame, at the list's update).
// - the main menu (the boot module): the Multiplayer button of the root page and its pages (docs/multiplayer-menus.md 12). New
//   Game and Load Game of the root page are for one player, asked nothing more:
//     Multiplayer: Online / Local
//       Online: Host (together / free, public or friends only), then New Game / Load Game and the Lobby page (11)
//               Join (the list, or a code), then the Lobby page at once: who joins chooses no game
//               Settings
//       Local:  2 / 3 / 4 players (two: then Split screen: Side by side / Top and bottom / Grid; three or four: the grid), then
//               New Game / Load Game, which starts it
//
// Only with the multiplayer code built in (RAC1_NET_LOBBY: its hooks set) and the enhancements on.
//
// EE RAM block MPM (0xda000..0xdf000; 0xdb000.. until the Online page's Independent entry needed two more texts): below the level mods' block (0xdf000, leveldata.cpp), in the PS2 kernel's first
// megabyte, where nothing of the game or the runtime lives (docs/multiplayer-menus.md 6).
#include <game/enhance/mp_menu.h>
#include <game/enhance/options_ui.hpp>
#include <game/enhance/ee_text.h>  // (the menus' strings as the PS2's bytes)

#include <game/enhance/advanced.h>
#include <game/enhance/voice_language.h>  // (pages_language)
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/pause_menu.h>

#include <cstdio>
#include <cstdlib>
#include <any>
#include <cstring>

namespace rac1 {

// (exit_menu.cpp's, update_notice.cpp's: the headers of src/game are the generated code's fingerprint)
void exit_menu_page_slot(uint32_t page);
uint32_t exit_menu_root_widget();
uint32_t updates_root_widget();
// (graphics.cpp's: the game whose slot was chosen starts)
void game_start_commit();
uint32_t mp_menu_text(int32_t id);

namespace {
MpMenuHooks g_hooks;

// the pages
enum : uint32_t { P_PAUSE, P_MAIN, P_ONLINE, P_PLAYERS, P_SPLIT, P_JOIN, P_CONTROLLERS, P_NETPLAYERS, P_GAME, P_LOBBY, P_KEYS, P_SETTINGS, P_HOST, P_LEFT, P_COUNT };
constexpr uint32_t MPM = 0x000da000u;
constexpr uint32_t MPM_END = 0x000df000u;  // (the level mods' block)
constexpr uint32_t PAGE_SIZE = 0x200;          // a page: +0 the page, +0x90 title, +0xe0 list, +0x130 help label, +0x180 picture
constexpr uint32_t LISTS = MPM + P_COUNT * 0x200;  // each page's entries (+0), helps (+0x60), pictures (+0x80), LIST_SIZE each
constexpr uint32_t LIST_SIZE = 0xb0;
constexpr uint32_t BUTTON = LISTS + P_COUNT * LIST_SIZE;  // the root page's Multiplayer button (a copy of Options')
constexpr uint32_t BUTTON_ENTRY = BUTTON + 0x50;           // its one-entry list (0x18)
constexpr uint32_t STRINGS = BUTTON + 0x70;  // the texts, made at each lookup
constexpr uint32_t STRING_SIZE = 0xa0;  // (the longest a text may be; each has the room it needs: TEXT_PLACES)
constexpr uint32_t page_at(uint32_t k) { return MPM + k * PAGE_SIZE; }
constexpr uint32_t list_of(uint32_t k) { return page_at(k) + 0xe0; }
constexpr uint32_t entries_of(uint32_t k) { return LISTS + k * LIST_SIZE; }
constexpr uint32_t helps_of(uint32_t k) { return entries_of(k) + 0x60; }
constexpr uint32_t pictures_of(uint32_t k) { return entries_of(k) + 0x80; }
constexpr uint32_t MAX_ENTRIES = 6;
static_assert(page_at(P_COUNT) <= LISTS, "the pages and the lists do not overlap");
static_assert((MAX_ENTRIES + 1) * 0xc <= 0x60 && 0x60 + (MAX_ENTRIES + 1) * 4 <= 0x80 && 0x80 + MAX_ENTRIES * 8 <= LIST_SIZE, "a list's blocks fit");

constexpr OvConst<0x001b4950u> OPTIONS_PAGE{};  // (the pause menu's; the boot module holds a copy: the main menu's windows)
constexpr OvConst<0x001b4af8u> OPTIONS_LIST{};
constexpr OvConst<0x001b86c8u> ROOT_PAGE{};     // the main menu's root page (the boot module's)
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
    I_PLAYERS_NET, I_HELP_PLAYERS_NET, I_EMPTY_SLOT, I_HELP_REMOVE, I_CODE_FMT, I_HOST, I_HELP_HOST,
    I_GAME, I_HELP_NEW, I_HELP_LOAD, I_KEEP, I_SAVE, I_DROP, I_HELP_SAVE, I_HELP_DROP,
    I_FRIENDS_ONLY, I_PUBLIC, I_HELP_FRIENDS_ONLY, I_HELP_PUBLIC, I_HELP_NET, I_HOST_SEPARATE, I_HELP_HOST_SEPARATE,
    I_RELOAD, I_HELP_RELOAD,
    I_STATIC_COUNT,
    I_DYN = I_STATIC_COUNT,  // (the entries made at each showing: games to join, players' devices; their text from g_dyn)
    I_PDYN = I_DYN + static_cast<int32_t>(MAX_ENTRIES),  // (the Players page's rows, this machine's words: g_pdyn)
    I_PHELP = I_PDYN + 4,                                   // (its help: the game's code, what Cross does)
    I_LTITLE, I_LROW, I_LHELP = I_LROW + 5,                 // (the Lobby page's: g_lobby)
    I_NOTE, I_HELP_NOTE,                                    // (the Join page's row while it has no game: g_note)
    I_KTITLE, I_KTEXT, I_KROW, I_KHELP = I_KROW + 4,        // (the on-screen keyboard's: g_keys)
    I_STITLE, I_SROW, I_SHELP = I_SROW + 4, I_SEND = I_SHELP + 3,  // (the Settings page's: g_set)
    I_OVER,                                                 // (mp_menu_overlay_text's)
    I_COUNT
};
static_assert(TEXT_FIRST + I_COUNT <= 0x7a00, "the text ids end where the quick rings' begin");
// per language (0x15ed88: 0 English, 2 French, 3 German, 4 Spanish, 5 Italian)
constexpr const char* TEXTS[5][I_STATIC_COUNT] = {
    {"Multiplayer", "Open this game to friends, or close it", "Multiplayer", "Off", "Co-op", "Shared", "Leave",
     "Nobody can join. Players already here go on alone.",
     "Friends join this game: one world, everything shared but health.",
     "Friends join with their own game: progress shared, each on any planet.",
     "Leave the host's game: you choose whether to keep the progress. The others play on.",
     "Online", "Local", "Play with friends over the internet or the local network.",
     "Play together on this computer, the screen split.",
     "Co-op", "Shared", "Join",
     "Friends join this game. One world, everything shared but health.",
     "One progress for everyone, but each on any planet they like.",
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
     "Players", "Who plays in this game, and the game's code.", "-", "Cross removes that player from the game.", "Code %s. ", "Host", "Make a game for your friends: the mode, then a new game or a save, then the lobby.",
     "Game", "A new game to play together.", "Go on together from one of your saves.", "Save?", "Save game", "Don't save", "Keep the progress in one of your own saves, then back to the main menu.", "Back to the main menu, keeping nothing.",
     "Friends only", "Public", "A game you open is joined with its code. Cross: show it to everyone.", "A game you open is on the online list: anyone can join. Cross: friends only.", "A game open to everyone, from the online list.", "Separate",
     "Each plays their own game with their own progress. You see who is on which planet.", "Reload level", "This planet loaded again for everyone in the game, the progress kept. For a game that is stuck."},
    {"Multijoueur", "Ouvrir cette partie aux amis, ou la fermer", "Multijoueur", "Ferm\x8c", "Coop", "Partag\x8c" "e",
     "Quitter", "Personne ne peut rejoindre. Les joueurs d\x8cj\x85 l\x85 continuent seuls.",
     "Les amis rejoignent cette partie : un seul monde, tout partag\x8c sauf la sant\x8c.",
     "Les amis rejoignent avec leur partie : progression partag\x8c" "e, chacun sur sa plan\x8dte.",
     "Quitter la partie de l'h\x9ete : vous choisissez de garder ou non la progression. Les autres continuent.",
     "En ligne", "Local", "Jouer avec des amis sur internet ou le r\x8cseau local.",
     "Jouer ensemble sur cet ordinateur, \x8c" "cran partag\x8c.",
     "Coop", "Partag\x8c" "e", "Rejoindre",
     "Les amis rejoignent cette partie. Un seul monde, tout partag\x8c sauf la sant\x8c.",
     "Une seule progression pour tous, mais chacun sur la plan\x8dte de son choix.",
     "Rejoindre la partie d'un ami : parties r\x8c" "centes, r\x8cseau local, code ou adresse.",
     "2 joueurs", "3 joueurs", "4 joueurs", "Joueurs sur cet ordinateur, chacun avec une manette ou le clavier.",
     "\x88" "cran partag\x8c", "C\x9ete \x85 c\x9ete", "Haut/bas", "Grille",
     "L'\x8c" "cran partag\x8c \x85 gauche et \x85 droite : pour les \x8c" "crans larges.",
     "L'\x8c" "cran partag\x8c en haut et en bas : pour les \x8c" "crans hauts.", "Quatre parties, deux par deux.",
     "Code / IP", "Tapez le code d'une partie ou l'adresse d'un h\x9ete.", "Une partie d\x8cj\x85 rejointe.",
     "Une partie sur votre r\x8cseau local.", "Manettes", "Choisissez l'appareil de chaque joueur sur cet ordinateur.",
     "Choisissez, puis appuyez sur un bouton de la manette du joueur, ou une touche pour le clavier.", "J%d: %s",
     "Clavier", "Auto", "Appuyez...",
     "Continuer", "Ouverte", "Retour au jeu.", "Seul l'h\x9ete ouvre ou ferme la partie aux amis.",
     "Joueurs", "Qui joue dans cette partie, et son code.", "-", "Croix retire ce joueur de la partie.", "Code %s. ", "Cr\x8c" "er", "Cr\x8c" "er une partie pour vos amis : le mode, puis nouvelle ou sauvegarde, puis le salon.",
     "Partie", "Une nouvelle partie \x85 jouer ensemble.", "Continuer ensemble une de vos sauvegardes.", "Sauver ?", "Sauvegarder", "Ne pas sauver", "Garder la progression dans une de vos sauvegardes, puis retour au menu principal.", "Retour au menu principal sans rien garder.",
     "Amis", "Publique", "On rejoint votre partie avec son code. Croix : la montrer \x85 tous.", "Votre partie est dans la liste en ligne : tous peuvent la rejoindre. Croix : amis seulement.", "Une partie ouverte \x85 tous, de la liste en ligne.", "S\x8cpar\x8c" "e",
     "Chacun joue sa partie avec sa progression. Vous voyez qui est sur quelle plan\x8dte.", "Recharger le niveau", "Cette plan\x8dte recharg\x8c" "e pour tous les joueurs, la progression gard\x8c" "e. Pour une partie bloqu\x8c" "e."},
    {"Mehrspieler", "Dieses Spiel f\xa7r Freunde \x9f" "ffnen oder schliessen", "Mehrspieler", "Aus", "Koop", "Geteilt",
     "Verlassen", "Niemand kann beitreten. Wer schon da ist, spielt allein weiter.",
     "Freunde treten diesem Spiel bei: eine Welt, alles geteilt ausser Gesundheit.",
     "Freunde treten mit ihrem Spiel bei: Fortschritt geteilt, jeder auf jedem Planeten.",
     "Das Spiel des Hosts verlassen: du entscheidest, ob der Fortschritt bleibt. Die anderen spielen weiter.",
     "Online", "Lokal", "Mit Freunden \xa7" "ber das Internet oder das lokale Netz spielen.",
     "Zusammen an diesem Computer spielen, der Bildschirm geteilt.",
     "Koop", "Geteilt", "Beitreten",
     "Freunde treten diesem Spiel bei. Eine Welt, alles geteilt ausser Gesundheit.",
     "Ein Fortschritt f\xa7r alle, aber jeder auf dem Planeten seiner Wahl.",
     "Dem Spiel eines Freundes beitreten: letzte Spiele, lokales Netz, Code oder Adresse.",
     "2 Spieler", "3 Spieler", "4 Spieler", "Spieler an diesem Computer, jeder mit Controller oder Tastatur.",
     "Geteilter Bildschirm", "Seitlich", "Oben/unten", "Raster",
     "Der Bildschirm links und rechts geteilt: f\xa7r breite Bildschirme.",
     "Der Bildschirm oben und unten geteilt: f\xa7r hohe Bildschirme.", "Vier Teile, zwei mal zwei.",
     "Code / IP", "Den Code eines Spiels oder die Adresse eines Hosts eingeben.", "Ein Spiel, dem du schon beigetreten bist.",
     "Ein Spiel in deinem lokalen Netz.", "Controller", "W\x87hle das Ger\x87t jedes Spielers an diesem Computer.",
     "W\x87hlen, dann eine Taste am Controller des Spielers dr\xa7" "cken, oder eine Taste der Tastatur.", "S%d: %s",
     "Tastatur", "Auto", "Dr\xa7" "cken...",
     "Weiter", "Spiel offen", "Zur\xa7" "ck zum Spiel.", "Nur der Host \x9f" "ffnet oder schliesst das Spiel f\xa7r Freunde.",
     "Spieler", "Wer in diesem Spiel spielt, und sein Code.", "-", "Kreuz entfernt diesen Spieler aus dem Spiel.", "Code %s. ", "Erstellen", "Ein Spiel f\xa7r Freunde: der Modus, dann neu oder ein Spielstand, dann die Lobby.",
     "Spiel", "Ein neues Spiel, zusammen gespielt.", "Einen deiner Spielst\x87nde zusammen weiterspielen.", "Speichern?", "Speichern", "Verwerfen", "Den Fortschritt in einem eigenen Spielstand behalten, dann zum Hauptmen\xa7.", "Zum Hauptmen\xa7, ohne etwas zu behalten.",
     "Nur Freunde", "Offen", "Deinem Spiel tritt man mit dem Code bei. Kreuz: allen zeigen.", "Dein Spiel steht in der Online-Liste: jeder kann beitreten. Kreuz: nur Freunde.", "Ein offenes Spiel aus der Online-Liste.", "Getrennt",
     "Jeder spielt sein eigenes Spiel mit eigenem Stand. Ihr seht, wer auf welchem Planeten ist.", "Level neu laden", "Dieser Planet wird f\xa7r alle Spieler neu geladen, der Fortschritt bleibt. F\xa7r ein h\x87ngendes Spiel."},
    {"Multijugador", "Abrir esta partida a amigos, o cerrarla", "Multijugador", "Cerrada", "Coop", "Compartida",
     "Salir", "Nadie puede unirse. Los que ya est\x84n siguen solos.",
     "Los amigos se unen a esta partida: un mundo, todo compartido menos la salud.",
     "Los amigos se unen con su partida: progreso compartido, cada uno en cualquier planeta.",
     "Salir de la partida del anfitri\x9cn: eliges si guardar el progreso. Los dem\x84s siguen jugando.",
     "En l\x94nea", "Local", "Jugar con amigos por internet o la red local.",
     "Jugar juntos en este ordenador, con la pantalla dividida.",
     "Coop", "Compartida", "Unirse",
     "Los amigos se unen a esta partida. Un mundo, todo compartido menos la salud.",
     "Un solo progreso para todos, pero cada uno en el planeta que quiera.",
     "Unirse a la partida de un amigo: recientes, red local, c\x9c" "digo o direcci\x9cn.",
     "2 jugadores", "3 jugadores", "4 jugadores", "Jugadores en este ordenador, cada uno con un mando o el teclado.",
     "Pantalla dividida", "Lado a lado", "Arriba/abajo", "Cuadr\x94" "cula",
     "La pantalla dividida a izquierda y derecha: para pantallas anchas.",
     "La pantalla dividida arriba y abajo: para pantallas altas.", "Cuatro partes, dos por dos.",
     "C\x9c" "digo / IP", "Escribe el c\x9c" "digo de una partida o la direcci\x9cn de un anfitri\x9cn.", "Una partida a la que ya te uniste.",
     "Una partida en tu red local.", "Mandos", "Elige el dispositivo de cada jugador en este ordenador.",
     "Elige y pulsa un bot\x9cn del mando del jugador, o una tecla para el teclado.", "J%d: %s",
     "Teclado", "Auto", "Pulsa...",
     "Seguir", "Abierta", "Volver al juego.", "Solo el anfitri\x9cn abre o cierra la partida a los amigos.",
     "Jugadores", "Qui\x8cn juega en esta partida, y su c\x9c" "digo.", "-", "Equis quita a ese jugador de la partida.", "C\x9c" "digo %s. ", "Crear", "Crea una partida para tus amigos: el modo, nueva o guardada, y luego la sala.",
     "Partida", "Una partida nueva para jugar juntos.", "Seguir juntos una de tus partidas guardadas.", "Guardar?", "Guardar", "No guardar", "Guarda el progreso en una de tus partidas y vuelve al men\xa4 principal.", "Vuelve al men\xa4 principal sin guardar nada.",
     "Solo amigos", "P\xa4" "blica", "A tu partida se entra con su c\x9c" "digo. Equis: mostrarla a todos.", "Tu partida est\x84 en la lista en l\x94nea: cualquiera puede entrar. Equis: solo amigos.", "Una partida abierta a todos, de la lista en l\x94nea.", "Separada",
     "Cada uno juega su partida con su progreso. Veis qui\x8cn est\x84 en qu\x8c planeta.", "Recargar nivel", "Este planeta se carga de nuevo para todos, el progreso se mantiene. Para una partida bloqueada."},
    {"Multiplayer", "Apri questa partita agli amici, o chiudila", "Multigiocatore", "Chiusa", "Coop",
     "Condivisa", "Esci", "Nessuno pu\x9d entrare. Chi c'\x8d gi\x85 continua da solo.",
     "Gli amici entrano in questa partita: un mondo, tutto condiviso tranne la salute.",
     "Gli amici entrano con la loro partita: progressi condivisi, ognuno su qualsiasi pianeta.",
     "Esci dalla partita dell'host: scegli tu se tenere i progressi. Gli altri continuano.",
     "Online", "Locale", "Gioca con gli amici su internet o sulla rete locale.",
     "Giocate insieme su questo computer, a schermo diviso.",
     "Coop", "Condivisa", "Entra",
     "Gli amici entrano in questa partita. Un mondo, tutto condiviso tranne la salute.",
     "Progressi in comune, ma ognuno sul pianeta che vuole.",
     "Entra nella partita di un amico: recenti, rete locale, codice o indirizzo.",
     "2 giocatori", "3 giocatori", "4 giocatori", "Giocatori su questo computer, ognuno con un controller o la tastiera.",
     "Schermo diviso", "Affiancati", "Sopra/sotto", "Griglia",
     "Lo schermo diviso a sinistra e a destra: per schermi larghi.",
     "Lo schermo diviso sopra e sotto: per schermi verticali.", "Quattro parti, due per due.",
     "Codice / IP", "Scrivi il codice di una partita o l'indirizzo di un host.", "Una partita in cui sei gi\x85 entrato.",
     "Una partita sulla tua rete locale.", "Controller", "Scegli il dispositivo di ogni giocatore su questo computer.",
     "Scegli, poi premi un tasto sul controller del giocatore, o un tasto per la tastiera.", "G%d: %s",
     "Tastiera", "Auto", "Premi...",
     "Continua", "Aperta", "Torna al gioco.", "Solo l'host apre o chiude la partita agli amici.",
     "Giocatori", "Chi gioca in questa partita, e il suo codice.", "-", "Croce rimuove quel giocatore dalla partita.", "Codice %s. ", "Crea", "Crea una partita per gli amici: la modalit\x85, poi nuova o salvata, poi la sala d'attesa.",
     "Partita", "Una nuova partita da giocare insieme.", "Continuate insieme un tuo salvataggio.", "Salvare?", "Salva", "Non salvare", "Tieni i progressi in uno dei tuoi salvataggi, poi torni al menu principale.", "Torni al menu principale senza tenere nulla.",
     "Solo amici", "Pubblica", "Nella partita che apri si entra con il codice. Croce: mostrala a tutti.", "La partita che apri \x8d nella lista online: pu\x9d entrare chiunque. Croce: solo amici.", "Una partita aperta a tutti, dalla lista online.", "Separata",
     "Ognuno gioca la sua partita con i suoi progressi. Vedete chi \x8d su quale pianeta.", "Ricarica livello", "Questo pianeta ricaricato per tutti i giocatori, i progressi restano. Per una partita bloccata."},
};

// Each text's place: as long as its longest language, 16 bytes at least (they filled the block at 0xa0 each)
constexpr uint32_t text_size(int32_t k) {
    if (k >= I_STATIC_COUNT) {
        if (k == I_PHELP || k == I_LHELP || k == I_HELP_NOTE || k == I_KHELP || (k >= I_SHELP && k <= I_SEND) || k == I_OVER) return STRING_SIZE;
        if (k >= I_DYN + 3 && k < I_PDYN) return STRING_SIZE;  // (the shared pause rows' helps)
        return 0x40;
    }
    uint32_t n = 0;
    for (const auto& lang : TEXTS) {
        uint32_t c = 0;
        while (lang[k][c] != 0) ++c;
        if (c > n) n = c;
    }
    n = (n + 1 + 15) & ~15u;
    return n < STRING_SIZE ? n : STRING_SIZE;
}
struct TextPlaces {
    uint32_t at[I_COUNT + 1];
};
constexpr TextPlaces TEXT_PLACES = [] {
    TextPlaces t{};
    uint32_t a = STRINGS;
    for (int32_t k = 0; k < I_COUNT; ++k) t.at[k] = a, a += text_size(k);
    t.at[I_COUNT] = a;
    return t;
}();
static_assert(TEXT_PLACES.at[I_COUNT] <= MPM_END, "the texts end where the block does");

struct Entry {
    int32_t name, help;
    uint32_t to;  // the page cross opens (action 3)
};

bool g_built[P_COUNT] = {};

int32_t g_shown = -1;   // the pause page's entries: the state they were made for (-1 none yet)
int32_t g_players = 2;  // Local: the players chosen (its split chosen next)
char g_dyn[MAX_ENTRIES][64] = {};  // G6: the texts of the entries made at each showing (I_DYN..)
int32_t g_pause_actions = 0, g_pause_reload = -1;  // (the pause page's rows that act, and Reload level's: -1 none)
char g_pdyn[4][64] = {};           // the Players page's rows (I_PDYN..), this machine's words
int32_t g_dyn_count = 0;
uint32_t g_dyn_sum[P_COUNT] = {};  // (each dynamic page's entries as last made: made again when they change)
int32_t g_join_kinds[MAX_ENTRIES] = {};
char g_note[64] = {}, g_note_help[160] = {};  // (the Join page's row while it has no game)
bool g_noted = false;
MpLobbyView g_lobby;               // (the Lobby page as last read)
char g_set[5][64] = {}, g_set_help[4][160] = {};  // (the Settings page: its title and rows, their helps)
int32_t g_keys_what = 0;           // (what the on-screen keyboard is for: keys_open's)
MpKeysView g_keys;                 // (the on-screen keyboard as last read)
// what the main menu's pages are choosing a game for: 0 nothing (New Game and Load Game of the root page: alone), 1 Local, 2
// Online's Host; its mode (0 together, 1 free)
int32_t g_for = 0, g_host_mode = 0;
bool g_left = false;        // a game joined is over: whether to keep its progress is to be asked (the Save? page)
bool g_left_save = false;   // ... to be kept: once saved, the main menu
uint32_t g_slots[2] = {};          // (the game's slot pages: New Game's, Load Game's)
uint32_t g_lobby_go = ~0u;         // (where its row 4 leads, as last made)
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
        // (enhancement, 22/12: Reload level after the three, for a stuck game: the world's rows, the same on every machine)
        const Entry e[] = {{I_DYN, I_DYN + SHARED_ROWS, back}, {I_DYN + 1, I_DYN + SHARED_ROWS + 1, back}, {I_DYN + 2, I_DYN + SHARED_ROWS + 2, back},
                           {I_RELOAD, I_HELP_RELOAD, back}, {I_PLAYERS_NET, I_HELP_PLAYERS_NET, page_at(P_NETPLAYERS)}};
        entries_make(P_PAUSE, e, page_in_ee(P_NETPLAYERS) ? 5 : 4, 0);
        g_pause_actions = 3, g_pause_reload = 3;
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
    g_pause_actions = static_cast<int32_t>(n), g_pause_reload = -1;
    if (st != MpMenuState::kOff) g_pause_reload = static_cast<int32_t>(n), e[n++] = {I_RELOAD, I_HELP_RELOAD, back};  // (a stuck game: 22/12)
    if (net) e[n++] = people;
    if (local) e[n++] = pads;
    entries_make(P_PAUSE, e, n, st == MpMenuState::kGuest ? 0 : static_cast<int32_t>(st));
    g_shown = static_cast<int32_t>(st) + (local ? 0x10 : 0);
}

// orig: (none) — enhancement: the Host page's entries: the modes, each to the page New Game / Load Game, and whether a game opened
// here is on the online list (cross changes it; the page stays)
uint32_t g_online_home = 0;  // (the page that starts the game: the slot page its slot was chosen on)
void host_entries(int32_t sel) {
    const int32_t listed = g_hooks.listed != nullptr ? g_hooks.listed(-1) : -1;
    const Entry o[] = {{I_HOST_TOGETHER, I_HELP_HOST_TOGETHER, page_at(P_GAME)}, {I_HOST_FREE, I_HELP_HOST_FREE, page_at(P_GAME)},
                       {I_HOST_SEPARATE, I_HELP_HOST_SEPARATE, page_at(P_GAME)},
                       {listed == 1 ? I_PUBLIC : I_FRIENDS_ONLY, listed == 1 ? I_HELP_PUBLIC : I_HELP_FRIENDS_ONLY, 0}};
    entries_make(P_HOST, o, listed >= 0 ? 4 : 3, sel);
}
// orig: (none) — enhancement: the page New Game / Load Game: the root page's own two entries (their texts, actions and slot pages),
// for a game played together; `parent` the page the mode was chosen on
void game_entries(uint32_t parent) {
    const Entry e[] = {{I_GAME, I_HELP_NEW, 0}, {I_GAME, I_HELP_LOAD, 0}};
    entries_make(P_GAME, e, 2, lw(list_of(P_GAME) + 0x40));
    for (uint32_t i = 0; i < 2; ++i) ee_copy(entries_of(P_GAME) + i * 0xc, lwu(lwu(ROOT_PAGE + 0x44 + (2 + i) * 4) + 0x34), 0xc);
    sw(page_at(P_GAME) + 0x38, parent);
}

// orig: (none) — enhancement: the Settings page's words, as they are now
void settings_words() {
    g_hooks.settings_text(-1, g_set[0], g_set_help[0]);
    for (int32_t i = 0; i < 4; ++i) g_hooks.settings_text(i, g_set[i + 1], g_set_help[i]);
}
// orig: (none) — enhancement: G6, the Join page's entries: the games to join (recent, the local network's), then "Code or
// address..." (the Multiplayer page, to type it); made again when the games change (`force`: at once)
void join_entries(bool force) {
    char names[MAX_ENTRIES][64] = {};
    int32_t n = g_hooks.join_games != nullptr ? g_hooks.join_games(names, g_join_kinds, static_cast<int32_t>(MAX_ENTRIES) - 1) : 0;
    if (n < 0) n = 0;
    g_dyn_count = n;
    for (int32_t i = 0; i < n; ++i) std::memcpy(g_dyn[i], names[i], sizeof g_dyn[i]);
    bool open = false;  // (a game open now, not only ones joined before)
    for (int32_t i = 0; i < n; ++i) open = open || g_join_kinds[i] != 0;
    g_noted = !open && g_hooks.join_note != nullptr && g_hooks.join_note(g_note, g_note_help);
    if (g_noted && n > static_cast<int32_t>(MAX_ENTRIES) - 2) n = g_dyn_count = static_cast<int32_t>(MAX_ENTRIES) - 2;
    const uint32_t sum = dyn_sum() + (g_noted ? 1u : 0u);
    if (!force && sum == g_dyn_sum[P_JOIN]) return;
    g_dyn_sum[P_JOIN] = sum;
    Entry e[MAX_ENTRIES];
    uint32_t c = 0;
    const uint32_t to = g_built[P_LOBBY] ? page_at(P_LOBBY) : static_cast<uint32_t>(ROOT_PAGE);
    if (g_noted) e[c++] = {I_NOTE, I_HELP_NOTE, 0};  // (cross on it: nothing, the page stays)
    for (int32_t i = 0; i < n; ++i) e[c++] = {I_DYN + i, g_join_kinds[i] == 1 ? I_HELP_LAN : g_join_kinds[i] == 2 ? I_HELP_NET : I_HELP_RECENT, to};
    e[c++] = {I_TYPED, I_HELP_TYPED, g_built[P_KEYS] ? page_at(P_KEYS) : static_cast<uint32_t>(ROOT_PAGE)};
    const int32_t sel = force ? 0 : lw(list_of(P_JOIN) + 0x40);
    entries_make(P_JOIN, e, c, sel < static_cast<int32_t>(c) ? sel : static_cast<int32_t>(c) - 1);
}
// orig: (none) — enhancement: the Lobby page's entries (11): the four players, then this player's own row; made again when
// where that row leads changes
void lobby_entries(bool force) {
    g_hooks.lobby(&g_lobby);
    const uint32_t go = g_lobby.go ? g_online_home : 0;
    if (force || go != g_lobby_go) {
        g_lobby_go = go;
        const Entry e[] = {{I_LROW, I_LHELP, 0}, {I_LROW + 1, I_LHELP, 0}, {I_LROW + 2, I_LHELP, 0}, {I_LROW + 3, I_LHELP, 0}, {I_LROW + 4, I_LHELP, go}};
        entries_make(P_LOBBY, e, 5, force ? 4 : lw(list_of(P_LOBBY) + 0x40));
    }
}
// orig: (none) — enhancement: G6, the Controllers page's entries: "Player n: <device>" for players 1.. (cross: that player
// takes the next device pressed; the page stays)
void controllers_entries(bool force) {
    const int32_t players = g_hooks.local_players != nullptr ? g_hooks.local_players() : 0;
    g_dyn_count = 0;
    for (int32_t n = 1; n <= players && g_dyn_count < static_cast<int32_t>(MAX_ENTRIES); ++n) {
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
    // what a slot page goes back to, and what its game is for: alone from the root page, else as chosen on our pages
    const uint32_t shown = lwu(OV(0x001b9cf0u) + 4);
    if (shown == static_cast<uint32_t>(ROOT_PAGE)) g_for = 0;
    if (shown == static_cast<uint32_t>(ROOT_PAGE) || shown == page_at(P_GAME))
        for (uint32_t p : g_slots)
            if (p != 0) sw(p + 0x38, shown);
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
// mobys' animations are set to play forward): our pages' choices that end on the root page (Join) open it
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

namespace {
// orig: (none) — enhancement: the game left for the main menu, as the pause menu's Quit Game does (menu_quit_update)
void quit_game() {
    g_left = g_left_save = false;
    sw(0x0013d384, 0);
    sw(OV(0x0015f5c0), 0xffffffffu);
    sw(OV(0x0015f5d8), 1);
    sw(OV(0x0015f570), 1);
}
}  // namespace
// orig: (none) — enhancement: the same for a room's host, whose Quit Game was confirmed in its own pause menu (room_menu.h)
void mp_menu_quit_game() { quit_game(); }
// orig: (none) — enhancement: a game joined is over (`on`): the Save? page comes as soon as the pause menu is open; or not to be
// asked any more (another game joined, the main menu)
void mp_menu_left(bool on) {
    g_left = on;
    g_left_save = false;
}
bool mp_menu_left_asking() { return g_left; }
// orig: (none) — enhancement: the pause menu's Save page has saved (save_slots_update): after the Save? page, the main menu
void mp_menu_saved() {
    if (!g_left_save) return;
    std::printf("[mp] the progress of the game left is saved: to the main menu\n");
    std::fflush(stdout);
    quit_game();
}
// orig: (none) — enhancement: the pause menu's Quit Game confirmed (menu_quit_update): true when a guest's means leaving the
// host's game (the Save? page follows), the others playing on
bool mp_menu_quit() { return mp_menu_available() && g_hooks.quit != nullptr && g_hooks.quit(); }

// Observe the existing widget without creating an EE page or changing its selection.
bool mp_menu_surface(uint32_t ms) {
    if (!g_hooks.surface) return false;  // (the HD Multiplayer pages for everyone, whatever HD Menus: Daino, 22/12)
    const auto p = lwu(ms + 4);
    MpSurface screen = MpSurface::None;
    if (p) {
        for (auto [k, id] : {std::pair{P_MAIN, MpSurface::Main}, {P_ONLINE, MpSurface::Online},
                             {P_HOST, MpSurface::Host}, {P_JOIN, MpSurface::Browser}, {P_LOBBY, MpSurface::Room},
                             {P_PAUSE, MpSurface::Pause}, {P_GAME, MpSurface::Game}, {P_PLAYERS, MpSurface::Local},
                             {P_SPLIT, MpSurface::Split}, {P_SETTINGS, MpSurface::Settings},
                             {P_CONTROLLERS, MpSurface::Controllers}, {P_NETPLAYERS, MpSurface::Players}})
            if (p == page_at(k) && page_in_ee(k)) screen = id;
    }
    const auto widget = screen == MpSurface::None ? 0u : lwu(p + 0x40);
    g_hooks.surface(screen, widget ? lw(widget + 0x40) : 0, widget);
    return screen != MpSurface::None;
}
void mp_menu_pointer(uint32_t action) {
    if (g_hooks.pointer) g_hooks.pointer(action);
}

void mp_menu_set_hooks(const MpMenuHooks& h) { g_hooks = h; }
bool mp_menu_available() { return g_hooks.state != nullptr && g_hooks.choose != nullptr; }
uint32_t mp_menu_overlay_text() { return TEXT_PLACES.at[I_OVER]; }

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
    // the Save? page (12): its Save the pause menu's own Save Game entry (the Options page's list entry with action 4, 0x1b4aa4)
    g_built[P_LEFT] = false;
    const uint32_t first = lwu(parent + 0x38);
    for (uint32_t i = 0; first != 0 && i < 14 && !g_built[P_LEFT]; ++i) {
        const uint32_t w = lwu(parent + 0x44 + i * 4);
        if (w == 0 || ovl_code_to_veldin(lwu(w)) != 0x00278840u || lwu(w + 0x34) == 0) continue;
        for (uint32_t e = lwu(w + 0x34), n = 0; n < 24 && lh(e) != 0; e += 0xc, ++n) {
            if (lh(e + 2) != 4 || lwu(e + 4) == 0) continue;
            if (!page_build(P_LEFT, I_KEEP, first)) break;
            const Entry l[] = {{I_SAVE, I_HELP_SAVE, 0}, {I_DROP, I_HELP_DROP, 0}};
            entries_make(P_LEFT, l, 2, 0);
            sh(entries_of(P_LEFT) + 2, 4);
            sw(entries_of(P_LEFT) + 4, lwu(e + 4));
            break;
        }
    }
    pause_entries(g_hooks.state());
    static bool logged = false;
    if (!logged) std::printf("[mp] pause menu: the Multiplayer page built%s\n", g_built[P_LEFT] ? "" : ", without the Save? page");
    logged = true;
    return page_at(P_PAUSE);
}

// orig: (none) — enhancement: the main menu's Multiplayer pages built (graphics_main_menu_install, the boot module), and the root
// page's button that opens them (docs/multiplayer-menus.md 12): Online: Host (the mode) / Join / Settings, Local: the players, the
// split; a mode chosen leads to New Game / Load Game, the game's own slot pages. Nothing without the multiplayer code
void mp_menu_main_install() {
    g_for = 0;
    g_button = false;
    if (g_advanced_disabled || !mp_menu_available() || g_hooks.title_host == nullptr || g_hooks.lobby == nullptr || g_hooks.lobby_press == nullptr) return;
    g_shown = -1;  // (the pause page's rows: made again at its next showing)
    const uint32_t root = ROOT_PAGE;
    for (uint32_t i = 0; i < 2; ++i) {
        const uint32_t w = lwu(root + 0x44 + (2 + i) * 4);
        if (w == 0 || lwu(w + 0x34) == 0) return;
        g_slots[i] = lwu(lwu(w + 0x34) + 4);
    }
    if (!page_build(P_MAIN, I_TITLE, root) || !page_build(P_ONLINE, I_ONLINE, page_at(P_MAIN)) || !page_build(P_HOST, I_HOST, page_at(P_ONLINE)) ||
        !page_build(P_PLAYERS, I_LOCAL, page_at(P_MAIN)) || !page_build(P_SPLIT, I_SPLIT, page_at(P_PLAYERS)) ||
        !page_build(P_GAME, I_GAME, page_at(P_HOST)) || !page_build(P_LOBBY, I_LTITLE, page_at(P_ONLINE)))
        return;
    g_lobby = MpLobbyView{};
    g_lobby_go = 0;
    const Entry l[] = {{I_LROW, I_LHELP, 0}, {I_LROW + 1, I_LHELP, 0}, {I_LROW + 2, I_LHELP, 0}, {I_LROW + 3, I_LHELP, 0}, {I_LROW + 4, I_LHELP, 0}};
    entries_make(P_LOBBY, l, 5, 4);
    g_built[P_SETTINGS] = false;
    if (g_hooks.keys_open != nullptr && g_hooks.keys_frame != nullptr && page_build(P_KEYS, I_KTITLE, page_at(P_JOIN))) {
        g_keys = MpKeysView{};
        const Entry e[] = {{I_KTEXT, I_KHELP, page_at(P_LOBBY)}};
        entries_make(P_KEYS, e, 1, 0);
        if (g_hooks.settings_text != nullptr && page_build(P_SETTINGS, I_STITLE, page_at(P_ONLINE))) {
            settings_words();
            // (the fourth: Allow Joining by Address, on or off: Cross changes it, the page stays)
            const Entry s[] = {{I_SROW, I_SHELP, page_at(P_KEYS)}, {I_SROW + 1, I_SHELP + 1, page_at(P_KEYS)}, {I_SROW + 2, I_SHELP + 2, page_at(P_KEYS)},
                               {I_SROW + 3, I_SHELP + 3, 0}};
            entries_make(P_SETTINGS, s, g_hooks.by_address != nullptr ? 4 : 3, 0);
        }
    }
    const bool join_page = g_hooks.join_games != nullptr && g_hooks.join_pick != nullptr && page_build(P_JOIN, I_JOIN, page_at(P_ONLINE));
    if (join_page) {
        g_dyn_count = 0;  // (its games looked for once it is opened)
        const Entry j[] = {{I_TYPED, I_HELP_TYPED, g_built[P_KEYS] ? page_at(P_KEYS) : root}};
        entries_make(P_JOIN, j, 1, 0);
        g_dyn_sum[P_JOIN] = 0;
    }
    const Entry m[] = {{I_ONLINE, I_HELP_ONLINE, page_at(P_ONLINE)}, {I_LOCAL, I_HELP_LOCAL, page_at(P_PLAYERS)}};
    entries_make(P_MAIN, m, g_hooks.local_setup != nullptr ? 2 : 1, 0);
    const Entry o[] = {{I_HOST, I_HELP_HOST, page_at(P_HOST)}, {I_JOIN, I_HELP_JOIN, join_page ? page_at(P_JOIN) : root}, {I_STITLE, I_SHELP, page_at(P_SETTINGS)}};
    entries_make(P_ONLINE, o, g_built[P_SETTINGS] ? 3 : 2, 0);
    host_entries(0);
    game_entries(page_at(P_HOST));
    // (two players choose their split; three or four are the grid)
    const Entry pl[] = {{I_PLAYERS_2, I_HELP_PLAYERS, page_at(P_SPLIT)}, {I_PLAYERS_3, I_HELP_PLAYERS, page_at(P_GAME)}, {I_PLAYERS_4, I_HELP_PLAYERS, page_at(P_GAME)}};
#if defined(__WIIU__)
    entries_make(P_PLAYERS, pl, 1, 0);
#else
    entries_make(P_PLAYERS, pl, 3, 0);
#endif
    const Entry sp[] = {{I_SIDE, I_HELP_SIDE, page_at(P_GAME)}, {I_STACKED, I_HELP_STACKED, page_at(P_GAME)}, {I_GRID, I_HELP_GRID, page_at(P_GAME)}};
#if defined(__WIIU__)
    entries_make(P_SPLIT, sp, 2, 0);
#else
    entries_make(P_SPLIT, sp, 3, 0);
#endif
    for (uint32_t k : {P_MAIN, P_ONLINE, P_HOST, P_PLAYERS, P_SPLIT, P_GAME, P_JOIN, P_LOBBY, P_KEYS, P_SETTINGS}) {
        if (!g_built[k]) continue;
        sw(page_at(k) + 5 * 4, 0x13);  // (slot 5: the root page's Updates button, held as the root leaves it: window_build)
        exit_menu_page_slot(page_at(k));
    }
    button_install(page_at(P_MAIN));
}

// orig: (none) — enhancement: a slot chosen on the main menu's slot page `home` (graphics.cpp): the page that follows before the
// game starts, the lobby of a game opened online, or 0: the game starts (alone, or Local). The room is opened by
// mp_menu_lobby_open, as the page comes
uint32_t mp_menu_start_page(uint32_t home) {
    if (g_advanced_disabled || !mp_menu_available() || !g_button) return 0;
    if (g_for == 0) {
        std::printf("[mp] main menu: a game alone\n");
        if (g_hooks.title_single != nullptr) g_hooks.title_single();
    }
    if (g_for != 2) return 0;
    g_online_home = home;
    sw(page_at(P_LOBBY) + 0x38, page_at(P_HOST));
    return page_at(P_LOBBY);
}
void mp_menu_lobby_open() {
    std::printf("[mp] main menu: Host %s: the lobby\n", g_host_mode == 0 ? "together" : g_host_mode == 1 ? "free" : "independent");
    g_hooks.title_host(g_host_mode);
    lobby_entries(true);
}

// orig: (none) — enhancement: whether `page` is one of the game's slot pages (graphics.cpp: opened from our pages and back, the boxes held)
bool mp_menu_slot_page(uint32_t page) { return g_button && page != 0 && (page == g_slots[0] || page == g_slots[1]); }

// orig: (none) — the pause page's host side of one pause menu (the state its rows were made for), as controls_menu_state
void mp_menu_state(std::any* out, const std::any* in) {
    if (out != nullptr) *out = g_shown;
    const int32_t* const s = in != nullptr ? std::any_cast<int32_t>(in) : nullptr;
    g_shown = s != nullptr ? *s : -1;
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
    if ((g_left || g_left_save) && ovl_reloc_level() != OVL_FRONT) {
        const uint32_t ms = OV(0x001b9cf0u);
        if (g_left_save && lwu(ms + 4) != 0 && lwu(ms + 8) == 0) g_left_save = false;  // (back from the Save page without saving)
        if (g_left && !g_built[P_LEFT]) g_left = false;  // (no such page: never asked, rather than the menu opened again and again)
        if (g_left && g_built[P_LEFT] && lwu(ms + 4) != 0 && lwu(ms + 8) == 0) {
            g_left = false;
            std::printf("[mp] pause menu: the game joined is over: keep its progress?\n");
            std::fflush(stdout);
            sw(list_of(P_LEFT) + 0x40, 0);
            sw(ms + 8, page_at(P_LEFT));
        }
    }
    if (k == P_COUNT || !mp_menu_available()) return;
    if (k == P_JOIN) join_entries(false);
    if (k == P_LOBBY) {
        lobby_entries(false);
        // (leaving it closes the lobby: the host is asked first when others are in it, by a second press)
        if (const uint32_t pressed = lwu(0x0013c940u + 0x1c4); (pressed & 0xd10) != 0 && lwu(OV(0x001b9cf0u) + 4) == page_at(P_LOBBY) &&
                                                               lwu(OV(0x001b9cf0u) + 8) == 0 && g_hooks.lobby_press(-3)) {
            sw(0x0013c940u + 0x1c4, pressed & ~0xd10u);
            moby_sound_start(2, 0x11, lwu(w + 0x14));
        }
        if ((lwu(0x0013c940u + 0x1c4) & 0x80) != 0 && lwu(OV(0x001b9cf0u) + 4) == page_at(P_LOBBY)) g_hooks.lobby_press(-2);  // (square)
        if ((lwu(0x0013c940u + 0x1c4) & 0x08) != 0 && lwu(OV(0x001b9cf0u) + 4) == page_at(P_LOBBY)) g_hooks.lobby_press(-4);  // (R1: the chat on the server)
    }
    if (k == P_SETTINGS) settings_words();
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

// orig: (none) — enhancement: the on-screen keyboard's update, in its list's place (menu_button_update): the pad to the
// multiplayer code's keyboard model; false for the other lists
bool mp_menu_keys_update(uint32_t w) {
    if (page_of_list(w) != P_KEYS || !g_built[P_KEYS] || !mp_menu_available()) return false;
    const uint32_t ms = OV(0x001b9cf0u);  // (the full-screen menu's state: +4 the page shown, +8 the next)
    if (lwu(lwu(ms + 4) + 0x40) != w || lwu(ms + 4) != page_at(P_KEYS) || lwu(ms + 8) != 0) return true;
    const uint32_t pad = 0x0013c940;  // (+0x1b4 the buttons with their repeat, +0x1c4 newly pressed)
    const uint32_t pressed = (lwu(pad + 0x1b4) & 0xf080u) | (lwu(pad + 0x1c4) & 0x0f7fu);
    switch (g_hooks.keys_frame(pressed, &g_keys)) {
        case 1:
            std::printf("[mp] main menu: the text typed is taken\n");
            if (g_keys_what != 0) {
                settings_words();
                sw(ms + 8, page_at(P_SETTINGS));
                break;
            }
            sw(page_at(P_LOBBY) + 0x38, page_at(P_JOIN));
            lobby_entries(true);
            sw(ms + 8, page_at(P_LOBBY));
            break;
        case 2: sw(ms + 8, page_at(g_keys_what != 0 ? P_SETTINGS : P_JOIN)); break;
        case 3: moby_sound_start(2, 0x11, lwu(w + 0x14)); break;
        default:
            if (pressed != 0 && g_keys.rows[0][0] != 0) moby_sound_start(1, 0x11, lwu(w + 0x14));  // (the lists' move)
            break;
    }
    std::fflush(stdout);
    return true;
}
// orig: (none) — enhancement: ... and its drawing, in the list's box with the menus' font and colours (menu_button_draw):
// the text typed, then the keys, the one under the cursor highlighted
bool mp_menu_keys_draw(uint32_t w) {
    if (page_of_list(w) != P_KEYS || !g_built[P_KEYS] || !mp_menu_available()) return false;
    const uint32_t font = OV(0x001c3150);  // (the lists' font: 12 high)
    const int32_t width = lw(w + 0x20), step = lw(w + 0x24) / 6;
    auto put = [&](int32_t x, int32_t y, uint64_t colour, uint32_t s, int32_t n) {
        const uint64_t tex = effect_tex0(1);  // (asked inside the block: the texture's place is given there)
        text_colour_codes_off();
        text_draw(x + lw(OV(0x00160278)), y + lw(OV(0x0016027c)), 0x80000000ull, s, n, tex, font);
        text_draw(x, y, colour, s, n, tex, font);
    };
    sub_002a0ba8(0x42, 0x44);
    sub_002a0ba8(0x47, 0x2004b);
    texture_block_begin(0);
    int32_t y = step - 7;
    const uint32_t text = mp_menu_text(TEXT_FIRST + I_KTEXT);
    const bool grid = g_keys.rows[0][0] != 0;
    if (!grid) y += 2 * step;
    put((width - text_width(text, -1, font)) >> 1, y, 0xffffffff8020ffffull, text, -1);
    if (grid) {
        constexpr int32_t MARGIN = 4;  // (ten keys reach the box's frame without it)
        for (int32_t r = 0; r < 4; ++r) {
            y += step;
            const uint32_t row = mp_menu_text(TEXT_FIRST + I_KROW + r);
            const int32_t n = static_cast<int32_t>(std::strlen(g_keys.rows[r]));
            for (int32_t c = 0; c < n; ++c) {
                const bool sel = r == g_keys.row && c == g_keys.column;
                const uint32_t s = row + static_cast<uint32_t>(c);
                const int32_t x = MARGIN + (2 * c + 1) * (width - 2 * MARGIN) / (2 * n);
                const uint64_t colour = sel ? 0xffffffff8020ffffull : 0xffffffff80ffa888ull;
                if (g_keys.rows[r][c] == '=') {  // (the space: a block, as the font has no letter for it)
                    gs_flat_rect(x - 4, y + 4, x + 5, y + 11, colour & 0xffffffffu, 0);
                    continue;
                }
                put(x - (text_width(s, 1, font) >> 1), y, colour, s, 1);
            }
        }
    }
    sub_001fb028();  // (the texts' colour codes on again)
    texture_block_end();
    return true;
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
                if (sel == g_pause_reload) {
                    if (g_hooks.reload != nullptr) g_hooks.reload();
                    break;
                }
                g_hooks.choose(0x100 + sel);
                break;
            }
            const bool guest = (g_shown & 0xf) == static_cast<int32_t>(MpMenuState::kGuest);
            if (sel == g_pause_reload) {
                std::printf("[mp] pause menu: Reload level chosen\n");
                if (g_hooks.reload != nullptr) g_hooks.reload();
                break;
            }
            if (sel >= g_pause_actions) break;  // (G6: Players and Controllers, pages)
            const int32_t choice = guest ? 3 : sel;
            static constexpr const char* NAMES[] = {"Off", "Open: together", "Open: free", "Leave"};
            std::printf("[mp] pause menu: Multiplayer %s chosen\n", NAMES[choice >= 0 && choice <= 3 ? choice : 0]);
            g_hooks.choose(choice);
            g_shown = -1;  // (made again at the next showing, from the state then)
            break;
        }
        case P_ONLINE:
            if (sel == 1) {
                if (g_hooks.title_save != nullptr) g_hooks.title_save(-1);  // (who joins brings no game: the host's is played)
                if (g_built[P_JOIN]) join_entries(true);  // (the Join page: its games now)
                else if (g_hooks.title_join != nullptr) g_hooks.title_join();
            }
            break;
        case P_HOST:
            if (sel == 3) {
                const int32_t on = g_hooks.listed != nullptr && g_hooks.listed(-1) == 0 ? 1 : 0;
                if (g_hooks.listed != nullptr) g_hooks.listed(on);
                std::printf("[mp] main menu: a game opened here is %s\n", on != 0 ? "public" : "for friends only");
                host_entries(3);
                break;
            }
            g_for = 2;
            g_host_mode = g_hooks.host_mode ? g_hooks.host_mode(sel) : sel;  // (0 co-op, 1 free, 2 independent: title_host)
            game_entries(page_at(P_HOST));
            std::printf("[mp] main menu: Host %s chosen\n", g_host_mode == 0 ? "together" : g_host_mode == 1 ? "free" : "independent");
            break;
        case P_JOIN:
            if (g_noted && sel == 0) break;  // (the note: nothing to choose)
            if (const int32_t i = sel - (g_noted ? 1 : 0); i >= 0 && i < g_dyn_count) {
                std::printf("[mp] main menu: Join %s chosen\n", g_dyn[i]);
                g_hooks.join_pick(i);
                sw(page_at(P_LOBBY) + 0x38, page_at(P_JOIN));
                if (g_built[P_LOBBY]) lobby_entries(true);
            } else if (g_built[P_KEYS]) {
                std::printf("[mp] main menu: Join with a code or an address chosen: to type\n");
                g_hooks.keys_open(g_keys_what = 0);
                g_hooks.keys_frame(0, &g_keys);
            } else {
                std::printf("[mp] main menu: Join with a code or an address chosen\n");
                if (g_hooks.title_join != nullptr) g_hooks.title_join();
            }
            break;
        case P_SETTINGS:
            if (sel == 3 && g_hooks.by_address != nullptr) {
                g_hooks.by_address(g_hooks.by_address(-1) == 0 ? 1 : 0);
                settings_words();
                break;
            }
            g_hooks.keys_open(g_keys_what = 1 + (sel >= 0 && sel <= 2 ? sel : 0));
            g_hooks.keys_frame(0, &g_keys);
            break;
        case P_LOBBY:
            if (sel == 4 && g_lobby_go != 0) {
                std::printf("[mp] main menu: Start chosen\n");
                if (g_hooks.lobby_press(4)) {
                    game_start_commit();
                } else {  // (someone came in or is no longer ready since the row was made: the page stays)
                    sw(entries_of(P_LOBBY) + 4 * 0xc + 4, 0);
                    g_lobby_go = 0;
                }
            } else {
                g_hooks.lobby_press(sel);
            }
            break;
        case P_LEFT:  // (its first row is the game's own Save Game, action 4: mp_menu_list_action)
            std::printf("[mp] pause menu: the progress is not kept: to the main menu\n");
            quit_game();
            break;
        case P_NETPLAYERS:
            std::printf("[mp] pause menu: Players row %d chosen\n", sel);
            if (g_hooks.net_remove != nullptr) g_hooks.net_remove(sel);
            break;
        case P_CONTROLLERS:
            if (sel >= 0 && sel < g_dyn_count && g_hooks.device_listen != nullptr) {
                std::printf("[mp] pause menu: player %d's controller to choose\n", sel + 1);
                g_hooks.device_listen(sel + 1);
            }
            break;
        case P_PLAYERS:
            g_players = 2 + (sel >= 0 && sel <= 2 ? sel : 0);
            if (g_players > 2) {
                std::printf("[mp] main menu: Local, %d players (grid) chosen\n", g_players);
                if (g_hooks.local_setup != nullptr) g_hooks.local_setup(g_players, 2);
                g_for = 1;
                game_entries(page_at(P_PLAYERS));
            }
            break;
        case P_SPLIT:
            std::printf("[mp] main menu: Local, %d players, split %d chosen\n", g_players, sel);
            if (g_hooks.local_setup != nullptr) g_hooks.local_setup(g_players, sel);
            g_for = 1;
            game_entries(page_at(P_SPLIT));
            break;
        default: break;
    }
    std::fflush(stdout);
    return true;
}

// orig: (none) — enhancement: the list `w` runs its entry's action 4 (menu_button_update): on the Save? page, the game's Save page
// is for the progress of the game left
void mp_menu_save_choice(uint32_t w) {
    if (page_of_list(w) == P_LEFT) g_left_save = true;
}

// orig: (none) — enhancement: a text of ours (ids 0x7900..), 0 for others
uint32_t mp_menu_text(int32_t id) {
    if (id < TEXT_FIRST || id >= TEXT_FIRST + I_COUNT) return 0;
    const char* const* t = TEXTS[0];
    switch (pages_language()) {
        case 2: t = TEXTS[1]; break;
        case 3: t = TEXTS[2]; break;
        case 4: t = TEXTS[3]; break;
        case 5: t = TEXTS[4]; break;
        default: break;
    }
    const uint32_t k = static_cast<uint32_t>(id - TEXT_FIRST);
    const size_t size = TEXT_PLACES.at[k + 1] - TEXT_PLACES.at[k];
    EeTextRoom room(TEXT_PLACES.at[k], size);  // (written back on the way out)
    char* p = room.data();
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
            std::snprintf(p, size, "%s%s", lead, st == MpMenuState::kTogether || st == MpMenuState::kFree ? t[I_HELP_REMOVE] : t[I_HELP_PLAYERS_NET]);
        } else {
            const char* row = g_pdyn[k - static_cast<uint32_t>(I_PDYN)];
            std::snprintf(p, size, "%s", row[0] != 0 ? row : t[I_EMPTY_SLOT]);
        }
        return TEXT_PLACES.at[k];
    }
    if (static_cast<int32_t>(k) >= I_LTITLE) {  // (the Lobby page's words and the Join page's note, made by the multiplayer code)
        const char* v = k == I_LTITLE ? g_lobby.title : k == I_LHELP ? g_lobby.help : k == I_NOTE ? g_note : k == I_HELP_NOTE ? g_note_help
                        : k == I_KTITLE ? g_keys.title : k == I_KTEXT ? g_keys.text : k == I_KHELP ? g_keys.help
                        : static_cast<int32_t>(k) >= I_SHELP ? g_set_help[k - I_SHELP] : static_cast<int32_t>(k) >= I_STITLE ? g_set[k - I_STITLE]
                        : static_cast<int32_t>(k) >= I_KROW ? g_keys.rows[k - I_KROW] : g_lobby.rows[k - I_LROW];
        std::snprintf(p, size, "%s", v[0] != 0 ? v : "-");
        return TEXT_PLACES.at[k];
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
        std::snprintf(p, size, "%s", t[help]);
        return TEXT_PLACES.at[k];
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
            std::snprintf(p, size, t[I_PLAYER_N], std::atoi(d), dev);
        }
        else if (*d == '\x1e') {
            const int32_t i = std::atoi(d + 1);
            std::snprintf(p, size, "%s", i >= 0 && i < I_STATIC_COUNT ? t[i] : "");
        } else std::snprintf(p, size, "%s", d);
        return TEXT_PLACES.at[k];
    }
    std::snprintf(p, size, "%s", t[k]);
    return TEXT_PLACES.at[k];
}

}  // namespace rac1
