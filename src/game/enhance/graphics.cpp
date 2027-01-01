#include <game/enhance/options_ui.hpp>
#include <game/enhance/ee_text.h>  // (the menus' strings as the PS2's bytes)
// The Display and Graphics pages and the new game's mode popup (see graphics.h). Not a port: everything here is
// new, written on top of the original's menu data
// so that the pages look and behave like the game's own.
//
// Two pages of the same make: Display (the window, the picture's shape, the view, the detail: the PS2's compromises
// removed) and Graphics (the switch Original / Enhanced, a preset, then every addition of ours: the modern lighting, the
// materials, grass, ambient particles). Graphics: Original draws the original's picture whatever the rows under it hold (they are
// hidden and kept); the one gate is graphics_enhanced(), through which apply() sets the renderer's switches.
//
// Each page is a copy of the Camera page (0x1b5a60), as the Advanced page: its title and
// its settings widget (0x27ef00 / 0x27f0a8: rows of a name, the byte it sets and up to 4 value
// texts, cross cycling the byte modulo their count). Our rows have more values than 4 (levels of
// detail, sizes, percents): each row's byte is a "step" byte with two values whose texts are both
// the row's value text, made here from the setting's real value; when the widget steps the byte,
// graphics_setting_changed steps the real value and puts the byte back to 0. Left / right step our
// rows back / forward (graphics_settings_dpad, a hook in the widget's update that only acts on our
// widgets). A help label (a copy of Options' help label 0x1b4b68, its box the Options page's help
// box) shows the selected row's help: the widget's selection +0x38 is mirrored at +0x40, which the
// label reads (its flag 0x80: the focused widget's +0x40). The rows are more than the box shows at
// once (the widget spreads them over its height): the widget is given a window of VISIBLE of them,
// moved when up / down go past its ends (as the Controls page, controls.cpp).
//
// New Game, once its save slot is chosen, opens two windows, each a copy of the pause menu's Options page (0x1b4950: its
// title, list, help label and picture). The first, the mode: Original / Modern (the gameplay rows of the Advanced page,
// advanced_apply_mode). The second, the graphics preset: Current / Original / Low / Medium / High (the Graphics page only;
// the Display page is never touched). Then the lobby, when the game is opened online (mp_menu.cpp), after a save too. The last
// choice opens the slot page again, which starts the game, the mode and the preset applied then (game_start_ask,
// game_start_go; docs/multiplayer-menus.md 12).
//
// EE RAM block GFX (0xf2000..0xf8000), in the PS2 kernel's first megabyte as the Advanced block
// (0xf0000..0xf2000): nothing of the game or the runtime lives there.
#include <game/enhance/graphics.h>
#include <game/enhance/graphics_presets.h>
#include <game/render/texture_mods.h>

#include <game/enhance/advanced.h>
#include <game/enhance/bug_fixes.h>
#include <game/enhance/controls.h>
#include <game/enhance/language.h>
#include <game/enhance/mods_menu.h>
#include <game/enhance/skins_menu.h>
#include <game/enhance/update_notice.h>
#include <game/enhance/voice_language.h>  // (pages_language)
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/render/mrp_lighting.h>
#include <game/render/mrp_lod.h>
#include <game/render/mrp_moby_renderer.h>
#include <game/render/mrp_particles.h>
#include <game/render/mrp_reflect.h>
#include <game/render/mrp_waves.h>
#include <game/render/mrp_rt.h>
#include <game/render/mrp_world_renderer.h>
#include <game/render/render_toggles.h>
#include <game/render/render_view.h>

#include <platform/gpu_select.h>
#include <platform/platform.h>
#include <runtime/vk/vk_backend.h>
#include <rac/safe_start/kept_file.h>
#if defined(RAC1_HAVE_D3D12)
#include <rac/vk/d3d12/d3d12_host.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <any>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace rac1 {

// (mrp_lighting.cpp's, declared here) Lighting: Original
extern int g_lighting_original;
extern int g_fur;  // (fur.h)
namespace fur {
bool available();  // (fur.h)
}

namespace {
constexpr uint32_t GFX = 0x000f2000u;
constexpr uint32_t VALUES = GFX;              // the settings' real values, one byte each (by Setting)
constexpr uint32_t STEPS = GFX + 0x20;        // the Graphics page's shown rows' step bytes (the settings widget writes them)
constexpr uint32_t DSTEPS = GFX + 0x30;       // the Display page's
constexpr uint32_t PIXEL_NAME = GFX + 0x40;   // the Per-Pixel Lighting row's name and help (made at each lookup, as STRINGS': those are full)
constexpr uint32_t PIXEL_HELP = GFX + 0x80;   // (..0xf0)
constexpr uint32_t POP_ENTRIES = GFX + 0x100;  // the popup's list entries (0xc each)
constexpr uint32_t POP_HELP = GFX + 0x140;    // its help label's texts
constexpr uint32_t POP_PICTURES = GFX + 0x160;  // its picture's images (sector, count)
constexpr uint32_t NG_ENTRY = GFX + 0x1a0;    // the game's own New Game entry, kept (..0x1b8)
constexpr uint32_t SPEED_NAME = GFX + 0x1c0;  // the Game Speed row's name (0x40), as FOCUS_NAME
constexpr uint32_t PAGE = GFX + 0x200;        // the Graphics page (a copy of Camera's)
constexpr uint32_t TITLE = GFX + 0x290;       // its title (a copy of Camera's label)
constexpr uint32_t ROWS_WIDGET = GFX + 0x2e0;  // its settings widget (a copy of Camera's)
constexpr uint32_t HELP_WIDGET = GFX + 0x330;  // its help label (a copy of Options')
constexpr uint32_t SPEED_HELP = GFX + 0x390;  // the Game Speed row's help (STRING_SIZE)
constexpr uint32_t ROWS = GFX + 0x400;        // the settings widget's shown rows (0x18 bytes, ended by text 0)
constexpr uint32_t ROW_HELP = GFX + 0x540;    // the help label's texts, one per shown row (after the rows: VISIBLE x 0x18 and the end)
constexpr uint32_t FOCUS_NAME = GFX + 0x580;  // the Pause on Focus Loss row's name (0x40; the texts' own place is full)
constexpr uint32_t FXAA_NAME = GFX + 0x5c0;   // the Anti-Aliasing row's name (0x40), as FOCUS_NAME
constexpr uint32_t POP_PAGE = GFX + 0x600;    // the popup's page (a copy of Options')
constexpr uint32_t POP_TITLE = GFX + 0x690;
constexpr uint32_t POP_LIST = GFX + 0x6e0;
constexpr uint32_t POP_LABEL = GFX + 0x730;
constexpr uint32_t POP_PICTURE = GFX + 0x780;
constexpr uint32_t MAIN_ENTRIES = GFX + 0x800;  // the main menu's Options entries, ours added (..0x8b4: five of the game's at most, nine of ours, the end)
constexpr uint32_t WATER_NAME = GFX + 0x8c0;  // the Reactive Water row's name (0x40; the texts' own place is full)
constexpr uint32_t DPAGE = GFX + 0x900;       // the Display page (a copy of Camera's), as the Graphics page's above
constexpr uint32_t DTITLE = GFX + 0x990;
constexpr uint32_t DROWS_WIDGET = GFX + 0x9e0;
constexpr uint32_t DHELP_WIDGET = GFX + 0xa30;
constexpr uint32_t WATER_HELP = GFX + 0xa80;  // the Reactive Water row's help (STRING_SIZE)
constexpr uint32_t FXAA_HELP = GFX + 0xa80;   // the Anti-Aliasing row's help (STRING_SIZE)
constexpr uint32_t DROWS = GFX + 0xb00;
constexpr uint32_t DROW_HELP = GFX + 0xc40;
constexpr uint32_t FOCUS_HELP = GFX + 0xc80;  // (and its help: STRING_SIZE)
constexpr uint32_t POP2_PAGE = GFX + 0xd00;   // the New Game's second window, the graphics preset (a copy of the popup's page)
constexpr uint32_t POP2_TITLE = GFX + 0xd90;
constexpr uint32_t POP2_LIST = GFX + 0xde0;
constexpr uint32_t POP2_LABEL = GFX + 0xe30;
constexpr uint32_t POP2_PICTURE = GFX + 0xe80;
// (the picture widget keeps state past the 0x50 bytes copied: up to +0x80 - entries right after it were overwritten)
constexpr uint32_t POP2_ENTRIES = GFX + 0xf00;  // its list entries (5 and the end, 0xc each)
constexpr uint32_t POP2_HELP = GFX + 0xf50;     // its help label's texts
constexpr uint32_t POP2_PICTURES = GFX + 0xf70;  // its picture's images (..0xf98)
constexpr uint32_t FUR_NAME = GFX + 0xfa0;      // the Ratchet's Fur row's name (0x60; the texts' own place is full)
constexpr uint32_t STRINGS = GFX + 0x1000;    // the texts, made at each lookup (0xa0 each; the Controls page from 0xf6000)
constexpr uint32_t STRING_SIZE = 0x70;  // (0xa0 until the Water, Foliage and Grass rows, 0x80 until the restart popup took the block's end: the longest text is under 0x70, texts_fit)
constexpr int VISIBLE = 10;  // the rows the box shows at once
// The restart popup (Restart now / Later: asked when the GPU or Renderer row changes), the last block of GFX: a copy of Options'
// page like New Game's windows (window_build), its texts' ids 0x7ee0.. (free ones between the value texts' and the Advanced page's)
constexpr uint32_t RP = GFX + 0x3a00;
constexpr uint32_t RPAGE = RP;
constexpr uint32_t RLIST = RP + 0xe0;
constexpr uint32_t R_ENTRIES = RP + 0x200;   // (2 entries and the end)
constexpr uint32_t R_HELP = RP + 0x240;
constexpr uint32_t R_PICTURES = RP + 0x260;
constexpr uint32_t FUR_HELP = RP + 0x288;    // (the Ratchet's Fur row's help: STRING_SIZE, as FUR_NAME)
constexpr uint32_t R_STRINGS = RP + 0x300;   // (the texts, made at each lookup: R_OFFSETS)
constexpr int32_t RT_FIRST = 0x7ee0;
enum : int32_t { RT_TITLE, RT_NOW, RT_LATER, RT_HELP_NOW, RT_HELP_LATER, RT_COUNT };
constexpr uint32_t R_OFFSETS[RT_COUNT + 1] = {0, 0x40, 0x80, 0xc0, 0x1c0, 0x2c0};  // (the strings' places: 0x40 each, the helps 0x100)
static_assert(R_OFFSETS[RT_COUNT] <= 0x300, "the restart popup's texts end where its block does");

// The game's data the pages are made from (Veldin's addresses, relocated: also in the boot module)
constexpr OvConst<0x001b4950u> OPTIONS_PAGE{};
constexpr OvConst<0x001b4a30u> OPTIONS_PICTURE{};
constexpr OvConst<0x001b4af8u> OPTIONS_LIST{};
constexpr OvConst<0x001b4b68u> OPTIONS_HELP{};
constexpr OvConst<0x001b5a60u> CAMERA_PAGE{};
constexpr OvConst<0x001b5ae8u> CAMERA_TITLE{};
constexpr OvConst<0x001b5ba0u> CAMERA_SETTINGS{};
constexpr OvConst<0x001b6678u> TALL_PAGE{};  // a page (state 0x1a) whose slot 3 box is tall enough for our rows
// The main menu (its pages are in every build; the boot module's, 0x1d45c8.., are the ones run: relocated)
constexpr OvConst<0x001b8798u> ROOT_NEW_GAME{};  // the root page's New Game button (a one-entry list)
constexpr OvConst<0x001b86c8u> ROOT_PAGE{};
// The main menu's game about to start (game_start_ask): the slot page it was asked on, what (0 a new game, 1 one without a
// save, 2 a save loaded), whether the lobby follows, the last choice made
struct Start {
    uint32_t page = 0;
    int32_t what = -1;
    bool players = false, go = false;
} g_start;
constexpr int32_t TEXT_NEW_GAME = 0x4f2a;        // the game's "New Game"

// Our menu pictures (advanced.cpp makes them: sectors past the end of the disc)
constexpr uint32_t PICTURE_SECTOR = 0xadf00000u;
enum : uint32_t { PIC_GFX = 1, PIC_ORIGINAL = 2, PIC_MODERN = 3 };  // (advanced.cpp's PIC_ ids)

constexpr int LIGHTING_ORIGINAL = 3;  // the Lighting row's Original: the modern lighting's sun off (mrp_lighting.cpp g_lighting_original)
constexpr float SHADOW_DISTS[] = {40.0f, 80.0f, 140.0f, 0.0f};  // Low, Medium, High, Maximum (0: as far as the cascades reach)
constexpr int SHADOW_STRS[] = {50, 60, 70, 80, 90, 100};  // the sun's shadows' strength, percent of the key light they hide
constexpr int SHADOW_STR_DEFAULT = 2;
constexpr int AO_STRS[] = {25, 50, 75, 100, 125};  // the ambient occlusion's intensity, percent of each mode's own strength
constexpr int AO_STR_DEFAULT = 2;
constexpr int SCALES[] = {50, 75, 100, 125, 150, 175, 200};
constexpr int SPEEDS[] = {120, 110, 100, 90, 80, 70, 60, 50};  // (Game Speed, percent: R&C 2's values, and two faster)
constexpr int SPEED_DEFAULT = 2;
constexpr int FOVS[] = {75, 80, 85, 90, 95, 100, 105, 110, 115, 120, 130, 140, 150};
constexpr int LODS[] = {0, 25, 50, 75, 100};  // Original, Low, Medium, High, Maximum: the LOD slider (mrp_lod.h)
constexpr int CAPS[] = {30, 60, 120, 144, 165, 240, 360, 480, 0};  // (0: the monitor's own rate)
// the HUD's widths (render_view.h g_hud_aspect): 4:3 (0, the original), 16:9, 21:9 (64:27, an ultrawide 2560 x 1080's), 32:9, the
// view's whole width (Fit Screen: any value wider than a view)
constexpr float HUD_ASPECTS[] = {0.0f, 16.0f / 9.0f, 64.0f / 27.0f, 32.0f / 9.0f, 1.0e6f};
struct Size { int w, h; };
// (from the original's own 640 x 480, for a CRT or a small screen: 4:3 and 16:9 sizes)
constexpr Size SIZES[] = {{640, 480}, {854, 480}, {800, 600}, {1024, 576}, {960, 720}, {1024, 768}, {1280, 720}, {1280, 960},
                          {1366, 768}, {1600, 900}, {1600, 1200}, {1920, 1080}, {2560, 1080}, {2560, 1440}, {3440, 1440}, {3840, 2160}};
constexpr uint32_t SIZE_COUNT = sizeof(SIZES) / sizeof(Size);


// The texts. Ids from TEXT_FIRST (after the Advanced page's 0x7f00..); per language (0x15ed88: 0
// English, 2 French, 3 German, 4 Spanish, 5 Italian)
constexpr int32_t TEXT_FIRST = 0x7f40;
enum : int32_t {
    T_GRAPHICS, T_OPTIONS_HELP, T_DISPLAY_PAGE, H_DISPLAY_PAGE,
    T_DISPLAY, T_MONITOR, T_WINDOW_SIZE, T_SCALE, T_ASPECT, T_FIT, T_LOD, T_FOV, T_VSYNC, T_CAP, T_LIGHTING, T_DYN_SHADOWS, T_SEC_LIGHTS, T_SHADOW_DIST, T_AO, T_MIPS, T_SHADOW_STR, T_SUN_RAYS, T_AO_STR, T_HUD, T_RENDERER, T_SURFACE, T_PARTICLES, T_GRASS, T_WREFL, T_PRESET,
    H_DISPLAY, H_MONITOR, H_WINDOW_SIZE, H_SCALE, H_ASPECT, H_FIT, H_LOD, H_FOV, H_VSYNC, H_CAP, H_LIGHTING, H_DYN_SHADOWS, H_SEC_LIGHTS, H_SHADOW_DIST, H_AO, H_MIPS, H_SHADOW_STR, H_SUN_RAYS, H_AO_STR, H_HUD, H_RENDERER, H_SURFACE, H_PARTICLES, H_GRASS, H_WREFL, H_GFX, H_PRESET,
    T_WINDOW, T_FULLSCREEN, T_43, T_169, T_FILL, T_BARS, T_STRETCH, T_219, T_329, T_HUD_FIT,
    T_ORIGINAL, T_LOW, T_MEDIUM, T_HIGH, T_MAXIMUM, T_OFF, T_ON, T_CAP_MONITOR, T_SEC_GAME, T_SEC_ALL, T_FULL, T_ENHANCED, T_CUSTOM,
    T_MODE_ORIGINAL, T_MODE_MODERN, H_MODE_ORIGINAL, H_MODE_MODERN,
    T_NG_CURRENT, T_NG_ORIGINAL, T_NG_LOW, T_NG_MEDIUM, T_NG_HIGH, H_NG_CURRENT, H_NG_ORIGINAL, H_NG_LOW, H_NG_MEDIUM, H_NG_HIGH,
    T_GPU, H_GPU,
    T_COUNT
};
// The rows' value texts (made from the values at each lookup): VALUE_FIRST + page * VISIBLE + slot (0x7e80..: free ids between
// the Updates page's 0x7e10.. and the Advanced page's 0x7f00..)
constexpr int32_t VALUE_FIRST = 0x7e80;
constexpr const char* TEXTS[5][T_COUNT] = {
    {"Graphics", "The original picture, or our lighting, water and effects", "Display", "Window, picture shape, detail and view of the PC version",
     "Display Mode", "Monitor", "Window Size", "Render Resolution", "Aspect Ratio", "Fit to Screen", "Level of Detail", "Field of View", "V-Sync", "Frame Rate Cap", "Lighting", "Dynamic Shadows", "Secondary Lights", "Shadow Distance", "Ambient Occlusion", "Texture Detail", "Shadow Strength", "Sun Rays", "AO Intensity", "HUD", "Renderer", "Surface Detail", "Ambient Particles", "Grass", "Water Reflections", "Preset",
     "In a window or on the whole screen.", "Which screen the window is put on.", "The window's size (in window mode).", "The 3D's resolution, times the screen's. The HUD stays sharp.",
     "4:3 as the original, 16:9, or the view widened to fill the screen.", "When the picture's shape is not the screen's: black bars, or stretched.",
     "How far objects keep their detail and stay drawn.", "x1.00 is the original's view.", "Waits for the screen's refresh: no tearing.",
     "Above 60: smoother motion, the game still runs at 60. Split screen and Game Speed: always 60.",
     "Real sun shadows: the shadow maps' size. Original: the PS2's light, the effects kept.",
     "Shadows of explosions, weapons and lamps. Full: objects shade the lamps' light too. Costs more.",
     "Explosions' and weapons' light; All: lamps too.",
     "How far characters and objects cast shadows.",
     "Soft darkening where surfaces meet. Costs more.",
     "Full: every texture level, smooth. Original (PS2): the GS's own mip choice.",
     "How dark the sun's shadows are. Lower: the shade lit by the sky.",
     "Shafts of sunlight through openings. Higher: finer, costs more.",
     "How dark the ambient occlusion is. Characters get less of it.",
     "How wide the HUD spreads in a widened view. 4:3: as the original.",
     "The graphics API, from the next start. If Vulkan cannot start: OpenGL, and why.",
     "Shiny metal, wet ground, water and lava with the new lighting. High: reflections.",
     "Dust, embers, fireflies, rain and snow of our own. Not in the PS2 game.",
     "Blades of grass on the marked ground near the camera. Costs more.",
     "What the water mirrors. Low: sky, shores. Medium: everything. RT: ray traced (High: Ratchet too).",
     "Original: the PS2's picture. Enhanced: our lighting, water and effects below.",
     "Sets every row below at once. Changing one of them shows Custom.",
     "Window", "Fullscreen", "4:3 Original", "16:9", "Fill Screen", "Black Bars", "Stretch", "21:9", "32:9", "Fit Screen",
     "Original", "Low", "Medium", "High", "Maximum", "Off", "On", "Monitor's", "Game's", "All", "Full", "Enhanced", "Custom",
     "Original", "Modern",
     "As on the PS2: the original controls, cutscenes and Vendor. Changed in the pause menu.",
     "Quick select pause, modern aiming, RAC 3 movement, Buy All Ammo, cutscenes skipped.",
     "Current", "Original", "Low", "Medium", "High",
     "The Graphics page as it is now (Options > Graphics).",
     "The PS2's picture: Graphics Original.",
     "Our lighting and effects at the preset Low: the lightest.",
     "Our lighting and effects at the preset Medium.",
     "Our lighting and effects at the preset High: the heaviest.",
     "GPU", "From the next start. Automatic: the best card."},
    {"Grafik", "Das Originalbild oder unsere Beleuchtung, Wasser und Effekte", "Anzeige", "Fenster, Bildformat, Details und Sicht der PC-Version",
     "Anzeigemodus", "Bildschirm", "Fenstergr\x9fsse", "Renderaufl\x9fsung", "Seitenverh\x87ltnis", "Bildanpassung", "Detailstufe", "Sichtfeld", "V-Sync", "Bildratenlimit", "Beleuchtung", "Dynamische Schatten", "Zusatzlichter", "Schattendistanz", "Umgebungsverdeckung", "Texturdetail", "Schattenst\x87rke", "Sonnenstrahlen", "Verdeckungsst\x87rke", "HUD", "Renderer", "Oberfl\x87" "chendetail", "Umgebungspartikel", "Gras", "Wasserspiegelung", "Voreinstellung",
     "Im Fenster oder im Vollbild.", "Auf welchem Bildschirm das Fenster liegt.", "Die Gr\x9fsse des Fensters (im Fenstermodus).", "Die Aufl\x9fsung der 3D-Grafik, mal die des Bildschirms. Das HUD bleibt scharf.",
     "4:3 wie im Original, 16:9 oder auf den Bildschirm erweitert.", "Wenn das Bildformat nicht passt: schwarze Balken oder gestreckt.",
     "Wie weit Objekte ihre Details behalten und gezeichnet werden.", "x1.00 ist die Sicht des Originals.", "Wartet auf den Bildaufbau: kein Tearing.",
     "Mehr als 60: fl\xa7ssigere Bewegungen, das Spiel l\x87uft mit 60. Geteilter Bildschirm, Spieltempo: 60.",
     "Echte Sonnenschatten: Gr\x9fsse der Schattenkarten. Original: Licht der PS2, mit Effekten.",
     "Schatten von Explosionen, Waffen, Lampen. Voll: auch Objekte im Lampenlicht. Aufwendiger.",
     "Licht von Explosionen und Waffen; Alle: auch Lampen.",
     "Wie weit Figuren und Objekte Schatten werfen.",
     "Weiche Abdunklung, wo Fl\x87" "chen sich treffen. Aufwendiger.",
     "Voll: alle Texturstufen, weich. Original (PS2): die Mip-Wahl der GS.",
     "Wie dunkel die Sonnenschatten sind. Weniger: vom Himmel erhellt.",
     "Lichtstrahlen der Sonne durch \x9b" "ffnungen. H\x9fher: feiner, aufwendiger.",
     "Wie dunkel die Umgebungsverdeckung ist. Figuren bekommen weniger.",
     "Wie breit das HUD in einer erweiterten Sicht ist. 4:3: wie im Original.",
     "Die Grafik-API, ab dem n\x87" "chsten Start. Startet Vulkan nicht: OpenGL, mit Grund.",
     "Gl\x87nzendes Metall, nasser Boden, Wasser und Lava mit der neuen Beleuchtung. Hoch: Spiegelungen.",
     "Eigener Staub, Glut, Gl\xa7hw\xa7rmchen, Regen und Schnee. Nicht im PS2-Spiel.",
     "Grashalme auf dem markierten Boden nahe der Kamera. Aufwendiger.",
     "Was das Wasser spiegelt. Niedrig: Himmel, Ufer. Mittel: alles. RT: Raytracing (Hoch: mit Figuren).",
     "Original: das Bild der PS2. Verbessert: unsere Beleuchtung, Wasser und Effekte.",
     "Setzt alle Zeilen darunter auf einmal. Eine \x83nderung zeigt Eigene.",
     "Fenster", "Vollbild", "4:3 Original", "16:9", "F\xa7llen", "Balken", "Strecken", "21:9", "32:9", "Ganze Breite",
     "Original", "Niedrig", "Mittel", "Hoch", "Maximum", "Aus", "An", "Bildschirm", "Des Spiels", "Alle", "Voll", "Verbessert", "Eigene",
     "Original", "Modern",
     "Wie auf der PS2: Original-Steuerung, -Szenen und -Handler. Im Pausemen\xa7 \x87nderbar.",
     "Schnellwahl-Pause, modernes Zielen, RAC-3-Bewegung, alle Munition, Szenen \xa7" "bersprungen.",
     "Aktuell", "Original", "Niedrig", "Mittel", "Hoch",
     "Die Grafik-Seite, wie sie jetzt ist (Optionen > Grafik).",
     "Das Bild der PS2: Grafik Original.",
     "Unsere Beleuchtung und Effekte, Voreinstellung Niedrig: die leichteste.",
     "Unsere Beleuchtung und Effekte, Voreinstellung Mittel.",
     "Unsere Beleuchtung und Effekte, Voreinstellung Hoch: die aufwendigste.",
     "GPU", "Ab dem n\x87" "chsten Start. Automatisch: die beste Karte."},
    {"Gr\x84" "ficos", "La imagen original, o nuestra iluminaci\x9cn, agua y efectos", "Pantalla", "Ventana, formato, detalle y vista de la versi\x9cn PC",
     "Modo de pantalla", "Monitor", "Tamano de ventana", "Resoluci\x9cn 3D", "Relaci\x9cn de aspecto", "Ajuste", "Nivel de detalle", "Campo de visi\x9cn", "V-Sync", "L\x94mite de FPS", "Iluminaci\x9cn", "Sombras din\x84micas", "Luces secundarias", "Distancia de sombras", "Oclusi\x9cn ambiental", "Detalle de texturas", "Intensidad de sombras", "Rayos de sol", "Intensidad de oclusi\x9cn", "HUD", "Renderizador", "Detalle de superficies", "Part\x94" "culas ambientales", "Hierba", "Reflejos del agua", "Preajuste",
     "En una ventana o a pantalla completa.", "En qu\x8c pantalla se abre la ventana.", "El tamano de la ventana (en modo ventana).", "La resoluci\x9cn del 3D, por la de la pantalla. El HUD sigue n\x94tido.",
     "4:3 como el original, 16:9 o la vista ampliada a la pantalla.", "Si el formato no es el de la pantalla: bandas negras o estirado.",
     "Hasta donde los objetos conservan su detalle y se dibujan.", "x1.00 es la vista del original.", "Espera al refresco de la pantalla: sin cortes.",
     "M\x84s de 60: movimiento m\x84s fluido, el juego sigue a 60. Pantalla dividida y Velocidad: siempre 60.",
     "Sombras reales del sol: tamano de los mapas. Original: la luz de PS2, con los efectos.",
     "Sombras de explosiones, armas y l\x84mparas. Completo: tambi\x8cn los objetos ante las l\x84mparas. M\x84s pesado.",
     "Luz de explosiones y armas; Todas: tambi\x8cn l\x84mparas.",
     "Hasta donde personajes y objetos dan sombra.",
     "Sombreado suave donde las superficies se juntan. M\x84s pesado.",
     "Completo: todos los niveles, suave. Original (PS2): el mip de la GS.",
     "Lo oscuras que son las sombras del sol. Menos: luz del cielo.",
     "Haces de sol a trav\x8cs de las aberturas. M\x84s alto: m\x84s fino, m\x84s pesado.",
     "Lo oscura que es la oclusi\x9cn ambiental. Los personajes, menos.",
     "Lo ancho que se extiende el HUD en una vista ampliada. 4:3: como el original.",
     "La API gr\x84" "fica, desde el siguiente inicio. Si Vulkan no arranca: OpenGL, y por qu\x8c.",
     "Metal brillante, suelo mojado, agua y lava con la nueva iluminaci\x9cn. Alto: reflejos.",
     "Polvo, brasas, luci\x8crnagas, lluvia y nieve propios. No en el juego de PS2.",
     "Briznas de hierba en el suelo marcado cerca de la c\x84mara. M\x84s pesado.",
     "Lo que refleja el agua. Bajo: cielo, orillas. Medio: todo. RT: trazado de rayos (Alto: personajes).",
     "Original: la imagen de PS2. Mejorado: nuestra iluminaci\x9cn, agua y efectos.",
     "Ajusta todas las filas de abajo a la vez. Cambiar una muestra Personal.",
     "Ventana", "Completa", "4:3 Original", "16:9", "Llenar", "Bandas", "Estirar", "21:9", "32:9", "Todo el ancho",
     "Original", "Bajo", "Medio", "Alto", "M\x84ximo", "No", "S\x94", "Del monitor", "Del juego", "Todas", "Completo", "Mejorado", "Personal",
     "Original", "Moderno",
     "Como en PS2: controles, escenas y Vendedor originales. Cambia en el men\xa4 de pausa.",
     "Pausa en selecci\x9cn, apuntado moderno, movimiento RAC 3, toda la munici\x9cn, saltar escenas.",
     "Actual", "Original", "Bajo", "Medio", "Alto",
     "La p\x84gina Gr\x84" "ficos tal como est\x84 ahora (Opciones > Gr\x84" "ficos).",
     "La imagen de PS2: Gr\x84" "ficos Original.",
     "Nuestra iluminaci\x9cn y efectos, preajuste Bajo: el m\x84s ligero.",
     "Nuestra iluminaci\x9cn y efectos, preajuste Medio.",
     "Nuestra iluminaci\x9cn y efectos, preajuste Alto: el m\x84s pesado.",
     "GPU", "Desde el siguiente inicio. Autom\x84tico: la mejor tarjeta."},
    {"Grafica", "L'immagine originale, o la nostra illuminazione, acqua ed effetti", "Schermo", "Finestra, formato, dettaglio e visuale della versione PC",
     "Modalit\x85 schermo", "Monitor", "Finestra", "Risoluzione 3D", "Formato", "Adattamento", "Livello di dettaglio", "Campo visivo", "V-Sync", "Limite FPS", "Illuminazione", "Ombre dinamiche", "Luci secondarie", "Distanza ombre", "Occlusione ambientale", "Dettaglio texture", "Intensit\x85 ombre", "Raggi di sole", "Intensit\x85 occlusione", "HUD", "Renderer", "Dettaglio superfici", "Particelle ambientali", "Erba", "Riflessi dell'acqua", "Preset",
     "In una finestra o a schermo intero.", "Su quale schermo va la finestra.", "La dimensione della finestra (in modalit\x85 finestra).", "La risoluzione del 3D, per quella dello schermo. L'HUD resta nitido.",
     "4:3 come l'originale, 16:9 o la visuale allargata allo schermo.", "Se il formato non \x8d quello dello schermo: bande nere o stirato.",
     "Fin dove gli oggetti tengono il dettaglio e restano disegnati.", "x1.00 \x8d la visuale dell'originale.", "Attende il refresh dello schermo: niente tearing.",
     "Oltre 60: movimenti pi\xa5 fluidi, il gioco resta a 60. Schermo diviso, Velocit\x85 di gioco: sempre 60.",
     "Ombre reali del sole: dimensione delle mappe. Originale: la luce PS2, effetti inclusi.",
     "Ombre di esplosioni, armi e lampade. Pieno: anche gli oggetti davanti alle lampade. Pi\xa5 pesante.",
     "Luce di esplosioni e armi; Tutte: anche le lampade.",
     "Fin dove personaggi e oggetti fanno ombra.",
     "Ombreggiatura morbida dove le superfici si toccano. Pi\xa5 pesante.",
     "Pieno: tutti i livelli, morbido. Originale (PS2): il mip della GS.",
     "Quanto sono scure le ombre del sole. Meno: luce del cielo.",
     "Fasci di luce del sole dalle aperture. Pi\xa5 alto: pi\xa5 fine, pi\xa5 pesante.",
     "Quanto \x8d scura l'occlusione ambientale. I personaggi ne hanno meno.",
     "Quanto si allarga l'HUD in una visuale allargata. 4:3: come l'originale.",
     "L'API grafica, dal prossimo avvio. Se Vulkan non parte: OpenGL, e il perch\x8c.",
     "Metallo lucido, terreno bagnato, acqua e lava con la nuova illuminazione. Alto: riflessi.",
     "Polvere, braci, lucciole, pioggia e neve nostre. Non nel gioco PS2.",
     "Fili d'erba sul terreno marcato vicino alla camera. Pi\xa5 pesante.",
     "Cosa riflette l'acqua. Basso: cielo, rive. Medio: tutto. RT: ray tracing (Alto: anche Ratchet).",
     "Originale: l'immagine della PS2. Migliorata: la nostra illuminazione, acqua, effetti.",
     "Imposta tutte le righe sotto in una volta. Cambiarne una mostra Personale.",
     "Finestra", "Intero", "4:3 Originale", "16:9", "Riempi", "Bande nere", "Stira", "21:9", "32:9", "Tutta la larghezza",
     "Originale", "Basso", "Medio", "Alto", "Massimo", "No", "S\x95", "Del monitor", "Del gioco", "Tutte", "Pieno", "Migliorata", "Personale",
     "Originale", "Moderno",
     "Come su PS2: controlli, filmati e Venditore originali. Si cambia nel menu di pausa.",
     "Pausa nella scelta rapida, mira moderna, movimento RAC 3, tutte le munizioni, salta filmati.",
     "Attuale", "Originale", "Basso", "Medio", "Alto",
     "La pagina Grafica com'\x8d ora (Opzioni > Grafica).",
     "L'immagine della PS2: Grafica Originale.",
     "La nostra illuminazione ed effetti, preset Basso: il pi\xa5 leggero.",
     "La nostra illuminazione ed effetti, preset Medio.",
     "La nostra illuminazione ed effetti, preset Alto: il pi\xa5 pesante.",
     "GPU", "Dal prossimo avvio. Automatica: la scheda migliore."},
    {"Graphismes", "Image originale ou effets de la version PC.", "Affichage", "Fen\x8etre, r\x8csolution et champ de vision.",
     "Mode d'affichage", "Moniteur", "Taille de fen\x8etre", "R\x8csolution 3D", "Format d'image", "Ajustement", "Niveau de d\x8ctail", "Champ de vision", "V-Sync", "Limite FPS", "\x88" "clairage", "Ombres dynamiques", "Lumi\x8dres secondaires", "Distance des ombres", "Occlusion ambiante", "D\x8ctail des textures", "Intensit\x8c des ombres", "Rayons du soleil", "Intensit\x8c occlusion", "HUD", "Moteur de rendu", "D\x8ctail des surfaces", "Particules ambiantes", "Herbe", "Reflets sur l'eau", "Pr\x8cr\x8cglage",
     "Joue dans une fen\x8etre ou en plein \x8c" "cran.",
     "Choisis le moniteur du jeu.",
     "Ajuste les dimensions de la fen\x8etre.",
     "R\x8csolution du monde en 3D. Le HUD reste net.",
     "Format original, \x8c" "cran large ou toute la largeur de ton \x8c" "cran.",
     "Ajoute des bandes noires ou \x8ctire l'image pour remplir l'\x8c" "cran.",
     "D\x8ctermine \x85 quelle distance les objets restent d\x8ctaill\x8cs et visibles.",
     "La valeur x1.00 correspond au jeu original.",
     "Synchronise l'affichage avec le moniteur pour \x8cviter les d\x8c" "chirures.",
     "Plus de 60 : mouvements plus fluides, le jeu reste \x85 60. \x88" "cran partag\x8c, Vitesse du jeu : toujours 60.",
     "Choisis la qualit\x8c des ombres du soleil ou l'\x8c" "clairage original.",
     "Ajoute les ombres des armes, des explosions et des lampes. Complet : les objets aussi devant les lampes.",
     "Les armes et les explosions \x8c" "clairent le d\x8c" "cor. Toutes ajoute les lampes.",
     "Distance \x85 laquelle les personnages et les objets projettent une ombre.",
     "Assombrit les surfaces proches de facon progressive.",
     "Complet utilise tous les niveaux de d\x8ctail. Original reprend le choix de la PS2.",
     "R\x8dgle l'intensit\x8c des ombres du soleil.",
     "R\x8dgle la qualit\x8c des rayons de soleil.",
     "R\x8dgle l'intensit\x8c de l'occlusion ambiante.",
     "D\x8ctermine la largeur du HUD sur \x8c" "cran large.",
     "Choisis le moteur de rendu au prochain d\x8cmarrage.",
     "Ajoute les reflets des surfaces m\x8ctalliques, de l'eau et du sol mouill\x8c.",
     "Ajoute de la poussi\x8dre et des particules dans l'air.",
     "Affiche des brins d'herbe \x85 proximit\x8c.",
     "Choisis les \x8cl\x8cments visibles dans les reflets de l'eau.",
     "Affiche l'image originale ou active les effets de la version PC.",
     "Applique un ensemble de r\x8cglages. Une modification active le profil personnalis\x8c.",
     "Fen\x8etre", "Plein \x8c" "cran", "4:3 Original", "16:9", "Remplir", "Bandes noires", "\x88tirer", "21:9", "32:9", "Tout l'\x8c" "cran",
     "Original", "Faible", "Moyen", "\x88lev\x8c", "Maximum", "Non", "Oui", "Du moniteur", "Jeu", "Toutes", "Complet", "Am\x8clior\x8c", "Personnel",
     "Original", "Moderne", "Commandes et sc\x8dnes originales de la PS2.", "Vis\x8c" "e moderne et pause pendant la s\x8clection rapide.",
     "Actuel", "Original", "Faible", "Moyen", "\x88lev\x8c",
     "Conserve les r\x8cglages actuels.", "Image originale de la PS2.", "Effets de qualit\x8c faible.", "Effets de qualit\x8c moyenne.", "Effets de qualit\x8c \x8clev\x8c" "e.",
     "GPU", "Choisis la carte graphique au prochain d\x8cmarrage."},
};

// Water Reflections' ray-traced values (value_text's words, not texts asked for by id - no id moved): Medium (RT), High (RT), per language
// as TEXTS ("(RT)" kept in every one)
#if !defined(__APPLE__)
// The Renderer row's help when the renderer running is not the row's choice (the value then reads "Vulkan (OpenGL)"): why,
// by RendererWhy (kNone: the row changed since the start)
constexpr const char* RENDERER_WHY[4][9] = {
    {"The renderer chosen runs from the next start.", "OpenGL now: this build has no Vulkan shaders. Run the setup again.",
     "OpenGL now: no Vulkan driver is installed.", "OpenGL now: the graphics driver has no Vulkan 1.3.", "OpenGL now: no GPU can show Vulkan's picture.",
     "OpenGL now: the GPU lacks features Vulkan needs (the log lists them).", "OpenGL now: Vulkan could not start (the log says why).",
     "OpenGL now: safe mode, for this start only.",
     "Chosen for this run by RAC1_RENDERER."},
    {"Die Wahl gilt ab dem n\x87" "chsten Start.", "Jetzt OpenGL: dieser Build hat keine Vulkan-Shader. Setup erneut ausf\xa7hren.",
     "Jetzt OpenGL: kein Vulkan-Treiber installiert.", "Jetzt OpenGL: der Grafiktreiber hat kein Vulkan 1.3.", "Jetzt OpenGL: keine GPU kann das Vulkan-Bild zeigen.",
     "Jetzt OpenGL: der GPU fehlen Funktionen f\xa7r Vulkan (siehe Log).", "Jetzt OpenGL: Vulkan konnte nicht starten (siehe Log).",
     "Jetzt OpenGL: abgesicherter Modus, nur f\xa7r diesen Start.",
     "F\xa7r diesen Lauf von RAC1_RENDERER gew\x87hlt."},
    {"Lo elegido se aplica al siguiente inicio.", "Ahora OpenGL: esta versi\x9cn no tiene shaders de Vulkan. Ejecuta el setup otra vez.",
     "Ahora OpenGL: no hay driver de Vulkan instalado.", "Ahora OpenGL: el driver gr\x84" "fico no tiene Vulkan 1.3.", "Ahora OpenGL: ninguna GPU puede mostrar la imagen de Vulkan.",
     "Ahora OpenGL: a la GPU le faltan funciones de Vulkan (ver el log).", "Ahora OpenGL: Vulkan no pudo arrancar (ver el log).",
     "Ahora OpenGL: modo seguro, solo en este inicio.",
     "Elegido para esta ejecuci\x9cn por RAC1_RENDERER."},
    {"La scelta vale dal prossimo avvio.", "Ora OpenGL: questa build non ha gli shader Vulkan. Rifai il setup.",
     "Ora OpenGL: nessun driver Vulkan installato.", "Ora OpenGL: il driver grafico non ha Vulkan 1.3.", "Ora OpenGL: nessuna GPU pu\x9d mostrare l'immagine Vulkan.",
     "Ora OpenGL: alla GPU mancano funzioni di Vulkan (vedi il log).", "Ora OpenGL: Vulkan non \x8d partito (vedi il log).",
     "Ora OpenGL: modalit\x85 sicura, solo per questo avvio.",
     "Scelto per questa esecuzione da RAC1_RENDERER."},
};
#endif
#if defined(RAC1_HAVE_D3D12)
// The Renderer row's third value, DirectX 12 (Windows; the engine's docs/d3d12.md), and its help when another renderer runs, per
// language as TEXTS: Vulkan runs (it could not start), OpenGL runs (neither could)
constexpr const char* D3D12_WHY[4][2] = {
    {"Vulkan now: DirectX 12 could not start (the log says why).", "OpenGL now: neither DirectX 12 nor Vulkan could start (the log says why)."},
    {"Jetzt Vulkan: DirectX 12 konnte nicht starten (siehe Log).", "Jetzt OpenGL: weder DirectX 12 noch Vulkan konnte starten (siehe Log)."},
    {"Ahora Vulkan: DirectX 12 no pudo arrancar (ver el log).", "Ahora OpenGL: ni DirectX 12 ni Vulkan pudieron arrancar (ver el log)."},
    {"Ora Vulkan: DirectX 12 non \x8d partito (vedi il log).", "Ora OpenGL: n\x8c DirectX 12 n\x8c Vulkan sono partiti (vedi il log)."},
};
#endif
// The Lighting row's Original (#138; not texts asked for by id - the ids end at the Controls page's): its help, and the help of the rows
// it greys (they need the modern lighting's sun), per language as TEXTS
constexpr const char* LIGHT_ORIGINAL_TEXTS[4][2] = {
    {"Original: the PS2's light and drop shadows, no sun. The effects below still work.",
     "Needs the modern sun: off with Lighting Original. Its value is kept."},
    {"Original: Licht und Schatten der PS2, keine Sonne. Die Effekte darunter bleiben.",
     "Braucht die moderne Sonne: aus mit Beleuchtung Original. Der Wert bleibt."},
    {"Original: la luz y las sombras de PS2, sin sol. Los efectos de abajo siguen.",
     "Necesita el sol moderno: no con Iluminaci\x9cn Original. Su valor se guarda."},
    {"Originale: luce e ombre della PS2, niente sole. Gli effetti sotto restano.",
     "Serve il sole moderno: spento con Illuminazione Originale. Il valore resta."},
};
// The GPU row's words (not texts asked for by id), per language as TEXTS: Automatic, the help when the row does nothing (the
// renderer's choice is OpenGL), the help when RAC1_GPU chose, the mark of a choice whose GPU is not there now ("RTX 4070 Ti (gone)"),
// "(in use)", the help when the restart could not be done, the note while the choice waits for a restart
constexpr const char* GPU_TEXTS[4][7] = {
    {"Automatic", "Works with Vulkan only: choose Renderer Vulkan first.", "Chosen for this run by RAC1_GPU.", "gone", "(in use)", "Restart the game to use it.", "Applies after a restart."},
    {"Automatisch", "Nur mit Vulkan: zuerst Renderer Vulkan w\x87hlen.", "F\xa7r diesen Lauf von RAC1_GPU gew\x87hlt.", "fehlt", "(im Einsatz)", "Starte das Spiel neu, um es zu nutzen.", "Gilt nach einem Neustart."},
    {"Autom\x84tico", "Solo con Vulkan: elige antes Renderizador Vulkan.", "Elegida para esta ejecuci\x9cn por RAC1_GPU.", "falta", "(en uso)", "Reinicia el juego para usarlo.", "Se aplica al reiniciar."},
    {"Automatica", "Solo con Vulkan: scegli prima Renderer Vulkan.", "Scelta per questa esecuzione da RAC1_GPU.", "assente", "(in uso)", "Riavvia il gioco per usarla.", "Vale dopo il riavvio."},
};
// The restart popup's texts (ids RT_FIRST..), per language as TEXTS: its title, Restart now, Later, the sentence for the GPU row and
// for the Renderer row, what is lost (in the pause menu) and what is not (the main menu), what Later does
constexpr const char* RESTART_TEXTS[4][8] = {
    {"Restart the game?", "Restart Now", "Later", "The game must restart to use this GPU.", "The game must restart to use this renderer.",
     "Progress since the last save is lost.", "Nothing is lost here.", "The change applies at the next start."},
    {"Spiel neu starten?", "Jetzt neu starten", "Sp\x87ter", "Das Spiel muss neu starten, um diese GPU zu nutzen.", "Das Spiel muss neu starten, um diesen Renderer zu nutzen.",
     "Fortschritt seit dem letzten Speichern geht verloren.", "Hier geht nichts verloren.", "Die \x83nderung gilt ab dem n\x87" "chsten Start."},
    {"Reiniciar el juego?", "Reiniciar ahora", "M\x84s tarde", "El juego debe reiniciarse para usar esta GPU.", "El juego debe reiniciarse para usar este renderizador.",
     "Se pierde el progreso desde el \xa4ltimo guardado.", "Aqu\x94 no se pierde nada.", "El cambio se aplica en el siguiente inicio."},
    {"Riavviare il gioco?", "Riavvia ora", "Dopo", "Il gioco deve riavviarsi per usare questa GPU.", "Il gioco deve riavviarsi per usare questo renderer.",
     "Si perdono i progressi dall'ultimo salvataggio.", "Qui non si perde nulla.", "La modifica vale dal prossimo avvio."},
};
constexpr const char* RT_WORDS[4][2] = {{"Medium (RT)", "High (RT)"}, {"Mittel (RT)", "Hoch (RT)"}, {"Medio (RT)", "Alto (RT)"}, {"Medio (RT)", "Alto (RT)"}};

// The page's rows: the setting, its name, its help, the preferences' key
struct Row {
    Setting s;
    int32_t name, help;
};
enum : int { P_DISPLAY, P_GRAPHICS, PAGE_COUNT };
// Two ids after the visible value strings. All 96 Graphics text ids are taken.
constexpr int32_t DETAIL_FIRST = VALUE_FIRST + PAGE_COUNT * VISIBLE;
constexpr int32_t T_DETAIL = DETAIL_FIRST - TEXT_FIRST, H_DETAIL = T_DETAIL + 1, T_GRID_MENUS = T_DETAIL + 2, H_GRID_MENUS = T_DETAIL + 3, T_FUR = T_DETAIL + 4, H_FUR = T_DETAIL + 5;
constexpr int32_t T_PIXEL = T_DETAIL + 6, H_PIXEL = T_DETAIL + 7;
constexpr int32_t T_FOCUS = T_DETAIL + 8, H_FOCUS = T_DETAIL + 9;
constexpr int32_t T_SPEED = T_DETAIL + 10, H_SPEED = T_DETAIL + 11;
constexpr int32_t T_WATER = T_DETAIL + 12, H_WATER = T_DETAIL + 13;
constexpr int32_t T_FXAA = T_DETAIL + 14, H_FXAA = T_DETAIL + 15;  // (12, 13: Reactive Water's, PR 274)
constexpr int32_t EXTRA_TEXTS = 3;  // (Detail layers' two and HD Menus' help in the page's strings; its name: GRID_NAME)
// (the HD Menus row's name: the restart popup's block's spare end, the page's strings being full)
constexpr uint32_t GRID_NAME = R_STRINGS + R_OFFSETS[RT_COUNT];
static_assert(R_OFFSETS[RT_COUNT] + 0x40 <= 0x300);
static_assert(DETAIL_FIRST + 16 <= RT_FIRST);
static_assert(FUR_NAME + 0x60 <= STRINGS && FUR_HELP + STRING_SIZE <= R_STRINGS);
static_assert(PIXEL_HELP + STRING_SIZE <= POP_ENTRIES);
static_assert(FXAA_NAME >= FOCUS_NAME + 0x40 && FXAA_NAME + 0x40 <= POP_PAGE);
static_assert(FXAA_HELP >= DHELP_WIDGET + 0x50 && FXAA_HELP + STRING_SIZE <= DROWS);
static_assert(SPEED_NAME >= NG_ENTRY + 0x18 && SPEED_NAME + 0x40 <= PAGE);
static_assert(SPEED_HELP >= HELP_WIDGET + 0x50 && SPEED_HELP + STRING_SIZE <= ROWS);
static_assert(ROW_HELP + (VISIBLE + 1) * 4 <= FOCUS_NAME && FOCUS_NAME + 0x40 <= POP_PAGE);
static_assert(DROW_HELP + (VISIBLE + 1) * 4 <= FOCUS_HELP && FOCUS_HELP + STRING_SIZE <= POP2_PAGE);
static_assert(WATER_NAME >= MAIN_ENTRIES + 15 * 0xc && WATER_NAME + 0x40 <= DPAGE && WATER_HELP >= DHELP_WIDGET + 0x50 && WATER_HELP + STRING_SIZE <= DROWS);
constexpr const char* DETAIL_TEXTS[][2] = {
    {"Detail layers", "Show locally generated texture details after restart."},
    {"Detail layers", "Show locally generated texture details after restart."},
    {"D\x8ctails textures", "Afficher les d\x8ctails locaux au prochain d\x8cmarrage."},
    {"Texturdetails", "Lokale Texturdetails nach dem Neustart anzeigen."},
    {"Detalles extra", "Ver detalles locales al reiniciar."},
    {"Dettagli extra", "Mostra i dettagli delle texture generati in locale al prossimo avvio."},
};
// The HD Menus row (the Options and Controls grids, options_ui.cpp: this machine's choice, on unless turned off; advanced.cpp
// reads it at each overlay load, so the pages change from the next level or restart)
// Label shared with RAC2 and RAC3, encoded in RAC1's font. Keep the existing preference on disk.
constexpr const char* GRID_TEXTS[][2] = {
    {"Grid Menu", "Options as a grid. Off shows them as a list. Restart to apply."},
    {"Grid Menu", "Options as a grid. Off shows them as a list. Restart to apply."},
    {"Menu en grille", "Les options en grille. Non les affiche en liste. Red\x8c" "marre le jeu pour appliquer."},
    {"Rastermen\xa7", "Optionen als Raster. Aus zeigt sie als Liste. Gilt nach dem Neustart."},
    {"Men\xa4 en cuadr\x94" "cula", "Opciones en cuadr\x94" "cula. No las muestra en lista. Se aplica al reiniciar."},
    {"Menu a griglia", "Opzioni a griglia. No le mostra come elenco. Riavvia il gioco per applicare."},
};
static_assert([] {
    for (auto& t : GRID_TEXTS)
        if (std::char_traits<char>::length(t[0]) >= 0x40 || std::char_traits<char>::length(t[1]) >= STRING_SIZE) return false;
    return true;
}(), "a Grid Menu text is longer than its string");
// The Ratchet's Fur row (game/render/fur.h), as GRID_TEXTS
constexpr const char* FUR_TEXTS[][2] = {
    {"Ratchet's Fur", "Short fur on Ratchet, seen close to the camera. Costs a little more."},
    {"Ratchet's Fur", "Short fur on Ratchet, seen close to the camera. Costs a little more."},
    {"Pelage de Ratchet", "Un pelage court sur Ratchet, visible de pr\x8d" "s. Un peu plus lourd."},
    {"Ratchets Fell", "Kurzes Fell auf Ratchet, aus der N\x87he zu sehen. Etwas aufwendiger."},
    {"Pelaje de Ratchet", "Pelo corto en Ratchet, visible de cerca. Algo m\x84s pesado."},
    {"Pelo di Ratchet", "Un pelo corto su Ratchet, visibile da vicino. Poco pi\xa5 pesante."},
};
static_assert([] {
    for (auto& t : FUR_TEXTS)
        if (std::char_traits<char>::length(t[0]) >= 0x60 || std::char_traits<char>::length(t[1]) >= STRING_SIZE) return false;
    return true;
}(), "a Ratchet's Fur text is longer than its string");
// The Per-Pixel Lighting row (mrp_lighting.h g_pixel_light)
constexpr const char* PIXEL_TEXTS[][2] = {
    {"Per-Pixel Lighting", "Light turns smoothly over models, without showing their triangles. Costs more."},
    {"Per-Pixel Lighting", "Light turns smoothly over models, without showing their triangles. Costs more."},
    {"Lumi\x8dre par pixel", "Une lumi\x8dre plus douce sur les mod\x8dles, sans montrer leurs triangles. Plus co\xa6teux."},
    {"Licht pro Pixel", "Weicheres Licht auf den Modellen, ohne sichtbare Dreiecke. Kostet mehr."},
    {"Luz por p\x94xel", "Luz m\x84s suave en los modelos, sin mostrar sus tri\x84ngulos. Cuesta m\x84s."},
    {"Luce per pixel", "Luce morbida sui modelli, senza mostrarne i triangoli. Costa di pi\xa5."},
};
static_assert([] {
    for (auto& t : PIXEL_TEXTS)
        if (std::char_traits<char>::length(t[0]) >= 0x40 || std::char_traits<char>::length(t[1]) >= STRING_SIZE) return false;
    return true;
}(), "a Per-Pixel Lighting text is longer than its string");
// The Pause on Focus Loss row (the engine's rac/ui/focus.h, held by the host's loop: orig_main.cpp). RAC3's names for it
constexpr const char* FOCUS_TEXTS[][2] = {
    {"Pause on Focus Loss", "The game waits while you use another window. Never while playing online."},
    {"Pause on Focus Loss", "The game waits while you use another window. Never while playing online."},
    {"Pause si inactif", "Le jeu attend pendant que tu utilises une autre appli. Jamais en ligne."},
    {"Pause ohne Fokus", "Das Spiel wartet, solange ein anderes Fenster aktiv ist. Nie im Online-Spiel."},
    {"Pausa sin foco", "El juego espera mientras usas otra ventana. Nunca al jugar en l\x94nea."},
    {"Pausa senza focus", "Il gioco aspetta mentre usi un'altra finestra. Mai quando giochi online."},
};
static_assert([] {
    for (auto& t : FOCUS_TEXTS)
        if (std::char_traits<char>::length(t[0]) >= 0x40 || std::char_traits<char>::length(t[1]) >= STRING_SIZE) return false;
    return true;
}(), "a Pause on Focus Loss text is longer than its string");
// The Game Speed row (fewer or more game frames a second in play, orig_main.cpp)
constexpr const char* SPEED_TEXTS[][2] = {
    {"Game Speed", "Slower or faster while you play, never the menus. Not while playing online."},
    {"Game Speed", "Slower or faster while you play, never the menus. Not while playing online."},
    {"Vitesse du jeu", "Plus lent ou plus rapide quand tu joues, pas les menus. Sans effet en ligne."},
    {"Spieltempo", "Das Spiel langsamer oder schneller, nicht die Men\xa7s. Nicht im Online-Spiel."},
    {"Velocidad", "El juego m\x84s lento o m\x84s r\x84pido, no los men\xa4s. Sin efecto al jugar en l\x94nea."},
    {"Velocit\x85 di gioco", "Pi\xa5 lento o pi\xa5 veloce mentre giochi, non i menu. Non vale quando giochi online."},
};
static_assert([] {
    for (auto& t : SPEED_TEXTS)
        if (std::char_traits<char>::length(t[0]) >= 0x40 || std::char_traits<char>::length(t[1]) >= STRING_SIZE) return false;
    return true;
}(), "a Game Speed text is longer than its string");
// The Reactive Water row (mrp_waves.h g_reactive_water)
constexpr const char* WATER_TEXTS[][2] = {
    {"Reactive Water", "Waves around what moves in the water, and what lies under bent by them. Needs Surface Detail."},
    {"Reactive Water", "Waves around what moves in the water, and what lies under bent by them. Needs Surface Detail."},
    {"Eau r\x8c" "active", "Des vagues autour de ce qui bouge dans l'eau. Demande D\x8ctail des surfaces."},
    {"Reaktives Wasser", "Wellen um alles, was sich im Wasser bewegt. Braucht Oberfl\x87" "chendetail."},
    {"Agua reactiva", "Olas alrededor de lo que se mueve en el agua. Necesita Detalle de superficies."},
    {"Acqua reattiva", "Onde attorno a quel che si muove nell'acqua. Richiede Dettaglio superfici."},
};
static_assert([] {
    for (auto& t : WATER_TEXTS)
        if (std::char_traits<char>::length(t[0]) >= 0x40 || std::char_traits<char>::length(t[1]) >= STRING_SIZE) return false;
    return true;
}(), "a Reactive Water text is longer than its string");
// The Anti-Aliasing row (render/mrp_fxaa.h)
constexpr const char* FXAA_TEXTS[][2] = {
    {"Anti-Aliasing", "FXAA smooths the jagged edges of the 3D world. The HUD and the text stay sharp."},
    {"Anti-Aliasing", "FXAA smooths the jagged edges of the 3D world. The HUD and the text stay sharp."},
    {"Anticr\x8cnelage", "Le FXAA adoucit les bords cr\x8cnel\x8cs du monde en 3D. Le HUD et le texte restent nets."},
    {"Kantengl\x87ttung", "FXAA gl\x87ttet die Treppchen an den Kanten der 3D-Welt. HUD und Text bleiben scharf."},
    {"Antialiasing", "El FXAA suaviza los bordes dentados del mundo en 3D. El HUD y el texto siguen n\x94tidos."},
    {"Antialiasing", "L'FXAA ammorbidisce i bordi seghettati del mondo in 3D. HUD e testi restano nitidi."},
};
static_assert([] {
    for (auto& t : FXAA_TEXTS)
        if (std::char_traits<char>::length(t[0]) >= 0x40 || std::char_traits<char>::length(t[1]) >= STRING_SIZE) return false;
    return true;
}(), "an Anti-Aliasing text is longer than its string");
// (its help where the renderer running does not draw it, fur::available)
constexpr const char* FUR_NOT_HERE[] = {
    "Not with this renderer yet: choose Vulkan or OpenGL in Display.",
    "Not with this renderer yet: choose Vulkan or OpenGL in Display.",
    "Pas encore avec ce moteur de rendu : choisis Vulkan ou OpenGL.",
    "Noch nicht mit diesem Renderer: Vulkan oder OpenGL w\x87hlen.",
    "A\xa4n no con este renderizador: elige Vulkan u OpenGL.",
    "Non ancora con questo renderer: scegli Vulkan o OpenGL in Schermo.",
};
static_assert([] {
    for (auto* t : FUR_NOT_HERE)
        if (std::char_traits<char>::length(t) >= STRING_SIZE) return false;
    return true;
}(), "a Ratchet's Fur text is longer than its string");
// The Display page (0): the renderer, the window, the picture, the view, the detail
#if defined(__WIIU__)
constexpr Row DISPLAY_ROWS[] = {
    {S_SCALE, T_SCALE, H_SCALE},
    {S_ASPECT, T_ASPECT, H_ASPECT},
    {S_FIT, T_FIT, H_FIT},
    {S_HUD, T_HUD, H_HUD},
    {S_FOV, T_FOV, H_FOV},
    {S_LOD, T_LOD, H_LOD},
    {S_MIPS, T_MIPS, H_MIPS},
    {S_GRID_MENUS, T_GRID_MENUS, H_GRID_MENUS},
    {S_GAME_SPEED, T_SPEED, H_SPEED},
};
// The Graphics page (1) on the Wii U: the switch alone (the enhancements are the PC renderers')
constexpr Row GRAPHICS_ROWS[] = {
    {S_GFX, T_GRAPHICS, H_GFX},
};
#else
constexpr Row DISPLAY_ROWS[] = {
    {S_RENDERER, T_RENDERER, H_RENDERER},    {S_GPU, T_GPU, H_GPU},
    {S_DISPLAY, T_DISPLAY, H_DISPLAY},       {S_MONITOR, T_MONITOR, H_MONITOR},                {S_WINDOW, T_WINDOW_SIZE, H_WINDOW_SIZE},          {S_VSYNC, T_VSYNC, H_VSYNC},
    {S_CAP, T_CAP, H_CAP},                   {S_SCALE, T_SCALE, H_SCALE}, {S_FXAA, T_FXAA, H_FXAA},                      {S_ASPECT, T_ASPECT, H_ASPECT},
    {S_FIT, T_FIT, H_FIT},                   {S_HUD, T_HUD, H_HUD},                             {S_FOV, T_FOV, H_FOV},                             {S_LOD, T_LOD, H_LOD},
    {S_MIPS, T_MIPS, H_MIPS}, {S_DETAIL_LAYERS, T_DETAIL, H_DETAIL}, {S_GRID_MENUS, T_GRID_MENUS, H_GRID_MENUS},
    {S_FOCUS_PAUSE, T_FOCUS, H_FOCUS}, {S_GAME_SPEED, T_SPEED, H_SPEED},
};
// The Graphics page (1): the switch, the preset, then the additions (the light, the surfaces, the particles). With Graphics:
// Original only the switch is shown
constexpr Row GRAPHICS_ROWS[] = {
    {S_GFX, T_GRAPHICS, H_GFX},              {S_PRESET, T_PRESET, H_PRESET},
    {S_LIGHTING, T_LIGHTING, H_LIGHTING},    {S_SHADOW_STR, T_SHADOW_STR, H_SHADOW_STR},       {S_SHADOW_DIST, T_SHADOW_DIST, H_SHADOW_DIST},     {S_DYN_SHADOWS, T_DYN_SHADOWS, H_DYN_SHADOWS},
    {S_SEC_LIGHTS, T_SEC_LIGHTS, H_SEC_LIGHTS},   {S_AO, T_AO, H_AO},   {S_AO_STR, T_AO_STR, H_AO_STR},   {S_SUN_RAYS, T_SUN_RAYS, H_SUN_RAYS},
    {S_SURFACE, T_SURFACE, H_SURFACE},       {S_PIXEL_LIGHT, T_PIXEL, H_PIXEL},
    {S_WREFL, T_WREFL, H_WREFL},             {S_REACTIVE_WATER, T_WATER, H_WATER},
    {S_GRASS, T_GRASS, H_GRASS},
    {S_PARTICLES, T_PARTICLES, H_PARTICLES},
    {S_FUR, T_FUR, H_FUR},
};
#endif

// A page's EE blocks and rows
struct PageDef {
    uint32_t page, title, rows_widget, help_widget, rows, row_help, steps;
    int32_t title_text;
    const Row* def;
    int count;
};
constexpr PageDef PAGES[PAGE_COUNT] = {
    {DPAGE, DTITLE, DROWS_WIDGET, DHELP_WIDGET, DROWS, DROW_HELP, DSTEPS, T_DISPLAY_PAGE, DISPLAY_ROWS, static_cast<int>(sizeof(DISPLAY_ROWS) / sizeof(Row))},
    {PAGE, TITLE, ROWS_WIDGET, HELP_WIDGET, ROWS, ROW_HELP, STEPS, T_GRAPHICS, GRAPHICS_ROWS, static_cast<int>(sizeof(GRAPHICS_ROWS) / sizeof(Row))},
};
static_assert(T_COUNT <= 0x60, "the Graphics page's text ids end where the Controls page's begin (0x7fa0)");
static_assert(VALUE_FIRST + PAGE_COUNT * VISIBLE <= 0x7f00, "the value texts' ids end where the Advanced page's begin");
static_assert(DROWS + (VISIBLE + 1) * 0x18 <= DROW_HELP && ROWS + (VISIBLE + 1) * 0x18 <= ROW_HELP, "a page's rows end before its help texts");
// orig: (none) — enhancement: every text fits its string with its end
constexpr bool texts_fit() {
    for (const auto& lang : TEXTS)
        for (const char* t : lang) {
            uint32_t n = 0;
            while (t[n] != 0) ++n;
            if (n >= STRING_SIZE) return false;
        }
    return true;
}
static_assert(texts_fit(), "a Graphics page text is longer than its string");
// the value words (T_WINDOW..T_CUSTOM) are never asked for by id (value_text puts them in the rows' value texts): no string of
// their own; the ids after them take their strings' places, and the value texts come after all of them
constexpr int32_t WORDS = T_CUSTOM - T_WINDOW + 1;
constexpr int32_t string_slot(int32_t k) { return k > T_CUSTOM ? k - WORDS : k; }
constexpr int32_t VALUE_SLOT = T_COUNT - WORDS;  // (the value texts' first string)
static_assert(0x1000 + (VALUE_SLOT + PAGE_COUNT * VISIBLE + EXTRA_TEXTS) * STRING_SIZE <= 0x3a00, "the Graphics page's texts end where the restart popup's block begins");

// The state the host reads (C++ side: the window is not the game's)
struct PageState {  // (a menu's: a split screen's players each have the pages in theirs, graphics_menu_state)
    int top[PAGE_COUNT] = {}, prev_sel[PAGE_COUNT] = {};  // each page's window: the first row shown; the selection the last frame
    int shown[PAGE_COUNT][32] = {};  // each page's rows shown (indexes into its PageDef's rows), and their count
    int shown_count[PAGE_COUNT] = {};
};
struct State : PageState {
    // (the defaults: window, 100 %, 4:3 with bars, original LOD, 100 %, v-sync, 60, Graphics: Original with the rows under it
    // at the preset High; the monitor: the first of the host's list; full textures)
    int value[S_COUNT] = {};
    State() {
        value[S_SCALE] = 2;
        value[S_FOV] = 5;
        value[S_VSYNC] = 1;
        value[S_CAP] = 1;
        value[S_GRID_MENUS] = 1;
        value[S_GAME_SPEED] = SPEED_DEFAULT;
        for (size_t i = 0; i < sizeof(PRESET_ROWS) / sizeof(Setting); ++i) value[PRESET_ROWS[i]] = PRESETS[PRESET_DEFAULT][i];
    }
    std::vector<std::string> monitors;  // the host's monitors as it named them (graphics_set_monitors), GLFW's order
    std::string monitor_name;           // the monitor chosen, by name: what the preferences keep (the order is not stable)
    // the switch as it acts now (graphics_enhanced): the setting, or the debug menu's live choice; the renderer's live switches
    // kept aside while the debug menu holds Original
    bool live_enh = false;
    bool stash_ok = false;
    bool installed = false;  // (the pages built: their rows follow the switch)
    int stash[10] = {};
    int win_w = 960, win_h = 720;                      // the window mode's size
    bool host_fullscreen = false;
    GraphicsDisplay display;
    uint32_t serial = 0;
    bool loaded = false, dirty = false;
    int out_w = 0, out_h = 0;  // the window's size, or the screen's in fullscreen (graphics_host_window; 0: not known yet)
    int scale_override = -1;
    int mips_seen[2] = {1, 1};  // the mip globals as the settings left them: a change by the debug menu is taken into the row
    // the renderer running (graphics_set_renderer_running; run_known false until the host says), why it is not the row's, the
    // row's value it started from (another value chosen since: "until restart")
    bool run_known = false, run_vulkan = false;
    int run_renderer = 0;  // (the renderer running as the row's value: 0 OpenGL, 1 Vulkan, 2 DirectX 12 - run_vulkan is true for both)
    RendererWhy run_why = RendererWhy::kNone;
    int run_choice = 0, renderer_seen = 0;  // (renderer_seen: the row's value at the last change)
    // safe mode (graphics_set_safe_mode): the settings in use are not the player's, so the preferences file takes only the rows changed since
    bool safe = false;
    ::rac::safe_start::KeptFile kept;
    // the Renderer row never chosen (`renderer auto`: Vulkan in a window, OpenGL headless; the row shows the renderer running),
    // and the row chosen by the player (`renderer_set 1`: a file without it, from 0.5.0..0.7.x whose `renderer opengl` was
    // the default then, is read as auto once). Never in State()'s value: S_RENDERER's EE byte stays 0 (the RAM hashes)
    bool renderer_auto = false, renderer_set = false;
    // the GPU row: the choice by name and UUID (both empty: Automatic; what the preferences keep), the host's Vulkan devices (asked
    // for once, when the row first needs them: graphics_set_gpu_lister), and what the row steps through (gpu_entries)
    std::string gpu_name, gpu_uuid;
    std::string gpu_start_name, gpu_start_uuid;  // (the choice the game started with: a row changed back needs no restart)
    std::vector<GraphicsGpu> gpus;
    bool gpus_loaded = false;
    std::vector<GraphicsGpu> (*gpu_lister)() = nullptr;
    std::string run_gpu;       // the device running (graphics_set_gpu_running), "" with OpenGL before the host says
    bool run_gpu_vulkan = false;
    // the restart popup: asked after a change of the GPU row (1) or the Renderer row (2) that the running game does not have;
    // built (the pages' install), in which menu (the pause menu: progress is lost), the player's Restart now (the host takes it)
    int ask = 0;
    bool ask_due = false;  // (a GPU / Renderer change made and not yet asked about: the popup comes when the Display page is left)
    bool rp_built = false, rp_pause = false, restart_requested = false, restart_failed = false;
} gs_;

// orig: (none) — enhancement: the number of values of a setting
uint32_t value_count(Setting s) {
    switch (s) {
        case S_FUR: case S_PIXEL_LIGHT: case S_FOCUS_PAUSE: case S_REACTIVE_WATER: case S_FXAA: case S_GRID_MENUS: case S_DETAIL_LAYERS: case S_DISPLAY: case S_FIT: case S_VSYNC: case S_MIPS: case S_GFX: return 2;
        case S_RENDERER:  // OpenGL, Vulkan, DirectX 12 (Windows)
#if defined(RAC1_HAVE_D3D12)
            return 3;
#else
            return 2;
#endif
        case S_PRESET: return PRESET_COUNT;  // (Custom is shown, never chosen)
        case S_AO: return 11;  // Off, SSAO, SSAO+, HBAO, GTAO, GTAO 1/2, SSAO 1/2, SSAO+ 1/2, HBAO 1/2, MXAO, MXAO 1/2 (the new ones after the old: the saves' values kept)
        case S_DYN_SHADOWS: return 3;  // Off, On, Full (mrp_lighting.h g_point_shadows)
        case S_SEC_LIGHTS: return 3;
        case S_SHADOW_DIST: return 4;  // Off, the game's (its point lights per pixel), all (the automatic emitters too)
        case S_WINDOW: return SIZE_COUNT + 1;  // (the last: the current size, when not in the list)
#if defined(__WIIU__)
        case S_SCALE: return 3;   // 50, 75, 100
        case S_GAME_SPEED: return sizeof(SPEEDS) / sizeof(int);
        case S_ASPECT: return 2;  // 4:3 (the original), 16:9
        case S_HUD: return 2;     // 4:3 (the original), 16:9
#else
        case S_SCALE: return sizeof(SCALES) / sizeof(int);
        case S_GAME_SPEED: return sizeof(SPEEDS) / sizeof(int);
        case S_ASPECT: return 3;
        case S_HUD: return 5;  // 4:3 (the original), 16:9, 21:9, 32:9, the view's width
#endif
        case S_LOD: return sizeof(LODS) / sizeof(int);
        case S_SHADOW_STR: return sizeof(SHADOW_STRS) / sizeof(int);
        case S_SUN_RAYS: return 4;  // Off, Low, Medium, High (quality; the same look)
        case S_SURFACE: return 3;   // Off, Low, High (the materials, mrp_lighting.h g_surface_detail)
        case S_PARTICLES: return 3;  // Off, Low, High (mrp_particles.h)
        case S_GRASS: return 3;  // Off, Low, High (mrp_lighting.h g_grass)
        case S_WREFL: return 4;  // Low, Medium, Medium (RT), High (RT) (mrp_reflect.h g_water_reflections: 1..4; the RT ones where the renderer can trace)
        case S_AO_STR: return sizeof(AO_STRS) / sizeof(int);
        case S_LIGHTING: return 4;  // Low, Medium, High (mrp_lighting.h: the maps at 1024 / 2048 / 4096), Original (LIGHTING_ORIGINAL)
        case S_FOV: return sizeof(FOVS) / sizeof(int);
        case S_CAP: return sizeof(CAPS) / sizeof(int);
        case S_GPU: return 1;  // (stepped by step() through gpu_entries)
        case S_MONITOR: return static_cast<uint32_t>(gs_.monitors.size());  // (the host's list; one before GLFW is up: the row shows '?')
        default: return 1;
    }
}

// orig: (none) — enhancement: the index of a window size in SIZES (SIZE_COUNT: not there)
uint32_t size_index(int w, int h) {
    for (uint32_t i = 0; i < SIZE_COUNT; ++i)
        if (SIZES[i].w == w && SIZES[i].h == h) return i;
    return SIZE_COUNT;
}

// orig: (none) — enhancement: the texture detail applied: Full (0) the MRP's every-mip trilinear
// sampling, Original (1) the GS's own mip choice (the debug menu's "Faithful mip"). Live: the renderers read
// the two globals at every draw. The testing variables (RAC1_MRPW_MIP / RAC1_MRP_MIP) keep their choice for
// their part. Also run by the host once the variables have been read (graphics_mips_apply, graphics.h).
void mips_apply() {
    if (std::getenv("RAC1_MRPW_MIP") == nullptr) g_mrp_world_mip = gs_.value[S_MIPS] != 0 ? 0 : 1;
    if (std::getenv("RAC1_MRP_MIP") == nullptr) g_mrp_moby_mip = gs_.value[S_MIPS] != 0 ? 0 : 1;
    gs_.mips_seen[0] = g_mrp_world_mip;
    gs_.mips_seen[1] = g_mrp_moby_mip;
}

// orig: (none) — enhancement: a value's index in a list (the nearest)
template <typename T, size_t N>
int nearest(const T (&list)[N], T v) {
    int best = 0;
    for (size_t i = 1; i < N; ++i)
        if (std::abs(list[i] - v) < std::abs(list[best] - v)) best = static_cast<int>(i);
    return best;
}

// orig: (none) — enhancement: a preset's values written into the rows `v`
void preset_set(int* v, int p) {
    for (size_t i = 0; i < PRESET_ROW_COUNT; ++i) v[PRESET_ROWS[i]] = PRESETS[p][i];
}

// The renderer's switches of the additions (each one's Off is the original's picture)
struct Additions {
    int modern, dyn, ao, rays, surface, particles, grass, refl, original, fur;
};
// orig: (none) — enhancement: the renderer's switches as they are now
Additions additions_now() {
    return {g_modern_shadows, g_point_shadows, g_ao, g_sun_rays, g_surface_detail, g_ambient_particles, g_grass, g_water_reflections, g_lighting_original, g_fur};
}
// orig: (none) — enhancement: the renderer's switches set
void additions_set(const Additions& a) {
    g_modern_shadows = a.modern;
    g_point_shadows = a.dyn;
    g_ao = a.ao;
    g_sun_rays = a.rays;
    g_surface_detail = a.surface;
    g_ambient_particles = a.particles;
    g_grass = a.grass;
    g_water_reflections = a.refl;
    g_lighting_original = a.original;
    g_fur = a.fur;
}

// orig: (none) — enhancement: THE GATE. The renderer's switches of the additions set from the rows `v`, every one off unless `on`
// (Graphics: Original draws the original's picture whatever the rows hold; their parameters - the maps' size, the lights' choice,
// the strengths, the shadows' reach - act only with the modern lighting on). `env`: the testing variables keep their choice
void additions_apply(const int* v, bool on, bool env) {
    auto ours = [env](const char* name) { return !env || std::getenv(name) == nullptr; };
    if (ours("RAC1_SHADOWS")) {
        g_modern_shadows = on ? 1 : 0;
        // (Original: the sun off - its maps still bound by the receivers, at the smallest size)
        g_shadow_quality = v[S_LIGHTING] == LIGHTING_ORIGINAL ? 0 : v[S_LIGHTING];
    }
    // (Lighting: Original greys the rows that need the sun - Shadow Strength, Shadow Distance, Dynamic Shadows, Sun Rays -: their values
    // set as they are, the renderer leaves them inert while g_lighting_original holds)
    if (ours("RAC1_LIGHTING_ORIGINAL")) g_lighting_original = on && v[S_LIGHTING] == LIGHTING_ORIGINAL ? 1 : 0;
    if (ours("RAC1_POINT_SHADOWS")) g_point_shadows = on ? v[S_DYN_SHADOWS] : 0;
    if (ours("RAC1_POINTS")) g_modern_points = v[S_SEC_LIGHTS] != 0 ? 1 : 0;
    if (ours("RAC1_AUTO_LIGHTS")) g_auto_lights = v[S_SEC_LIGHTS] == 2 ? 1 : 0;
    if (ours("RAC1_SHADOW_MOBY_DIST")) g_shadow_moby_dist = SHADOW_DISTS[v[S_SHADOW_DIST]];
    if (ours("RAC1_AO")) g_ao = on ? v[S_AO] : 0;
    if (ours("RAC1_SUN_RAYS")) g_sun_rays = on ? v[S_SUN_RAYS] : 0;
    if (ours("RAC1_SURFACE_DETAIL")) g_surface_detail = on ? v[S_SURFACE] : 0;
    if (ours("RAC1_PARTICLES")) g_ambient_particles = on ? v[S_PARTICLES] : 0;
    if (ours("RAC1_GRASS")) g_grass = on ? v[S_GRASS] : 0;
    if (ours("RAC1_FUR")) g_fur = on ? v[S_FUR] : 0;
    if (ours("RAC1_WATER_REFLECTIONS")) g_water_reflections = on ? v[S_WREFL] + 1 : 0;
    if (ours("RAC1_PIXEL_LIGHT")) g_pixel_light = v[S_PIXEL_LIGHT];  // (acts only with the modern lighting on)
    if (ours("RAC1_REACTIVE_WATER")) g_reactive_water = v[S_REACTIVE_WATER];  // (acts only with Surface Detail on)
    if (ours("RAC1_SHADOW_STRENGTH")) g_shadow_strength = SHADOW_STRS[v[S_SHADOW_STR]];
    if (ours("RAC1_AO_INTENSITY")) g_ao_intensity = AO_STRS[v[S_AO_STR]];
    gs_.live_enh = on;
    gs_.stash_ok = false;
}

// orig: (none) — enhancement: the rows under the switch `v` taken from the renderer's live values (the switches `a`)
void rows_from_live(int* v, const Additions& a) {
    v[S_LIGHTING] = a.original != 0 ? LIGHTING_ORIGINAL : std::clamp(g_shadow_quality, 0, 2);
    v[S_DYN_SHADOWS] = std::clamp(a.dyn, 0, 2);
    v[S_SEC_LIGHTS] = g_modern_points == 0 ? 0 : g_auto_lights != 0 ? 2 : 1;
    const float dist = g_shadow_moby_dist;  // (SHADOW_DISTS: 40, 80, 140, 0 the cascades' reach)
    v[S_SHADOW_DIST] = dist <= 0.0f ? 3 : dist < 60.0f ? 0 : dist < 110.0f ? 1 : 2;
    v[S_AO] = std::clamp(a.ao, 0, static_cast<int>(value_count(S_AO)) - 1);
    v[S_SUN_RAYS] = std::clamp(a.rays, 0, 3);
    v[S_SURFACE] = std::clamp(a.surface, 0, 2);
    v[S_PIXEL_LIGHT] = g_pixel_light != 0 ? 1 : 0;
    v[S_REACTIVE_WATER] = g_reactive_water != 0 ? 1 : 0;
    v[S_PARTICLES] = std::clamp(a.particles, 0, 2);
    v[S_GRASS] = std::clamp(a.grass, 0, 2);
    v[S_FUR] = a.fur != 0 ? 1 : 0;
    v[S_WREFL] = std::clamp(a.refl - 1, 0, 3);
    v[S_SHADOW_STR] = nearest(SHADOW_STRS, g_shadow_strength);
    v[S_AO_STR] = nearest(AO_STRS, g_ao_intensity);
}

// orig: (none) — enhancement: the settings applied to the renderer and the window's request
void apply() {
    const int* v = gs_.value;
    if (!g_advanced_disabled) {  // (the tests: the renderer's own defaults and switches, RAC1_VIEW_MODE / RAC1_MRP_LOD)
        g_view_mode = v[S_ASPECT] == 2 ? 2 : (v[S_FIT] == 0 ? 1 : 0);
        g_view_frame_aspect = v[S_ASPECT] == 1 ? 16.0f / 9.0f : 4.0f / 3.0f;
#if defined(__WIIU__)
        g_view_draw_widen = v[S_ASPECT] == 0 ? 1.0f : 4.0f / 3.0f;
        g_view_fov_scale = static_cast<float>(FOVS[v[S_FOV]]) / 100.0f;
        if (std::getenv("RAC1_HUD") == nullptr) g_hud_aspect = HUD_ASPECTS[std::min(v[S_HUD], 1)];
        if (std::getenv("RAC1_MRP_LOD") == nullptr) g_mrp_lod = LODS[v[S_LOD]];
        mips_apply();
#else
        g_view_fov_scale = static_cast<float>(FOVS[v[S_FOV]]) / 100.0f;
        if (std::getenv("RAC1_HUD") == nullptr) g_hud_aspect = HUD_ASPECTS[v[S_HUD]];
        g_mrp_lod = LODS[v[S_LOD]];
        additions_apply(v, v[S_GFX] != 0, true);  // (the Graphics page: through the switch)
        mips_apply();
#endif
    }
    GraphicsDisplay d;
    // (the Renderer row: read by the host once, when it makes its window - a change takes effect at the next start;
    // auto is Vulkan in a window only; a headless run keeps OpenGL unless RAC1_RENDERER asks, `auto` included)
    d.vulkan = !g_advanced_disabled && !gs_.renderer_auto && v[S_RENDERER] != 0;
    d.vulkan_auto = !g_advanced_disabled && gs_.renderer_auto;
    if (const char* env = std::getenv("RAC1_RENDERER")) {
        d.vulkan_auto = std::strcmp(env, "auto") == 0;
        // (d3d12 / dx12: the Direct3D 12 renderer, Windows; the Vulkan renderer's code on Direct3D 12, the engine's docs/d3d12.md)
        d.vulkan = d.vulkan_auto || std::strcmp(env, "vulkan") == 0 || std::strcmp(env, "vk") == 0 || std::strcmp(env, "d3d12") == 0 ||
                   std::strcmp(env, "dx12") == 0;
    }
    if (gs_.safe) d.vulkan = d.vulkan_auto = false;  // (over RAC1_RENDERER too)
#if defined(__APPLE__)
    d.vulkan = true;  // (macOS: the Vulkan renderer's code on Metal, the one renderer there: docs/metal.md)
#endif
    d.fullscreen = v[S_DISPLAY] != 0;
    d.window_w = gs_.win_w;
    d.window_h = gs_.win_h;
    d.vsync = v[S_VSYNC] != 0;
    d.fps_cap = CAPS[v[S_CAP]];
    d.monitor = v[S_MONITOR];
    if (d.fullscreen != gs_.display.fullscreen || d.window_w != gs_.display.window_w || d.window_h != gs_.display.window_h || d.vsync != gs_.display.vsync ||
        d.fps_cap != gs_.display.fps_cap || d.monitor != gs_.display.monitor) {
        gs_.display = d;
        ++gs_.serial;
    }
    gs_.display.vulkan = d.vulkan;  // (no serial: the host reads it once, at its start)
    gs_.display.vulkan_auto = d.vulkan_auto;
}

// orig: (none) — enhancement: the real values written where the page shows them (EE)
// The values as they act, in the layout before the switch (the bytes the same as then - the headless runs' RAM hashes): the
// Lighting byte 0 Original, 1..3 Low..High; the switches under it 0 with Graphics: Original; S_GFX and S_PRESET not written
void values_to_ee() {
    const bool on = gs_.value[S_GFX] != 0;
    for (uint32_t i = 0; i < S_GFX; ++i) {
        int v = gs_.value[i];
        if (i == S_LIGHTING) v = on ? v + 1 : 0;
        else if (!on && (i == S_DYN_SHADOWS || i == S_AO || i == S_SUN_RAYS || i == S_SURFACE || i == S_PARTICLES || i == S_GRASS || i == S_WREFL)) v = 0;
        sb(VALUES + i, static_cast<uint32_t>(v));
    }
}

// --- the preferences: $RAC1_GRAPHICS_FILE, else the Advanced settings' directory /graphics_options.txt
// orig: (none) — enhancement: the preferences file's path
std::filesystem::path prefs_path() {
    if (const char* f = std::getenv("RAC1_GRAPHICS_FILE")) return f;
    if (const std::filesystem::path d = platform::config_dir(); !d.empty()) return d / "graphics_options.txt";
    return "graphics_options.txt";
}

// orig: (none) — enhancement: the preferences read; false when there are none
bool prefs_read(const std::filesystem::path& path) {
    FILE* f = platform::open_file(path, "r");
    if (f == nullptr) return false;
    char key[64];
    int old_lighting = -1;
    bool seen_graphics = false, seen_quality = false, seen_pixel = false, seen_fur = false, seen_lamps = false, lamps = false;
    char renderer[32] = {};  // ("" when there is no `renderer` line: a file from before 0.5.0)
    while (std::fscanf(f, "%63s", key) == 1) {
        int a = 0, b = 0;
        if (std::strcmp(key, "renderer") == 0) {  // (a name: opengl / vulkan / auto; the versions up to 0.7.x read auto as OpenGL)
            char name[32] = {};
            if (std::fscanf(f, "%31s", name) == 1) {
                std::memcpy(renderer, name, sizeof renderer);
                gs_.value[S_RENDERER] = std::strcmp(name, "vulkan") == 0 ? 1 : 0;
#if defined(RAC1_HAVE_D3D12)
                if (std::strcmp(name, "d3d12") == 0) gs_.value[S_RENDERER] = 2;
#else
                if (std::strcmp(name, "d3d12") == 0) gs_.value[S_RENDERER] = 1;  // (a Windows file read by a build without it)
#endif
            }
            continue;
        }
        if (std::strcmp(key, "monitor") == 0) {  // (the name, not the index: GLFW's order is not stable)
            // (the rest of the line: a monitor's name can hold spaces, and an empty one must not take the next line's key)
            char name[256] = {};
            if (std::fgets(name, sizeof name, f) != nullptr) {
                std::string n = name;
                while (!n.empty() && (n.back() == '\n' || n.back() == '\r' || n.back() == ' ')) n.pop_back();
                const size_t start = n.find_first_not_of(' ');
                gs_.monitor_name = start == std::string::npos ? std::string() : n.substr(start);
            }
            continue;
        }
        if (std::strcmp(key, "gpu") == 0) {  // (the GPU row's choice: the name, the rest of the line, as the monitor's; its UUID on the next line)
            char name[256] = {};
            if (std::fgets(name, sizeof name, f) != nullptr) {
                std::string n = name;
                while (!n.empty() && (n.back() == '\n' || n.back() == '\r' || n.back() == ' ')) n.pop_back();
                const size_t start = n.find_first_not_of(' ');
                gs_.gpu_name = start == std::string::npos ? std::string() : n.substr(start);
            }
            continue;
        }
        if (std::strcmp(key, "gpu_uuid") == 0) {
            char id[64] = {};
            if (std::fscanf(f, "%63s", id) == 1) gs_.gpu_uuid = id;
            continue;
        }
        if (std::strcmp(key, "window") == 0) {
            if (std::fscanf(f, "%d %d", &a, &b) == 2 && a >= 320 && b >= 240 && a <= 16384 && b <= 16384) {
                gs_.win_w = a;
                gs_.win_h = b;
            }
            continue;
        }
        if (std::fscanf(f, "%d", &a) != 1) {  // (a value that is not a number - a later version's, a hand edit: that line skipped)
            char rest[256];
            if (std::fgets(rest, sizeof rest, f) == nullptr) break;
            continue;
        }
        if (std::strcmp(key, "display") == 0) gs_.value[S_DISPLAY] = a != 0;
        else if (std::strcmp(key, "renderer_set") == 0) gs_.renderer_set = a != 0;
        else if (std::strcmp(key, "render_scale") == 0) gs_.value[S_SCALE] = nearest(SCALES, a);
        else if (std::strcmp(key, "aspect") == 0 && a >= 0 && a < 3) gs_.value[S_ASPECT] = a;
        else if (std::strcmp(key, "fit") == 0) gs_.value[S_FIT] = a != 0;
        else if (std::strcmp(key, "hud") == 0 && a >= 0 && a < 5) gs_.value[S_HUD] = a;
        else if (std::strcmp(key, "lod") == 0 && a >= 0 && a < 5) gs_.value[S_LOD] = a;
        else if (std::strcmp(key, "fov") == 0) gs_.value[S_FOV] = nearest(FOVS, a);
        else if (std::strcmp(key, "vsync") == 0) gs_.value[S_VSYNC] = a != 0;
        else if (std::strcmp(key, "fps_cap") == 0) gs_.value[S_CAP] = nearest(CAPS, a);
        else if ((std::strcmp(key, "lighting") == 0 || std::strcmp(key, "shadows") == 0) && a >= 0 && a < 4) old_lighting = a;  // ("shadows": before; below)
        else if (std::strcmp(key, "graphics") == 0) {
            gs_.value[S_GFX] = a != 0;
            seen_graphics = true;
        } else if (std::strcmp(key, "lighting_quality") == 0 && a >= 0 && a < 4) {  // (3 Original: the versions before read it as no value, High)
            gs_.value[S_LIGHTING] = a;
            seen_quality = true;
        }
        else if (std::strcmp(key, "dynamic_shadows") == 0) gs_.value[S_DYN_SHADOWS] = a != 0;
        else if (std::strcmp(key, "lamp_shadows") == 0) lamps = a == 1, seen_lamps = true;  // (Dynamic Shadows: Full; the versions before read On)
        else if (std::strcmp(key, "secondary_lights") == 0 && a >= 0 && a < 3) gs_.value[S_SEC_LIGHTS] = a;
        else if (std::strcmp(key, "shadow_distance") == 0 && a >= 0 && a < 4) gs_.value[S_SHADOW_DIST] = a;
        else if (std::strcmp(key, "ambient_occlusion") == 0 && a >= 0 && a < 11) gs_.value[S_AO] = a;
        else if (std::strcmp(key, "detail_layers") == 0) gs_.value[S_DETAIL_LAYERS] = a == 1;
        else if (std::strcmp(key, "grid_menus") == 0) gs_.value[S_GRID_MENUS] = a != 0;  // (Advanced's grid_menus row until 2026-12-20: that file's key is ignored now, so the row starts on)
        else if (std::strcmp(key, "focus_pause") == 0) gs_.value[S_FOCUS_PAUSE] = a == 1;
        else if (std::strcmp(key, "game_speed") == 0) gs_.value[S_GAME_SPEED] = nearest(SPEEDS, a);
        else if (std::strcmp(key, "fxaa") == 0) gs_.value[S_FXAA] = a == 1;
        else if (std::strcmp(key, "texture_detail") == 0) gs_.value[S_MIPS] = a != 0;  // (0 full, 1 original)
        else if (std::strcmp(key, "sun_rays") == 0 && a >= 0 && a < 3) gs_.value[S_SUN_RAYS] = a == 0 ? 0 : a + 1;  // (until 0.4.x: Off, Low, High - Low is Medium now)
        else if (std::strcmp(key, "sun_rays_quality") == 0 && a >= 0 && a < 4) gs_.value[S_SUN_RAYS] = a;
        else if (std::strcmp(key, "surface_detail") == 0 && a >= 0 && a < 3) gs_.value[S_SURFACE] = a;
        else if (std::strcmp(key, "reactive_water") == 0) gs_.value[S_REACTIVE_WATER] = a == 1;
        else if (std::strcmp(key, "pixel_lighting") == 0) gs_.value[S_PIXEL_LIGHT] = a == 1, seen_pixel = true;
        else if (std::strcmp(key, "shadow_strength") == 0) gs_.value[S_SHADOW_STR] = nearest(SHADOW_STRS, a);
        else if (std::strcmp(key, "ao_intensity") == 0) gs_.value[S_AO_STR] = nearest(AO_STRS, a);
        else if (std::strcmp(key, "ambient_particles") == 0 && a >= 0 && a < 3) gs_.value[S_PARTICLES] = a;
        // ("foliage" and "water", the Foliage and Water rows' until they were removed: read like any other key and ignored)
        else if (std::strcmp(key, "grass") == 0 && a >= 0 && a < 3) gs_.value[S_GRASS] = a;
        else if (std::strcmp(key, "ratchet_fur") == 0) gs_.value[S_FUR] = a == 1, seen_fur = true;
        else if (std::strcmp(key, "water_reflections") == 0 && a >= 0 && a < 4) gs_.value[S_WREFL] = a;  // (0 Low, 1 Medium, 2 Medium (RT), 3 High (RT))
        // ("overscan", the Overscan row's until 0.4: read like any other key and ignored, the full frame always shown)
        // ("mode", the New Game mode until it became a playthrough's, kept with the saves alone: read like any other key
        // and ignored)
    }
    std::fclose(f);
    // the Renderer row: `vulkan` kept; `auto`, or a file whose row the player never chose (no `renderer_set`: the
    // `renderer opengl` every file got as the default from 0.5.0 to 0.7.x) moves to auto once; chosen, kept
    const bool explicit_vk = std::strcmp(renderer, "vulkan") == 0 || std::strcmp(renderer, "d3d12") == 0;
    gs_.renderer_auto = std::strcmp(renderer, "auto") == 0 || (!gs_.renderer_set && !explicit_vk);
    if (gs_.renderer_auto) gs_.value[S_RENDERER] = 0;
    if (gs_.renderer_auto && std::strcmp(renderer, "auto") != 0)
        std::printf("[graphics] renderer: '%s' never chosen in Options > Display: auto (Vulkan, OpenGL when it cannot start)\n", renderer[0] != 0 ? renderer : "(none)");
    // the preferences of before the switch (no `graphics` key): their `lighting` (0 Original, 1..3 Low..High) is the switch and
    // the Lighting row - Original: Graphics Original, the row at its default (High); Low..High: Enhanced with that value. (Ours
    // write `lighting` too, the same way, for the versions before: theirs is read only when `graphics` is not there)
    if (!seen_graphics) {
        if (old_lighting >= 0) {
            gs_.value[S_GFX] = old_lighting != 0 ? 1 : 0;
            if (old_lighting != 0 && !seen_quality) gs_.value[S_LIGHTING] = old_lighting - 1;
        }
        gs_.dirty = true;  // (written again in the new form at the first frame)
    }
    // (a file from a version without these rows: a preset the player left as it was takes them, any other choice keeps its picture)
    if (seen_lamps && lamps && gs_.value[S_DYN_SHADOWS] != 0) gs_.value[S_DYN_SHADOWS] = 2;
    presets_fill_missing(gs_.value, !seen_pixel, !seen_fur, !seen_lamps);
    return true;
}

// orig: (none) — enhancement: the debug menu's old display settings (devmenu_display.txt: view_mode,
// fov_scale, vsync, fps_cap, window, fullscreen) taken once, when there are no preferences yet
void prefs_migrate() {
    FILE* f = std::fopen("devmenu_display.txt", "r");
    if (f == nullptr) return;
    char key[32];
    while (std::fscanf(f, "%31s", key) == 1) {
        int a = 0, b = 0, c = 0, d = 0;
        float x = 0.0f;
        if (std::strcmp(key, "view_mode") == 0 && std::fscanf(f, "%d", &a) == 1) {
            gs_.value[S_ASPECT] = a == 2 ? 2 : 0;
            gs_.value[S_FIT] = a == 0 ? 1 : 0;
        } else if (std::strcmp(key, "fov_scale") == 0 && std::fscanf(f, "%f", &x) == 1) {
            gs_.value[S_FOV] = nearest(FOVS, static_cast<int>(x * 100.0f + 0.5f));
        } else if (std::strcmp(key, "vsync") == 0 && std::fscanf(f, "%d", &a) == 1) {
            gs_.value[S_VSYNC] = a != 0;
        } else if (std::strcmp(key, "fps_cap") == 0 && std::fscanf(f, "%d", &a) == 1) {
            gs_.value[S_CAP] = nearest(CAPS, a);
        } else if (std::strcmp(key, "window") == 0 && std::fscanf(f, "%d %d %d %d", &a, &b, &c, &d) == 4) {
            if (c >= 320 && d >= 240) {
                gs_.win_w = c;
                gs_.win_h = d;
            }
        } else if (std::strcmp(key, "fullscreen") == 0 && std::fscanf(f, "%d", &a) == 1) {
            gs_.value[S_DISPLAY] = a != 0;
        }
    }
    std::fclose(f);
    std::printf("[graphics] the display settings taken from devmenu_display.txt\n");
}

// orig: (none) — enhancement: the preferences' text, from the settings now
std::string prefs_text() {
    const int* v = gs_.value;
    static constexpr const char* kFormat =
        "display %d\nmonitor %s\nwindow %d %d\nrender_scale %d\naspect %d\nfit %d\nlod %d\nfov %d\nvsync %d\nfps_cap %d\nlighting %d\ndynamic_shadows %d\nlamp_shadows %d\nsecondary_lights %d\nshadow_distance %d\nambient_occlusion %d\ntexture_detail %d\nshadow_strength %d\nsun_rays_quality %d\nao_intensity %d\nambient_particles %d\nhud %d\nrenderer %s\nrenderer_set %d\nsurface_detail %d\ngrass %d\nwater_reflections %d\ngraphics %d\nlighting_quality %d\ndetail_layers %d\ngrid_menus %d\nratchet_fur %d\npixel_lighting %d\nfocus_pause %d\ngame_speed %d\nreactive_water %d\nfxaa %d\n";
    // (`lighting` as the versions before the switch read it: 0 Original, 1..3 Low..High; Lighting: Original their Original)
    const int old_lighting = v[S_GFX] != 0 && v[S_LIGHTING] != LIGHTING_ORIGINAL ? v[S_LIGHTING] + 1 : 0;
    auto format = [&](char* out, size_t n) {
        return std::snprintf(out, n, kFormat, v[S_DISPLAY], gs_.monitor_name.c_str(), gs_.win_w, gs_.win_h, SCALES[v[S_SCALE]], v[S_ASPECT], v[S_FIT], v[S_LOD], FOVS[v[S_FOV]], v[S_VSYNC], CAPS[v[S_CAP]], old_lighting, v[S_DYN_SHADOWS] != 0 ? 1 : 0, v[S_DYN_SHADOWS] == 2 ? 1 : 0,
                 v[S_SEC_LIGHTS], v[S_SHADOW_DIST], v[S_AO], v[S_MIPS], SHADOW_STRS[v[S_SHADOW_STR]], v[S_SUN_RAYS], AO_STRS[v[S_AO_STR]], v[S_PARTICLES], v[S_HUD], gs_.renderer_auto ? "auto" : v[S_RENDERER] == 2 ? "d3d12" : v[S_RENDERER] != 0 ? "vulkan" : "opengl", gs_.renderer_set ? 1 : 0, v[S_SURFACE], v[S_GRASS], v[S_WREFL],
                 v[S_GFX], v[S_LIGHTING], v[S_DETAIL_LAYERS], v[S_GRID_MENUS], v[S_FUR], v[S_PIXEL_LIGHT], v[S_FOCUS_PAUSE], SPEEDS[v[S_GAME_SPEED]], v[S_REACTIVE_WATER], v[S_FXAA]);
    };
    const int len = format(nullptr, 0);
    std::string text(static_cast<size_t>(std::max(len, 0)) + 1, '\0');
    format(text.data(), text.size());
    text.resize(static_cast<size_t>(std::max(len, 0)));
    if (!gs_.gpu_name.empty() || !gs_.gpu_uuid.empty()) {  // (the GPU row: only when chosen; Automatic writes nothing)
        text += "gpu " + gs_.gpu_name + "\n";
        if (!gs_.gpu_uuid.empty()) text += "gpu_uuid " + gs_.gpu_uuid + "\n";
    }
    return text;
}

// orig: (none) — enhancement: the preferences written
void prefs_write() {
    gs_.dirty = false;
    const std::filesystem::path path = prefs_path();
    std::string text = prefs_text();
    if (gs_.safe) {  // (safe mode: the player's file, with the rows changed in this run alone)
        std::string file;
        if (std::ifstream in(path, std::ios::binary); in) file.assign(std::istreambuf_iterator<char>(in), {});
        text = gs_.kept.merge(file, text);
        if (text == file) return;
    }
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    // (through a temporary file: a crash or a full disk never leaves the preferences half written)
    if (!platform::write_file_replace(path, text)) std::fprintf(stderr, "[graphics] cannot write %s\n", path.string().c_str());
}

void rows_write(int p);

// orig: (none) — enhancement: a value changed by the page (or New Game's preset): applied, the
// preferences to be written
void changed() {
    // (the Renderer row chosen: auto no more, written as chosen from now on)
    const bool renderer_chosen = gs_.run_known && gs_.value[S_RENDERER] != gs_.renderer_seen;
    if (renderer_chosen) {
        gs_.renderer_auto = false;
        gs_.renderer_set = true;
    }
    if (gs_.value[S_MONITOR] >= 0 && static_cast<size_t>(gs_.value[S_MONITOR]) < gs_.monitors.size()) gs_.monitor_name = gs_.monitors[gs_.value[S_MONITOR]];  // (the row's choice kept by name)
    apply();
    values_to_ee();
    gs_.dirty = true;
    gs_.renderer_seen = gs_.value[S_RENDERER];
    // (the Graphics page's rows: the switch alone with Original, all of them with Enhanced)
    if (gs_.installed && (gs_.value[S_GFX] != 0) != (gs_.shown_count[P_GRAPHICS] > 1)) rows_write(P_GRAPHICS);
}

// The small font's accent codes follow the disc's order (movie_subtitles.cpp).
const char* const* texts() {
    switch (pages_language()) {
        case 2: return TEXTS[4];
        case 3: return TEXTS[1];
        case 4: return TEXTS[2];
        case 5: return TEXTS[3];
        default: return TEXTS[0];
    }
}

// orig: (none) — enhancement: the GPU row's values: Automatic (empty name), each Vulkan device the host lists (listed once), and the
// choice kept when its GPU is not there now (an eGPU unplugged: marked, kept in the preferences until another is chosen). The
// label is the short name (gpu_short_name), cut to the value column; two with the same one told apart by " #2"; `full` is
// the driver's name, for the help
bool row_dimmed(Setting s);
struct GpuEntry {
    std::string label, name, uuid, full;
    bool missing = false;
};
constexpr size_t GPU_LABEL_MAX = 18;  // (the value column's width in characters: the font is proportional, this fits its widest)
std::vector<GpuEntry> gpu_entries() {
    const char* const* t = texts();
    const int lang = t == TEXTS[1] ? 1 : t == TEXTS[2] ? 2 : t == TEXTS[3] ? 3 : 0;
    if (!gs_.gpus_loaded) {
        gs_.gpus_loaded = true;
        if (gs_.gpu_lister != nullptr) gs_.gpus = gs_.gpu_lister();
    }
    std::vector<GpuEntry> e;
    e.push_back({GPU_TEXTS[lang][0], "", "", "", false});
    bool found = gs_.gpu_name.empty() && gs_.gpu_uuid.empty();
    std::vector<std::string> shorts;
    for (const GraphicsGpu& g : gs_.gpus) {
        const std::string sn = gpu_short_name(g.name);
        int same = 0;  // (the devices before with this short name)
        for (const std::string& o : shorts) same += o == sn;
        shorts.push_back(sn);
        const std::string suffix = same > 0 ? " #" + std::to_string(same + 1) : std::string();
        e.push_back({gpu_clip(sn, GPU_LABEL_MAX - suffix.size()) + suffix, g.name, g.uuid, g.name, false});
        if ((!gs_.gpu_uuid.empty() && g.uuid == gs_.gpu_uuid) || (gs_.gpu_uuid.empty() && g.name == gs_.gpu_name)) found = true;
    }
    if (!found) {
        const std::string mark = std::string(" (") + GPU_TEXTS[lang][3] + ")";
        e.push_back({gpu_clip(gpu_short_name(gs_.gpu_name), GPU_LABEL_MAX - mark.size()) + mark, gs_.gpu_name, gs_.gpu_uuid, gs_.gpu_name, true});
    }
    return e;
}
// orig: (none) — enhancement: the index in `e` of the GPU chosen (the UUID first, then the name; 0: Automatic)
size_t gpu_index(const std::vector<GpuEntry>& e) {
    if (gs_.gpu_name.empty() && gs_.gpu_uuid.empty()) return 0;
    for (size_t i = 1; i < e.size(); ++i)
        if (!gs_.gpu_uuid.empty() && e[i].uuid == gs_.gpu_uuid) return i;
    for (size_t i = 1; i < e.size(); ++i)
        if (e[i].name == gs_.gpu_name) return i;
    return 0;
}
// orig: (none) — enhancement: the restart popup asked for after a change of the GPU row (kind 1) or the Renderer row (kind 2) when
// the choice is not the one the game started with (a row changed back: nothing to ask; the popup itself opens from the menu's
// frame, graphics_menu_frame)
void ask_check(int kind) {
    if (kind == 0) {
        gs_.ask = 0;
        gs_.ask_due = false;
        return;
    }
    bool differs = false;
    if (kind == 1) differs = gs_.gpu_name != gs_.gpu_start_name || gs_.gpu_uuid != gs_.gpu_start_uuid;
#if !defined(__APPLE__)
    else differs = gs_.run_known && gs_.value[S_RENDERER] != gs_.run_choice && gs_.value[S_RENDERER] != gs_.run_renderer;
#endif
    gs_.ask = differs ? kind : 0;
    gs_.ask_due = differs;
    gs_.restart_failed = false;
}
// orig: (none) — enhancement: the GPU row's help: the usual one, or why it does nothing, or that RAC1_GPU chose; with the full name
// of the GPU chosen (Automatic: of the one running)
std::string gpu_help() {
    const char* const* t = texts();
    const int lang = t == TEXTS[1] ? 1 : t == TEXTS[2] ? 2 : t == TEXTS[3] ? 3 : 0;
    if (gs_.restart_failed && gs_.ask == 1) return GPU_TEXTS[lang][5];
    if (const char* env = std::getenv("RAC1_GPU"); env != nullptr && *env != '\0') return GPU_TEXTS[lang][2];
    if (row_dimmed(S_GPU)) return GPU_TEXTS[lang][1];
    const std::vector<GpuEntry> e = gpu_entries();
    const size_t i = gpu_index(e);
    std::string head;
    if (i > 0) head = e[i].full + ". ";
    else if (!gs_.run_gpu.empty()) head = gs_.run_gpu + " " + GPU_TEXTS[lang][4] + ". ";
    if (gs_.gpu_name != gs_.gpu_start_name || gs_.gpu_uuid != gs_.gpu_start_uuid) return head + GPU_TEXTS[lang][6];  // (chosen, not running yet)
    return head + t[H_GPU];
}

// orig: (none) — enhancement: a row's value as text
std::string value_text(Setting s) {
    const char* const* t = texts();
    const int v = gs_.value[s];
    char b[48];
    switch (s) {
#if defined(__APPLE__)
        case S_RENDERER: return "Metal";
#else
        case S_RENDERER: {  // (the choice; the renderer running when it is another: "Vulkan (OpenGL)"; auto: the one running, its value)
            static constexpr const char* NAMES[3] = {"OpenGL", "Vulkan", "DirectX 12"};
            if (!gs_.run_known || gs_.run_renderer == v) return NAMES[v];
            static constexpr const char* SHORT[3] = {"OpenGL", "Vulkan", "DX12"};  // (two names beside the row's: the long one does not fit)
            return std::string(SHORT[v]) + " (" + SHORT[gs_.run_renderer] + ")";  // (why: the row's help, renderer_help)
        }
#endif
        case S_GPU: {
            const std::vector<GpuEntry> e = gpu_entries();
            return e[gpu_index(e)].label;
        }
        case S_DISPLAY: return t[v != 0 ? T_FULLSCREEN : T_WINDOW];
        case S_MONITOR: return v >= 0 && static_cast<size_t>(v) < gs_.monitors.size() ? gs_.monitors[v] : std::string("?");
        case S_WINDOW: std::snprintf(b, sizeof b, "%d x %d", gs_.win_w, gs_.win_h); return b;
        case S_SCALE: std::snprintf(b, sizeof b, "x%d.%02d", SCALES[v] / 100, SCALES[v] % 100); return b;  // (the font's '%' is a button)
        case S_FXAA: return v != 0 ? std::string("FXAA") : std::string(t[T_OFF]);
        case S_GAME_SPEED: std::snprintf(b, sizeof b, "x%d.%02d", SPEEDS[v] / 100, SPEEDS[v] % 100); return b;
        case S_ASPECT: return t[v == 0 ? T_43 : v == 1 ? T_169 : T_FILL];
        case S_FIT: return t[v != 0 ? T_STRETCH : T_BARS];
        case S_HUD: return t[v == 0 ? T_43 : v == 1 ? T_169 : v == 2 ? T_219 : v == 3 ? T_329 : T_HUD_FIT];
        case S_LOD: return t[T_ORIGINAL + v];
        case S_LIGHTING: return t[v == LIGHTING_ORIGINAL ? T_ORIGINAL : T_LOW + v];
        case S_GFX: return t[v != 0 ? T_ENHANCED : T_ORIGINAL];
        case S_PRESET: {
            const int p = preset_of(gs_.value);
            return t[p >= PRESET_COUNT ? T_CUSTOM : T_LOW + p];
        }
        case S_FUR: case S_PIXEL_LIGHT: case S_FOCUS_PAUSE: case S_REACTIVE_WATER: case S_GRID_MENUS: case S_DETAIL_LAYERS: return t[v != 0 ? T_ON : T_OFF];
        case S_DYN_SHADOWS: return t[v == 0 ? T_OFF : v == 1 ? T_ON : T_FULL];
        case S_SEC_LIGHTS: return t[v == 0 ? T_OFF : v == 1 ? T_SEC_GAME : T_SEC_ALL];
        case S_SHADOW_DIST: return t[T_LOW + v];
        case S_SUN_RAYS: return t[v == 0 ? T_OFF : T_LOW + v - 1];
        case S_SURFACE: return t[v == 0 ? T_OFF : v == 1 ? T_LOW : T_HIGH];
        case S_PARTICLES: return t[v == 0 ? T_OFF : v == 1 ? T_LOW : T_HIGH];
        case S_GRASS: return t[v == 0 ? T_OFF : v == 1 ? T_LOW : T_HIGH];
        case S_WREFL: return v >= 2 ? RT_WORDS[t == TEXTS[1] ? 1 : t == TEXTS[2] ? 2 : t == TEXTS[3] ? 3 : 0][v - 2] : t[v == 0 ? T_LOW : T_MEDIUM];
        case S_SHADOW_STR: std::snprintf(b, sizeof b, "%d", SHADOW_STRS[v]); return b;  // (the font's '%' is a button)
        case S_AO_STR: std::snprintf(b, sizeof b, "%d", AO_STRS[v]); return b;
        case S_AO: {
            static constexpr const char* AO_NAMES[] = {"SSAO", "SSAO+", "HBAO", "GTAO", "GTAO 1/2", "SSAO 1/2", "SSAO+ 1/2", "HBAO 1/2", "MXAO", "MXAO 1/2"};
            return v <= 0 ? t[T_OFF] : AO_NAMES[std::min(v, 10) - 1];
        }
        case S_MIPS: return v != 0 ? std::string(t[T_ORIGINAL]) + " (PS2)" : std::string(t[T_FULL]);
        case S_FOV: std::snprintf(b, sizeof b, "x%d.%02d", FOVS[v] / 100, FOVS[v] % 100); return b;
        case S_VSYNC: return t[v != 0 ? T_ON : T_OFF];
        case S_CAP:
            if (CAPS[v] == 0) return t[T_CAP_MONITOR];
            std::snprintf(b, sizeof b, "%d", CAPS[v]);
            return b;
        default: return "";
    }
}

// orig: (none) — enhancement: the Renderer row's help: the usual one, or why the renderer running is not the row's choice
std::string renderer_help() {
    const char* const* t = texts();
#if !defined(__APPLE__)
    if (gs_.restart_failed && gs_.ask == 2) return GPU_TEXTS[t == TEXTS[1] ? 1 : t == TEXTS[2] ? 2 : t == TEXTS[3] ? 3 : 0][5];
    const int v = gs_.value[S_RENDERER];
    // (auto fell back to OpenGL: the row says OpenGL, the help why)
    const bool auto_fell = gs_.renderer_auto && gs_.run_known && !gs_.run_vulkan && gs_.run_why != RendererWhy::kNone && gs_.run_why != RendererWhy::kEnv;
    if (auto_fell || (gs_.run_known && gs_.run_renderer != v)) {
        const int why = v != gs_.run_choice ? 0 : static_cast<int>(gs_.run_why);
#if defined(RAC1_HAVE_D3D12)
        if (v == 2 && why != 0 && gs_.run_why != RendererWhy::kEnv && gs_.run_why != RendererWhy::kSafeMode)
            return D3D12_WHY[t == TEXTS[1] ? 1 : t == TEXTS[2] ? 2 : t == TEXTS[3] ? 3 : 0][gs_.run_renderer == 1 ? 0 : 1];
#endif
        return RENDERER_WHY[t == TEXTS[1] ? 1 : t == TEXTS[2] ? 2 : t == TEXTS[3] ? 3 : 0][why];
    }
#endif
    return t[H_RENDERER];
}

// orig: (none) — enhancement: a value the display shows differently from the others (the rows step over the rest): the
// Screen's 16:9 not on a 16:9 display (there it is Fill's; a narrower one shows it with bars), the HUD's 16:9 / 21:9 / 32:9 only when narrower
// than the view (else they are Fit's). 4:3 (the original) and Fill / Fit always, so a HUD narrower than the view can always
// be picked; a value chosen before (another display) stays, shown as it is
bool value_supported(Setting s, int v) {
    constexpr float kSlack = 0.01f;
#if defined(RAC1_HAVE_D3D12)
    if (s == S_RENDERER && v == 2) return ::rac::d3d12::have_shaders();  // (a build made without dxc: not offered)
#endif
    if (s == S_WREFL && v >= 2) return mrp_rt_supported();  // (the RT values: Vulkan with ray queries; a saved one elsewhere plays as Medium)
    if (gs_.out_w <= 0 || gs_.out_h <= 0) return true;
    if (s == S_ASPECT && v == 1) return std::fabs(static_cast<float>(gs_.out_w) / static_cast<float>(gs_.out_h) - 16.0f / 9.0f) > kSlack;
    if (s == S_HUD && v >= 1 && v <= 3) return HUD_ASPECTS[v] < 4.0f / 3.0f * g_view_widen - kSlack;
    return true;
}

// orig: (none) — enhancement: a row greyed: Lighting: Original (Graphics: Enhanced) has no sun - its shadows' strength and reach, the
// point lights' shadows and the sun's rays do nothing then (#138). Shown dimmed with a help saying why; its value kept, not stepped
bool row_dimmed(Setting s) {
#if !defined(__APPLE__)
    if (s == S_GPU) return gs_.value[S_RENDERER] == 0;  // (the GPU row is Vulkan's: with the Renderer row on OpenGL it does nothing)
#endif
    if (s == S_FUR) return !fur::available();  // (not drawn by this renderer yet)
    if (gs_.value[S_GFX] == 0 || gs_.value[S_LIGHTING] != LIGHTING_ORIGINAL) return false;
    return s == S_SHADOW_STR || s == S_SHADOW_DIST || s == S_DYN_SHADOWS || s == S_SUN_RAYS;
}

// orig: (none) — enhancement: a setting stepped by d (+1 / -1), wrapping, over the values the display supports
void step(Setting s, int d) {
    if (row_dimmed(s)) return;
    if (s == S_WINDOW) {  // the sizes' list, the current size counted where it falls
        uint32_t i = size_index(gs_.win_w, gs_.win_h);
        if (i == SIZE_COUNT) {  // a size of its own: the next / previous of the list by area
            const long area = static_cast<long>(gs_.win_w) * gs_.win_h;
            i = 0;
            while (i < SIZE_COUNT && static_cast<long>(SIZES[i].w) * SIZES[i].h < area) ++i;
            if (d < 0) i = i == 0 ? SIZE_COUNT - 1 : i - 1;
            else if (i == SIZE_COUNT) i = 0;
        } else {
            i = static_cast<uint32_t>((static_cast<int>(i) + d + static_cast<int>(SIZE_COUNT)) % static_cast<int>(SIZE_COUNT));
        }
        gs_.win_w = SIZES[i].w;
        gs_.win_h = SIZES[i].h;
        gs_.value[S_DISPLAY] = 0;  // (a size: the window mode)
        changed();
        return;
    }
    if (s == S_GPU) {  // Automatic, the devices in turn, the choice of a GPU not there now last; kept by name and UUID
        const std::vector<GpuEntry> e = gpu_entries();
        const size_t n = e.size();
        const size_t next = (gpu_index(e) + (d > 0 ? 1 : n - 1)) % n;
        gs_.gpu_name = e[next].name;
        gs_.gpu_uuid = e[next].uuid;
        changed();
        ask_check(1);
        return;
    }
    if (s == S_PRESET) {  // the presets in turn (from Custom: the first forward, the last back), every row under it set
        const int p = preset_of(gs_.value);
        preset_set(gs_.value, p >= PRESET_COUNT ? (d > 0 ? 0 : PRESET_COUNT - 1) : (p + d + PRESET_COUNT) % PRESET_COUNT);
        changed();
        return;
    }
    const int n = static_cast<int>(value_count(s));
    if (n <= 0) return;  // (the monitor row before GLFW is up: nothing to step through)
    int v = gs_.value[s];
    for (int i = 0; i < n; ++i) {  // (the next value the display supports)
        v = (v + d + n) % n;
        if (value_supported(s, v)) break;
    }
    if (v == gs_.value[s]) return;
    gs_.value[s] = v;
    changed();
    if (s == S_RENDERER) ask_check(2);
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

// orig: (none) — enhancement: page `p`'s rows shown (the Graphics page with Graphics: Original: the switch alone)
void rows_shown(int p) {
    const PageDef& pd = PAGES[p];
    int n = 0;
    for (int i = 0; i < pd.count; ++i) {
        if (p == P_GRAPHICS && gs_.value[S_GFX] == 0 && pd.def[i].s != S_GFX) continue;
#if defined(__APPLE__)
        if (pd.def[i].s == S_GPU) continue;  // (macOS: Metal's one renderer; no GPU row)
#endif
        gs_.shown[p][n++] = i;
    }
    gs_.shown_count[p] = n;
    gs_.top[p] = std::clamp(gs_.top[p], 0, std::max(0, n - VISIBLE));
}

// orig: (none) — enhancement: page `p`'s widget's rows for the window from its top (their names and helps; the values by slot)
void rows_write(int p) {
    const PageDef& pd = PAGES[p];
    rows_shown(p);
    uint32_t row = pd.rows;
    const int shown = std::min(VISIBLE, gs_.shown_count[p]);
    for (int i = 0; i < shown; ++i, row += 0x18) {
        const Row& r = pd.def[gs_.shown[p][gs_.top[p] + i]];
        const uint32_t vt = static_cast<uint32_t>(VALUE_FIRST + p * VISIBLE + i);
        sw(row, static_cast<uint32_t>(TEXT_FIRST + r.name));
        sw(row + 4, pd.steps + static_cast<uint32_t>(i));
        sw(row + 8, vt);  // (two values, both the value's text: cross steps the byte, graphics_setting_changed the setting)
        sw(row + 0xc, vt);
        sw(row + 0x10, 0);
        sw(row + 0x14, 0);
        sb(pd.steps + static_cast<uint32_t>(i), 0);
        sw(pd.row_help + static_cast<uint32_t>(i) * 4, static_cast<uint32_t>(TEXT_FIRST + r.help));
    }
    for (uint32_t i = 0; i < 0x18; i += 4) sw(row + i, 0);
}

// orig: (none) — enhancement: the setting of page `p`'s shown slot `slot` (S_COUNT: none)
Setting slot_setting(int p, int slot) {
    const int k = gs_.top[p] + slot;
    if (slot < 0 || k >= gs_.shown_count[p]) return S_COUNT;
    return PAGES[p].def[gs_.shown[p][k]].s;
}

// orig: (none) — enhancement: a row of page `p` stepped (the switch shows or hides the rows under it: changed)
void page_step(int, Setting s, int d) { step(s, d); }

// orig: (none) — enhancement: one of the two pages built from Camera's, its parent `parent`
void page_install(int p, uint32_t parent) {
    const PageDef& pd = PAGES[p];
    ee_copy(pd.page, CAMERA_PAGE, 0x84);
    ee_copy(pd.title, CAMERA_TITLE, 0x50);
    ee_copy(pd.rows_widget, CAMERA_SETTINGS, 0x50);
    ee_copy(pd.help_widget, OPTIONS_HELP, 0x50);
    sw(pd.title + 0x34, static_cast<uint32_t>(TEXT_FIRST + pd.title_text));
    gs_.top[p] = 0;
    gs_.prev_sel[p] = 0;
    rows_write(p);
    sw(pd.rows_widget + 0x34, pd.rows);
    sw(pd.rows_widget + 0x38, 0);
    sw(pd.rows_widget + 0x40, 0);
    // the help label: the focused widget's +0x40 (the settings widget's selection, mirrored) as
    // the index into its texts (flag 0x80); its box is the Options page's help box (slot 1)
    sw(pd.help_widget + 0x30, 0x80);
    sw(pd.help_widget + 0x34, pd.row_help);
    sw(pd.page + 0x38, parent);
    sw(pd.page + 0x40, pd.rows_widget);
    slot_replace(pd.page, CAMERA_TITLE, pd.title);
    slot_replace(pd.page, CAMERA_SETTINGS, pd.rows_widget);
    // the boxes (the menu mobys' animations): Camera's settings box holds 4 or 5 rows, ours are 10 shown: the
    // settings in the taller box of page 0x1b6678 (its slot 3), the help in the Options page's help box
    // (its slot 1), left of it (chosen by trying the game's boxes)
    sw(pd.page + 0xc, lwu(TALL_PAGE + 0xc));
    sw(pd.page + 4, lwu(OPTIONS_PAGE + 4));
    sw(pd.page + 0x44 + 4, pd.help_widget);
    sw(pd.page + 0x80, 0);
    gs_.installed = true;
}
}  // namespace

// orig: (none) — enhancement (graphics.h)
bool graphics_enhanced() { return gs_.live_enh; }

// orig: (none) — enhancement (graphics.h)
void graphics_set_enhanced_live(bool on) {
    if (on == gs_.live_enh) return;
    if (!on) {  // (the live values kept aside, every addition off)
        const Additions a = additions_now();
        static_assert(sizeof(Additions) == sizeof(gs_.stash), "the stash holds the switches");
        std::memcpy(gs_.stash, &a, sizeof a);
        additions_set(Additions{});
        gs_.live_enh = false;
        gs_.stash_ok = true;
        return;
    }
    if (gs_.stash_ok) {
        Additions a;
        std::memcpy(&a, gs_.stash, sizeof a);
        additions_set(a);
        gs_.live_enh = true;
        gs_.stash_ok = false;
    } else {
        additions_apply(gs_.value, true, false);  // (Original since the start: the player's rows)
    }
}

// orig: (none) — enhancement (graphics.h)
int graphics_live_preset() {
    int v[S_COUNT];
    std::memcpy(v, gs_.value, sizeof v);
    rows_from_live(v, additions_now());
    return preset_of(v);
}

// orig: (none) — enhancement (graphics.h)
void graphics_set_live_preset(int preset) {
    if (preset < 0 || preset >= PRESET_COUNT) return;
    int v[S_COUNT];
    std::memcpy(v, gs_.value, sizeof v);
    rows_from_live(v, additions_now());  // (the rows the preset does not set: as they are live)
    preset_set(v, preset);
    additions_apply(v, gs_.live_enh, false);
}

// orig: (none) — enhancement (graphics.h)
bool graphics_grid_menus() {
    graphics_load();
    return gs_.value[S_GRID_MENUS] != 0;
}

// orig: (none) — enhancement (graphics.h)
bool graphics_focus_pause() {
    graphics_load();
    return gs_.value[S_FOCUS_PAUSE] != 0;
}

// orig: (none) — enhancement (graphics.h)
int graphics_game_speed() {
    graphics_load();
    return SPEEDS[gs_.value[S_GAME_SPEED]];
}

// orig: (none) — enhancement (graphics.h)
bool graphics_fxaa() {
    static const char* const env = std::getenv("RAC1_FXAA");
    if (env != nullptr) return std::atoi(env) != 0;
    graphics_load();
    return gs_.value[S_FXAA] != 0;
}

// orig: (none) — enhancement (graphics.h)
void graphics_load() {
    if (gs_.loaded) return;
    gs_.loaded = true;
    if (!g_advanced_disabled) {
#if defined(__WIIU__)
        if (const char* w = std::getenv("RAC1_WIIU_WIDE"); w == nullptr || std::atoi(w) != 0) gs_.value[S_ASPECT] = 1;
        gs_.value[S_HUD] = gs_.value[S_ASPECT];
        if (const char* e = std::getenv("RAC1_WIIU_3D_SCALE"); e != nullptr && e[0] != 0)
            gs_.value[S_SCALE] = std::min(2, nearest(SCALES, static_cast<int>(std::atof(e) * 100.0f + 0.5f)));
#endif
        if (!prefs_read(prefs_path())) {
            prefs_migrate();
            gs_.renderer_auto = true;  // (a fresh file: `renderer auto`; State()'s S_RENDERER stays 0, the EE byte)
            gs_.dirty = true;
        }
#if defined(__WIIU__)
        gs_.value[S_SCALE] = std::min(gs_.value[S_SCALE], 2);
        gs_.value[S_ASPECT] = std::min(gs_.value[S_ASPECT], 1);
        gs_.value[S_HUD] = std::min(gs_.value[S_HUD], 1);
#endif
    }
    texture_mods::enable_details(!g_advanced_disabled && gs_.value[S_DETAIL_LAYERS] == 1);
    gs_.gpu_start_name = gs_.gpu_name;
    gs_.gpu_start_uuid = gs_.gpu_uuid;
    apply();
    values_to_ee();
    // (every enhancement off - the tests: the renderer's own switches, the testing variables', are what acts)
    if (g_advanced_disabled) gs_.live_enh = g_modern_shadows != 0 || g_point_shadows != 0 || g_ao != 0 || g_sun_rays != 0 || g_surface_detail != 0 || g_ambient_particles != 0 || g_grass != 0;
}

// orig: (none) — enhancement (graphics.h)
const GraphicsDisplay& graphics_display() {
    graphics_load();
    return gs_.display;
}
// orig: (none) — enhancement (graphics.h)
uint32_t graphics_display_serial() { return gs_.serial; }

// orig: (none) — enhancement (graphics.h)
void graphics_host_window(int w, int h, bool fullscreen) {
    gs_.host_fullscreen = fullscreen;
    gs_.out_w = w;  // (the Screen and HUD rows' values: value_supported)
    gs_.out_h = h;
    if (fullscreen || w < 320 || h < 240) return;
    if (w == gs_.win_w && h == gs_.win_h) return;
    gs_.win_w = w;  // (resized by hand: the current size)
    gs_.win_h = h;
    gs_.display.window_w = w;
    gs_.display.window_h = h;
    if (!g_advanced_disabled) gs_.dirty = true;
}

// orig: (none) — enhancement (graphics.h)
float graphics_render_scale() {
    if (gs_.scale_override > 0) return static_cast<float>(gs_.scale_override) / 100.0f;
    return static_cast<float>(SCALES[gs_.value[S_SCALE]]) / 100.0f;
}
// orig: (none) — enhancement (graphics.h)
void graphics_set_render_scale_percent(int pct) { gs_.scale_override = std::clamp(pct, 25, 400); }

namespace {
void restart_page_build();
}
// orig: (none) — the pages' host side of one pause menu, as controls_menu_state (controls.cpp)
void graphics_menu_state(std::any* out, const std::any* in) {
    PageState& here = gs_;
    if (out != nullptr) *out = here;
    const PageState* const s = in != nullptr ? std::any_cast<PageState>(in) : nullptr;
    here = s != nullptr ? *s : PageState{};
}
// orig: (none) — enhancement (graphics.h)
uint32_t graphics_page_install(uint32_t parent) {
    graphics_load();
    values_to_ee();
    page_install(P_DISPLAY, parent);
    page_install(P_GRAPHICS, parent);
    restart_page_build();
    return PAGE;
}
// orig: (none) — enhancement (graphics.h)
uint32_t graphics_display_page() { return DPAGE; }

// Use the same help for the original widgets and the HD presentation, including
// the explanation for a choice that is currently unavailable.
static std::string graphics_label(int32_t key) {
    const auto lang = std::min(pages_language(), 5u);
    if (key == T_GRID_MENUS || key == H_GRID_MENUS) return GRID_TEXTS[lang][key == H_GRID_MENUS];
    if (key == H_FUR && !fur::available()) return FUR_NOT_HERE[lang];
    if (key == T_FUR || key == H_FUR) return FUR_TEXTS[lang][key == H_FUR];
    if (key == T_PIXEL || key == H_PIXEL) return PIXEL_TEXTS[lang][key == H_PIXEL];
    if (key == T_FXAA || key == H_FXAA) return FXAA_TEXTS[lang][key == H_FXAA];
    if (key == T_SPEED || key == H_SPEED) return SPEED_TEXTS[lang][key == H_SPEED];
    if (key == T_FOCUS || key == H_FOCUS) return FOCUS_TEXTS[lang][key == H_FOCUS];
    if (key == T_WATER || key == H_WATER) return WATER_TEXTS[lang][key == H_WATER];
    if (key == T_DETAIL || key == H_DETAIL) return DETAIL_TEXTS[lang][key == H_DETAIL];
    if (key == H_RENDERER) return renderer_help();
    if (key == H_GPU) return gpu_help();
    const auto light = LIGHT_ORIGINAL_TEXTS[lang < 3 ? 0 : lang - 2];
    if (key == H_LIGHTING && gs_.value[S_LIGHTING] == LIGHTING_ORIGINAL) return light[0];
    if ((key == H_SHADOW_STR && row_dimmed(S_SHADOW_STR)) || (key == H_SHADOW_DIST && row_dimmed(S_SHADOW_DIST)) ||
        (key == H_DYN_SHADOWS && row_dimmed(S_DYN_SHADOWS)) || (key == H_SUN_RAYS && row_dimmed(S_SUN_RAYS))) return light[1];
    return texts()[key];
}

bool graphics_values_page(uint32_t page) { return page == DPAGE || page == PAGE || (page != 0 && page == skins_page()); }

GraphicsRows graphics_rows(uint32_t page) {
    GraphicsRows out;
    if (!graphics_values_page(page)) return out;
    if (page == skins_page()) return skins_rows();
    const int p = page == DPAGE ? P_DISPLAY : P_GRAPHICS;
    const auto& def = PAGES[p];
    out.widget = def.rows_widget;
    out.selected = lw(out.widget + 0x38);
    out.first = gs_.top[p];
    out.total = gs_.shown_count[p];
    out.title = texts()[def.title_text];
    for (int i = 0; i < VISIBLE && out.first + i < out.total; ++i) {
        const auto& r = def.def[gs_.shown[p][out.first + i]];
        GraphicsRows::Line line;
        line.label = graphics_label(r.name);
        line.value = value_text(r.s);
        line.dimmed = row_dimmed(r.s);
        line.progress = -1;
        switch (r.s) {
            case S_SCALE: case S_FOV: case S_LOD: case S_SHADOW_STR: case S_AO_STR:
                line.progress = 100 * gs_.value[r.s] / static_cast<int>(value_count(r.s) - 1);
                break;
            default: break;
        }
        if (i == out.selected) out.help = graphics_label(r.help);
        out.lines.push_back(std::move(line));
    }
    return out;
}

// orig: (none) — enhancement (graphics.h)
uint32_t graphics_text(int32_t id) {
    std::string s;
    int32_t slot = 0;  // (the string's)
    if (id >= RT_FIRST && id < RT_FIRST + RT_COUNT) {  // the restart popup's
        const char* const* rt = RESTART_TEXTS[texts() == TEXTS[1] ? 1 : texts() == TEXTS[2] ? 2 : texts() == TEXTS[3] ? 3 : 0];
        const int32_t k = id - RT_FIRST;
        const std::string what = rt[gs_.ask == 2 ? 4 : 3];
        if (k == RT_TITLE) s = rt[0];
        else if (k == RT_NOW) s = rt[1];
        else if (k == RT_LATER) s = rt[2];
        else if (k == RT_HELP_NOW) s = what + " " + rt[gs_.rp_pause ? 5 : 6];
        else s = what + " " + rt[gs_.rp_pause ? 5 : 7];  // (Later's help, the one shown first: the pause menu's warning too)
        const uint32_t at = R_STRINGS + R_OFFSETS[k];
        ee_put_text(at, s, R_OFFSETS[k + 1] - R_OFFSETS[k]);
        return at;
    }
    if (id == TEXT_FIRST + T_GRID_MENUS) {  // (its own place, GRID_NAME)
        ee_put_text(GRID_NAME, graphics_label(T_GRID_MENUS), 0x40);
        return GRID_NAME;
    }
    if (id == TEXT_FIRST + T_FUR || id == TEXT_FIRST + H_FUR) {  // (their own places too)
        const bool help = id == TEXT_FIRST + H_FUR;
        ee_put_text(help ? FUR_HELP : FUR_NAME, graphics_label(id - TEXT_FIRST), help ? STRING_SIZE : 0x60);
        return help ? FUR_HELP : FUR_NAME;
    }
    if (id == TEXT_FIRST + T_PIXEL || id == TEXT_FIRST + H_PIXEL) {  // (their own place, PIXEL_NAME)
        const bool help = id == TEXT_FIRST + H_PIXEL;
        ee_put_text(help ? PIXEL_HELP : PIXEL_NAME, graphics_label(id - TEXT_FIRST), help ? STRING_SIZE : 0x40);
        return help ? PIXEL_HELP : PIXEL_NAME;
    }
    if (id == TEXT_FIRST + T_FOCUS || id == TEXT_FIRST + H_FOCUS) {  // (as those)
        const bool help = id == TEXT_FIRST + H_FOCUS;
        ee_put_text(help ? FOCUS_HELP : FOCUS_NAME, graphics_label(id - TEXT_FIRST), help ? STRING_SIZE : 0x40);
        return help ? FOCUS_HELP : FOCUS_NAME;
    }
    if (id == TEXT_FIRST + T_SPEED || id == TEXT_FIRST + H_SPEED) {
        const bool help = id == TEXT_FIRST + H_SPEED;
        ee_put_text(help ? SPEED_HELP : SPEED_NAME, graphics_label(id - TEXT_FIRST), help ? STRING_SIZE : 0x40);
        return help ? SPEED_HELP : SPEED_NAME;
    }
    if (id == TEXT_FIRST + T_WATER || id == TEXT_FIRST + H_WATER) {  // (as those)
        const bool help = id == TEXT_FIRST + H_WATER;
        ee_put_text(help ? WATER_HELP : WATER_NAME, graphics_label(id - TEXT_FIRST), help ? STRING_SIZE : 0x40);
        return help ? WATER_HELP : WATER_NAME;
    }
    if (id == TEXT_FIRST + T_FXAA || id == TEXT_FIRST + H_FXAA) {
        const bool help = id == TEXT_FIRST + H_FXAA;
        ee_put_text(help ? FXAA_HELP : FXAA_NAME, graphics_label(id - TEXT_FIRST), help ? STRING_SIZE : 0x40);
        return help ? FXAA_HELP : FXAA_NAME;
    }
    if (id >= DETAIL_FIRST && id < DETAIL_FIRST + 4) {
        s = graphics_label(id - TEXT_FIRST);
        slot = VALUE_SLOT + PAGE_COUNT * VISIBLE + (id < DETAIL_FIRST + 2 ? id - DETAIL_FIRST : 2);
    } else if (id >= VALUE_FIRST && id < VALUE_FIRST + PAGE_COUNT * VISIBLE) {  // a shown row's value
        const int p = (id - VALUE_FIRST) / VISIBLE, i = (id - VALUE_FIRST) % VISIBLE;
        const Setting st = slot_setting(p, i);
        if (st != S_COUNT) s = value_text(st);
        slot = VALUE_SLOT + (id - VALUE_FIRST);
    } else {
        if (id < TEXT_FIRST || id >= TEXT_FIRST + T_COUNT) return 0;
        const int32_t k = id - TEXT_FIRST;
        if (k >= T_WINDOW && k <= T_CUSTOM) return 0;  // (a value word: never asked for, see string_slot)
        s = graphics_label(k);
        slot = string_slot(k);
    }
    const uint32_t at = STRINGS + static_cast<uint32_t>(slot) * STRING_SIZE;
    ee_put_text(at, s.c_str(), STRING_SIZE);
    return at;
}

uint32_t updates_page();
uint32_t updates_root_widget();
void update_menu_main_install();
// (exit_menu.cpp's)
void exit_menu_install();
void exit_menu_page_slot(uint32_t page);
uint32_t exit_menu_page();
uint32_t exit_menu_root_widget();
uint32_t exit_menu_slot();
uint32_t exit_menu_set();
bool mp_menu_is_page(uint32_t page);  // (mp_menu.cpp's)
bool mp_menu_slot_page(uint32_t page);
void mp_menu_main_install();
uint32_t mp_menu_start_page(uint32_t home);
void mp_menu_lobby_open();
void game_start_commit();  // (below)

// orig: (none) — enhancement (graphics.h)
void graphics_set_monitors(std::vector<std::string> names) {
    gs_.monitors = std::move(names);
    // the chosen monitor's name to its place in the host's list; not among them (or none chosen): the
    // first, and its name kept, so the row shows what the window is on
    int index = -1;
    if (!gs_.monitor_name.empty())
        for (size_t i = 0; i < gs_.monitors.size() && index < 0; ++i)
            if (gs_.monitors[i] == gs_.monitor_name) index = static_cast<int>(i);
    // (a name kept before two monitors of that name were told apart by their place, "Name (at x,y)": the first of them, #111)
    if (index < 0 && !gs_.monitor_name.empty())
        for (size_t i = 0; i < gs_.monitors.size() && index < 0; ++i)
            if (gs_.monitors[i].rfind(gs_.monitor_name + " (at ", 0) == 0) index = static_cast<int>(i);
    if (index >= 0) gs_.monitor_name = gs_.monitors[static_cast<size_t>(index)];
    if (index < 0) {
        const std::string wanted = gs_.monitor_name;
        index = gs_.monitors.empty() ? -1 : 0;
        gs_.monitor_name = index >= 0 ? gs_.monitors[0] : std::string();
        if (!wanted.empty())
            std::printf("[graphics] the monitor '%s' is not connected: '%s' used\n", wanted.c_str(), gs_.monitor_name.c_str());
    }
    gs_.value[S_MONITOR] = index;
    if (index >= 0) apply();  // (the host's window: the choice read from the preferences is in it)
}

// orig: (none) — enhancement (graphics.h)
void graphics_set_renderer_running(bool vulkan, RendererWhy why) {
    gs_.display.vulkan = vulkan;
    gs_.run_known = true;
    // (auto: the row's value is the renderer running - not written to the EE byte, which only the row's changes write)
    gs_.run_renderer = !vulkan ? 0 : vk::backend() == vk::Backend::kD3D12 ? 2 : 1;
    if (gs_.renderer_auto) gs_.value[S_RENDERER] = gs_.run_renderer;
    gs_.run_vulkan = vulkan;
    gs_.run_choice = gs_.renderer_seen = gs_.value[S_RENDERER];
    gs_.run_why = why;
    if (why == RendererWhy::kNone && gs_.run_renderer != gs_.value[S_RENDERER])  // (DirectX 12 chosen, Vulkan running: it could not start)
        gs_.run_why = std::getenv("RAC1_RENDERER") == nullptr && gs_.value[S_RENDERER] == 2 ? RendererWhy::kOther : RendererWhy::kEnv;
    if (gs_.safe) gs_.kept.begin(prefs_text(), {"window"});  // (the last of the start's own changes: from here on they are the player's)
}
// orig: (none) — enhancement: DirectX 12 asked for, by RAC1_RENDERER or by the Renderer row (the host, orig_main.cpp, which declares it:
// the headers of src/game are the generated code's fingerprint)
bool graphics_d3d12_chosen() {
    if (const char* env = std::getenv("RAC1_RENDERER")) return std::strcmp(env, "d3d12") == 0 || std::strcmp(env, "dx12") == 0;
    return !g_advanced_disabled && !gs_.renderer_auto && gs_.value[S_RENDERER] == 2;
}
// orig: (none) — enhancement (gpu_select.h)
void graphics_set_gpu_lister(std::vector<GraphicsGpu> (*fn)()) { gs_.gpu_lister = fn; }
// orig: (none) — enhancement (gpu_select.h)
const std::string& graphics_gpu_name() {
    graphics_load();
    return gs_.gpu_name;
}
// orig: (none) — enhancement (gpu_select.h)
const std::string& graphics_gpu_uuid() {
    graphics_load();
    return gs_.gpu_uuid;
}
// orig: (none) — enhancement (gpu_select.h)
void graphics_set_gpu_running(const std::string& name, bool vulkan) {
    gs_.run_gpu = name;
    gs_.run_gpu_vulkan = vulkan;
}
// orig: (none) — enhancement (gpu_select.h)
const std::string& graphics_gpu_running() { return gs_.run_gpu; }
// orig: (none) — enhancement (gpu_select.h)
bool graphics_gpu_running_vulkan() { return gs_.run_gpu_vulkan; }
// orig: (none) — enhancement (gpu_select.h)
std::vector<GraphicsGpu> graphics_gpu_list() {
    gpu_entries();  // (listed once)
    return gs_.gpus;
}
// orig: (none) — enhancement (gpu_select.h)
int graphics_gpu_selected() {
    const std::vector<GpuEntry> e = gpu_entries();
    const size_t i = gpu_index(e);
    if (i == 0) return -1;
    return e[i].missing ? -2 : static_cast<int>(i) - 1;
}
// orig: (none) — enhancement (gpu_select.h)
void graphics_gpu_choose(int index) {
    graphics_load();
    gpu_entries();
    if (index >= 0 && static_cast<size_t>(index) < gs_.gpus.size()) {
        gs_.gpu_name = gs_.gpus[static_cast<size_t>(index)].name;
        gs_.gpu_uuid = gs_.gpus[static_cast<size_t>(index)].uuid;
    } else if (index == -1) {
        gs_.gpu_name.clear();
        gs_.gpu_uuid.clear();
    }
    changed();
    ask_check(0);  // (the debug menu has its own Restart now button: no popup)
}
// orig: (none) — enhancement (gpu_select.h)
void graphics_request_restart() {
    gs_.restart_requested = true;
    if (!g_advanced_disabled && gs_.dirty) prefs_write();  // (the choice saved before the game closes)
}
// orig: (none) — enhancement (gpu_select.h)
bool graphics_take_restart() {
    if (!gs_.restart_requested) return false;
    gs_.restart_requested = false;
    return true;
}
// orig: (none) — enhancement (gpu_select.h)
void graphics_restart_failed() {
    gs_.restart_failed = true;
    if (gs_.ask == 0) gs_.ask = gs_.value[S_RENDERER] != gs_.run_choice ? 2 : 1;
}
// orig: (none) — enhancement (graphics.h)
void graphics_set_safe_mode() {
    graphics_load();  // (the preferences: the Renderer row's and the GPU row's choices are still shown)
    if (gs_.safe || g_advanced_disabled) return;
    gs_.safe = true;
    const State defaults;
    const int renderer = gs_.value[S_RENDERER];
    std::copy(std::begin(defaults.value), std::end(defaults.value), std::begin(gs_.value));
    gs_.value[S_RENDERER] = renderer;
    gs_.monitor_name.clear();
    gs_.win_w = 640;
    gs_.win_h = 480;
    texture_mods::enable_details(false);
    apply();
    values_to_ee();
}
bool graphics_safe_mode() { return gs_.safe; }

namespace {
// orig: (none) — enhancement: the 14 menu mobys `mobys` put on page `to`'s boxes at once (graphics_menu_back / _forward)
void boxes_hold(uint32_t to, uint32_t mobys) {
    // `to`'s boxes as the game leaves them: a page entered forward ends on its animations' last frame; a root page
    // (no parent: the menu's first page) is opened by its animations played back to their first frame
    const bool root = lwu(to + 0x38) == 0;
    for (uint32_t i = 0; i < 0xe; ++i) {
        const uint32_t m = lwu(mobys + i * 4);
        if (m == 0) continue;
        const uint32_t set = lwu(to + i * 4);
        const uint32_t seq = lwu(lwu(m + 0x24) + 0x48 + set * 4);
        moby_set_anim(m, set, root ? 0 : static_cast<int32_t>(lbu(seq + 0x10)) - 1);
        swc1(m + 0x58, root ? -1.0f : 1.0f);  // (held there: already at the end it plays to)
    }
}
}  // namespace

// orig: (none) — enhancement (graphics.h)
void graphics_menu_back(uint32_t cur, uint32_t to, uint32_t mobys) {
    if (cur == 0 || to == 0) return;
    // (the Updates button in slot 5 of the root page, when it is there: not with the enhancements off, where slot 5 is
    // the original's and the game's own code alone moves its moby)
    if (to == ROOT_PAGE && lwu(ROOT_PAGE + 0x44 + 5 * 4) == updates_root_widget() && lwu(mobys + 5 * 4) != 0) {
        const uint32_t m5 = lwu(mobys + 5 * 4);
        const uint32_t seq5 = lwu(lwu(m5 + 0x24) + 0x48 + 0x13 * 4);
        moby_set_anim(m5, 0x13, static_cast<int32_t>(lbu(seq5 + 0x10)) - 1);
        swc1(m5 + 0x58, -1.0f);
    }
    // (the Exit button in slot 7, as Updates' above: the pages it opens from keep the slot hidden)
    const uint32_t xs = exit_menu_slot();
    if (to == ROOT_PAGE && exit_menu_root_widget() != 0 && lwu(ROOT_PAGE + 0x44 + xs * 4) == exit_menu_root_widget() && lwu(mobys + xs * 4) != 0) {
        const uint32_t mx = lwu(mobys + xs * 4);
        const uint32_t seqx = lwu(lwu(mx + 0x24) + 0x48 + exit_menu_set() * 4);
        moby_set_anim(mx, exit_menu_set(), static_cast<int32_t>(lbu(seqx + 0x10)) - 1);
        swc1(mx + 0x58, -1.0f);
    }
    if (cur != PAGE && cur != DPAGE && cur != RPAGE && cur != POP_PAGE && cur != POP2_PAGE && cur != advanced_page() && cur != options_ui::gameplay_page && cur != controls_page() && cur != language_page() && cur != mods_page() && cur != skins_page() && cur != bug_fixes_page() && cur != update_notice_page() && cur != updates_page() &&
        cur != exit_menu_page() && !mp_menu_is_page(cur) && !(mp_menu_slot_page(cur) && mp_menu_is_page(to))) return;
    boxes_hold(to, mobys);
}

// orig: (none) — enhancement (graphics.h)
void graphics_menu_forward(uint32_t cur, uint32_t to, uint32_t mobys) {
    // (our windows on the same boxes: the pages opened from one another, and the slot page opened again by the last choice)
    const bool ours = cur == POP_PAGE || cur == POP2_PAGE || mp_menu_is_page(cur);
    if (ours && (to == POP2_PAGE || mp_menu_is_page(to) || mp_menu_slot_page(to) || (to != 0 && to == g_start.page))) boxes_hold(to, mobys);
}

// orig: (none) — enhancement (graphics.h)
int32_t graphics_title_text() { return TEXT_FIRST + T_GRAPHICS; }
// orig: (none) — enhancement (graphics.h)
int32_t graphics_help_text() { return TEXT_FIRST + T_OPTIONS_HELP; }
// orig: (none) — enhancement (graphics.h)
int32_t graphics_display_title_text() { return TEXT_FIRST + T_DISPLAY_PAGE; }
// orig: (none) — enhancement (graphics.h)
int32_t graphics_display_help_text() { return TEXT_FIRST + H_DISPLAY_PAGE; }

// orig: (none) — enhancement (graphics.h)
bool graphics_setting_changed(uint32_t byte) {
    for (int p = 0; p < PAGE_COUNT; ++p) {
        const uint32_t steps = PAGES[p].steps;
        if (byte < steps || byte >= steps + static_cast<uint32_t>(VISIBLE)) continue;
        sb(byte, 0);
        const Setting s = slot_setting(p, static_cast<int>(byte - steps));
        if (s != S_COUNT) page_step(p, s, 1);
        return true;
    }
    return false;
}

// orig: (none) — enhancement (graphics.h)
bool graphics_settings_dpad(uint32_t w, uint32_t e, uint32_t pressed) {
    int p = 0;
    while (p < PAGE_COUNT && PAGES[p].rows_widget != w) ++p;
    if (p == PAGE_COUNT) return false;
    // the window moved when up / down go past its ends (the widget stops there: its rows end), as the Controls page
    int sel = lw(w + 0x38);
    if ((pressed & 0x4000u) != 0 && gs_.prev_sel[p] == VISIBLE - 1 && sel == VISIBLE - 1 && gs_.top[p] + VISIBLE < gs_.shown_count[p]) {
        ++gs_.top[p];
        rows_write(p);
        moby_sound_start(1, 0x11, lwu(w + 0x14));
    } else if ((pressed & 0x1000u) != 0 && gs_.prev_sel[p] == 0 && sel == 0 && gs_.top[p] > 0) {
        --gs_.top[p];
        rows_write(p);
        moby_sound_start(1, 0x11, lwu(w + 0x14));
    }
    sel = lw(w + 0x38);
    gs_.prev_sel[p] = sel;
    sw(w + 0x40, static_cast<uint32_t>(sel));  // (the help label's index)
    if ((pressed & 0xa000u) == 0) return false;
    const uint32_t b = lwu(e + 4), steps = PAGES[p].steps;
    if (b >= steps && b < steps + static_cast<uint32_t>(VISIBLE)) {
        const Setting s = slot_setting(p, static_cast<int>(b - steps));
        if (s == S_COUNT) return false;
        page_step(p, s, (pressed & 0x8000u) != 0 ? -1 : 1);
        return true;
    }
    return false;
}

// orig: (none) — enhancement: row `i` of settings widget `w` drawn greyed (one of our pages' rows that does nothing now: row_dimmed);
// false for any other widget (the game's own pages drawn as they are). Declared in pause_menu_options.cpp.
//
bool graphics_row_dimmed(uint32_t w, int32_t i) {
    for (int p = 0; p < PAGE_COUNT; ++p)
        if (PAGES[p].rows_widget == w) {
            const Setting s = slot_setting(p, i);
            return s != S_COUNT && row_dimmed(s);
        }
    return false;
}

// orig: (none) — enhancement (graphics.h)
void graphics_mips_apply() {
    if (!g_advanced_disabled) mips_apply();
}

// orig: (none) — enhancement (graphics.h)
void graphics_frame() {
    if (g_advanced_disabled) return;
    // the debug menu's texture toggles: both set the same way, the row follows
    if ((g_mrp_world_mip != gs_.mips_seen[0] || g_mrp_moby_mip != gs_.mips_seen[1]) && g_mrp_world_mip == g_mrp_moby_mip) {
        gs_.value[S_MIPS] = g_mrp_world_mip != 0 ? 0 : 1;
        gs_.mips_seen[0] = g_mrp_world_mip;
        gs_.mips_seen[1] = g_mrp_moby_mip;
        values_to_ee();
        gs_.dirty = true;
    }
    if (gs_.dirty) prefs_write();
}

// orig: (none) — enhancement (graphics.h)
void graphics_take_live() {
    if (g_advanced_disabled) return;
    int* v = gs_.value;
    v[S_GFX] = gs_.live_enh ? 1 : 0;
    // the rows from the live values: Enhanced's, or those kept aside by the live Original (none kept: Original since the start,
    // the rows as they are)
    if (gs_.live_enh) {
        rows_from_live(v, additions_now());
    } else if (gs_.stash_ok) {
        Additions a;
        std::memcpy(&a, gs_.stash, sizeof a);
        rows_from_live(v, a);
    }
    changed();
}

// --- the main menu -------------------------------------------------------------------------------

namespace {
// orig: (none) — enhancement: one of New Game's windows built at `page` from the boot module's copy of the pause menu's
// Options page `opt`: its title (text `title_text`), help label, picture and list (its blocks at page + 0x90 / + 0x130 /
// + 0x180 / + 0xe0, as both windows lay them out), the `n` entries copied from `entry` (the root's New Game entry) with
// action `action` to page `to` (0: the entry's own, New Game's), the names, helps and pictures given; its parent `parent`
void window_build(uint32_t page, uint32_t opt, int32_t title_text, uint32_t entries, uint32_t helps, uint32_t pictures, uint32_t n,
                  const int32_t* names, const int32_t* help_texts, const uint32_t* pics, uint32_t entry, uint32_t action, uint32_t to,
                  uint32_t parent) {
    const uint32_t title = lwu(opt + 0x44), label = lwu(opt + 0x48), picture = lwu(opt + 0x4c), list = lwu(opt + 0x50);
    const uint32_t ptitle = page + 0x90, plist = page + 0xe0, plabel = page + 0x130, ppicture = page + 0x180;
    ee_copy(page, opt, 0x84);
    ee_copy(ptitle, title, 0x50);
    ee_copy(plabel, label, 0x50);
    ee_copy(ppicture, picture, 0x50);
    ee_copy(plist, list, 0x50);
    sw(ptitle + 0x34, static_cast<uint32_t>(title_text));
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t e = entries + i * 0xc;
        ee_copy(e, entry, 0xc);
        sh(e, static_cast<uint32_t>(TEXT_FIRST + names[i]));
        if (to != 0) {
            sh(e + 2, action);
            sw(e + 4, to);
        }
        sh(e + 0xa, 0);
        sw(helps + i * 4, static_cast<uint32_t>(TEXT_FIRST + help_texts[i]));
        sw(pictures + i * 8, PICTURE_SECTOR + pics[i]);
        sw(pictures + i * 8 + 4, 1);
    }
    for (uint32_t i = 0; i < 0xc; i += 4) sw(entries + n * 0xc + i, 0);
    sw(helps + n * 4, 0);
    sw(plist + 0x34, entries);
    sw(plist + 0x40, 0);  // (the first entry selected: Original, Current)
    sw(plist + 0x38, 0);
    sw(plist + 0x3c, 0);
    sw(plabel + 0x34, helps);
    sw(ppicture + 0x30, pictures);
    sw(page + 0x38, parent);
    sw(page + 0x40, plist);
    slot_replace(page, title, ptitle);
    slot_replace(page, label, plabel);
    slot_replace(page, picture, ppicture);
    slot_replace(page, list, plist);
    sw(page + 5 * 4, 0x13);  // (slot 5: the root page's Updates button, held as the root leaves it)
    sw(page + 0x80, 0);
}
static_assert(POP_TITLE == POP_PAGE + 0x90 && POP_LIST == POP_PAGE + 0xe0 && POP_LABEL == POP_PAGE + 0x130 && POP_PICTURE == POP_PAGE + 0x180 &&
                  POP2_TITLE == POP2_PAGE + 0x90 && POP2_LIST == POP2_PAGE + 0xe0 && POP2_LABEL == POP2_PAGE + 0x130 && POP2_PICTURE == POP2_PAGE + 0x180,
              "New Game's windows lay out their widgets alike");

// orig: (none) — enhancement: the restart popup (Restart now, Later) built, a copy of Options' page whose parent is the Display page's
// parent (both entries lead there, as Back from the Display page does: Restart now's action is the choice hook's,
// graphics_restart_choice), Later selected first
void restart_page_build() {
    if (g_advanced_disabled) return;
    const uint32_t opt = OPTIONS_PAGE;
    const uint32_t entry = lwu(lwu(opt + 0x50) + 0x34);  // (an entry of Options' list: the flags to copy)
    static constexpr int32_t NAMES[] = {RT_FIRST + RT_NOW - TEXT_FIRST, RT_FIRST + RT_LATER - TEXT_FIRST};
    static constexpr int32_t HELPS[] = {RT_FIRST + RT_HELP_NOW - TEXT_FIRST, RT_FIRST + RT_HELP_LATER - TEXT_FIRST};
    static constexpr uint32_t PICS[] = {PIC_GFX, PIC_GFX};
    window_build(RPAGE, opt, RT_FIRST + RT_TITLE, R_ENTRIES, R_HELP, R_PICTURES, 2, NAMES, HELPS, PICS, entry, 3, lwu(DPAGE + 0x38), lwu(DPAGE + 0x38));  // (Later and Back: where Back from the Display page goes)
    sw(RPAGE + 5 * 4, lwu(DPAGE + 5 * 4));  // (slot 5: as the Display page holds it)
    sw(RLIST + 0x40, 1);
    gs_.rp_built = true;
}
}  // namespace

// orig: (none) — enhancement: the Display page's settings widget `w` focused in the menu `ms` (its state block), before its exit keys
// (menu_settings_update, pause_menu_options.cpp; declared there: the headers of src/game are the generated code's fingerprint): Back
// (triangle) or Start / Select / L1 (the menu closing) pressed with a GPU or Renderer change the running game does not have, asked
// for once since the last change: the press is taken and the restart popup opened instead (its Later leaves the page as Back does)
bool graphics_leave_ask(uint32_t w, uint32_t ms) {
    if (!gs_.ask_due || !gs_.rp_built || g_advanced_disabled || w != DROWS_WIDGET) return false;
    const uint32_t pressed = lwu(0x0013c940u + 0x1c4);  // (pad 1, as the exit keys read it)
    const bool exits = ((pressed & 0xd00u) != 0 && lw(ms + 0x124) == 0) || (pressed & 0x10u) != 0;
    if (!exits || lwu(ms + 8) != 0) return false;
    // (still different from what the game started with: a row set back before leaving asks nothing)
    const bool gpu = gs_.gpu_name != gs_.gpu_start_name || gs_.gpu_uuid != gs_.gpu_start_uuid;
#if !defined(__APPLE__)
    const bool renderer = gs_.run_known && gs_.value[S_RENDERER] != gs_.run_choice && gs_.value[S_RENDERER] != gs_.run_renderer;  // (not for the one running already, a fallback now chosen)
#else
    const bool renderer = false;
#endif
    gs_.ask_due = false;
    if (!gpu && !renderer) return false;
    gs_.ask = gpu ? 1 : 2;
    gs_.rp_pause = ovl_reloc_level() != OVL_FRONT;  // (the pause menu: progress since the last save is lost)
    sw(RLIST + 0x40, 1);  // (Later selected: a stray Cross loses nothing)
    sw(ms + 8, RPAGE);
    std::printf("[restart] popup: restart to use the %s (%s)\n", gs_.ask == 2 ? "renderer" : "GPU", gs_.rp_pause ? "pause menu: progress since the last save is lost" : "main menu");
    return true;
}

// orig: (none) — enhancement: the list `w` runs its entry's action 3 (pause_menu.cpp, the list's update; declared there): the restart
// popup's Restart now asks the host to close the game and start it again; true for our list
bool graphics_restart_choice(uint32_t w) {
    if (w != RLIST) return false;
    if (lw(w + 0x40) == 0) {
        std::printf("[restart] Restart Now chosen\n");
        graphics_request_restart();
    }
    return true;
}

// orig: (none) — enhancement (graphics.h)
void graphics_main_menu_install() {
    if (g_advanced_disabled) return;
    graphics_load();
    // the two windows: the pause menu's Options page (its copy in the boot module), our lists, helps, pictures. The root's New
    // Game opens the game's slot page as the original does; the windows come once its slot is chosen (game_start_ask), which
    // gives them the page before and the one after
    const uint32_t opt = OPTIONS_PAGE;
    ee_copy(NG_ENTRY, lwu(ROOT_NEW_GAME + 0x34), 0x18);
    const uint32_t ng = NG_ENTRY;
    g_start = {};
    // 1. the mode (Original, Modern), each entry to the second window (action 3)
    static constexpr int32_t MODE_NAMES[] = {T_MODE_ORIGINAL, T_MODE_MODERN};
    static constexpr int32_t MODE_HELPS[] = {H_MODE_ORIGINAL, H_MODE_MODERN};
    static constexpr uint32_t MODE_PICS[] = {PIC_ORIGINAL, PIC_MODERN};
    window_build(POP_PAGE, opt, TEXT_NEW_GAME, POP_ENTRIES, POP_HELP, POP_PICTURES, 2, MODE_NAMES, MODE_HELPS, MODE_PICS, ng, 3, POP2_PAGE, ROOT_PAGE);
    // 2. the graphics preset (Current, Original, Low, Medium, High), each entry to the page after (action 3)
    static constexpr int32_t PRESET_NAMES[] = {T_NG_CURRENT, T_NG_ORIGINAL, T_NG_LOW, T_NG_MEDIUM, T_NG_HIGH};
    static constexpr int32_t PRESET_HELPS[] = {H_NG_CURRENT, H_NG_ORIGINAL, H_NG_LOW, H_NG_MEDIUM, H_NG_HIGH};
    static constexpr uint32_t PRESET_PICS[] = {PIC_GFX, PIC_ORIGINAL, PIC_GFX, PIC_GFX, PIC_GFX};
    window_build(POP2_PAGE, opt, TEXT_FIRST + T_GRAPHICS, POP2_ENTRIES, POP2_HELP, POP2_PICTURES, 5, PRESET_NAMES, PRESET_HELPS, PRESET_PICS, ng, 3, ROOT_PAGE, POP_PAGE);
#if defined(__WIIU__)
#if !defined(__WIIU__)  // (the Wii U: no updates from the game)
    update_menu_main_install();
#endif
#else
    update_menu_main_install();
#endif
    exit_menu_install();  // (the main menu's Exit, below Updates)
    exit_menu_page_slot(POP_PAGE);
    exit_menu_page_slot(POP2_PAGE);
    if (const uint32_t slots = lwu(NG_ENTRY + 4); lhu(NG_ENTRY + 2) == 4 && slots != 0) {  // (the slot page: opened from the root itself)
        sw(slots + 5 * 4, 0x13);
        exit_menu_page_slot(slots);
    }
    mp_menu_main_install();  // (the Multiplayer button and its pages: mp_menu.cpp)
}

// orig: (none) — enhancement (graphics.h)
void graphics_main_options_entries(uint32_t w) {
    if (g_advanced_disabled) return;
    const uint32_t src = lwu(w + 0x34);
    if (src == 0 || src == MAIN_ENTRIES) return;
    uint32_t n = 0;
    while (n < 5 && lh(src + n * 0xc) != 0) ++n;  // (it has two)
    ee_copy(MAIN_ENTRIES, src, n * 0xc);
    language_main_entries(MAIN_ENTRIES, n);  // (the game's Language entry: our Language page)
    uint32_t d = MAIN_ENTRIES + n * 0xc;
    const uint32_t gp = PAGE, ap = advanced_main_page();  // (Advanced: the global rows, when there are any)
    const struct { int32_t text; uint32_t page; } ours[] = {{TEXT_FIRST + T_DISPLAY_PAGE, DPAGE}, {TEXT_FIRST + T_GRAPHICS, gp}, {controls_title_text(), controls_page()}, {options_ui::gameplay_text(), options_ui::gameplay_page}, {skins_title_text(), skins_page()}, {advanced_title_text(), ap}, {options_ui::updates_text(), updates_page()}, {bug_fixes_title_text(), bug_fixes_page()}, {mods_title_text(), mods_page()}};
    for (const auto& o : ours) {
        if (!options_ui::enabled() && (o.page == options_ui::gameplay_page || o.text == options_ui::updates_text())) continue;
        if (o.page == 0) continue;
#if defined(__WIIU__)
        if (o.page == gp || o.page == updates_page()) continue;  // (what Graphics switches is the PC renderers'; no updates from the game)
#endif
        sh(d, static_cast<uint32_t>(o.text));
        sh(d + 2, 3);  // action 3: the page +4
        sw(d + 4, o.page);
        sw(d + 8, 0);
        d += 0xc;
    }
    for (uint32_t i = 0; i < 0xc; i += 4) sw(d + i, 0);
    sw(w + 0x34, MAIN_ENTRIES);
}

// orig: (none) — enhancement (graphics.h): the preset window's choice (the list `w`'s action 3): the last one
// before the game starts, or before its lobby
void graphics_new_game_choice(uint32_t w) {
#if defined(__WIIU__)
    if (w != POP_LIST || g_start.page == 0) return;  // (the mode's window alone: the presets are the PC renderers')
#else
    if (w != POP2_LIST || g_start.page == 0) return;
#endif
    if (g_start.players) mp_menu_lobby_open();
    else game_start_commit();
}

namespace {
// orig: (none) — enhancement: the two windows' choices applied, as the new game starts
void new_game_apply() {
    // the first window's choice (its list keeps its selection), then the second's
    const uint32_t mode = lw(POP_LIST + 0x40) == 1 ? GAME_MODE_MODERN : GAME_MODE_ORIGINAL;
#if defined(__WIIU__)
    // (the Wii U: the mode also sets the picture's shape, as before the two windows - Original 4:3 and its HUD, Modern 16:9)
    gs_.value[S_ASPECT] = gs_.value[S_HUD] = mode == GAME_MODE_MODERN ? 1 : 0;
    changed();
#endif
    const int32_t preset = lw(POP2_LIST + 0x40);  // 0 Current, 1 Original, 2..4 Low, Medium, High
    // the Graphics page alone: Current leaves it as it is, Original is Graphics Original (the rows under it kept), Low /
    // Medium / High Graphics Enhanced at that preset. The Display page is never touched
    if (preset == 1) {
        gs_.value[S_GFX] = 0;
        changed();
    } else if (preset >= 2 && preset <= 4) {
        gs_.value[S_GFX] = 1;
        preset_set(gs_.value, preset - 2);
        changed();
    }
    advanced_apply_mode(mode);
    static constexpr const char* PRESETS_NAMED[] = {"Current", "Original", "Low", "Medium", "High"};
    std::printf("[graphics] new game: %s mode, graphics %s\n", mode == GAME_MODE_ORIGINAL ? "Original" : "Modern",
                PRESETS_NAMED[preset >= 0 && preset <= 4 ? preset : 0]);
}

}  // namespace

// orig: (none) — enhancement: the slot page's slot is chosen (save_menus.cpp: `what` 0 a new game, 1 one without a save, 2 a
// save loaded): true when pages of ours open first (the main menu's alone): New Game's two windows, then the lobby of a game
// opened online (mp_menu.cpp). The last choice opens the slot page again, where game_start_go runs what was asked
bool game_start_ask(int32_t what) {
    if (g_advanced_disabled || ovl_reloc_level() != OVL_FRONT) return false;
    const uint32_t ms = OV(0x001b9cf0u), page = lwu(ms + 4);
    const uint32_t players = mp_menu_start_page(page);
    if (what == 2 && players == 0) return false;
    g_start = {page, what, players != 0, false};
    if (what != 2) {
        sw(POP_PAGE + 0x38, page);
        for (uint32_t i = 0; i < 5; ++i) sw(POP2_ENTRIES + i * 0xc + 4, players != 0 ? players : page);
#if defined(__WIIU__)
        for (uint32_t i = 0; i < 2; ++i) sw(POP_ENTRIES + i * 0xc + 4, players != 0 ? players : page);  // (graphics_new_game_choice)
#endif
    }
    if (what == 2) mp_menu_lobby_open();
    sw(ms + 8, what == 2 ? players : static_cast<uint32_t>(POP_PAGE));
    return true;
}
// orig: (none) — enhancement: the last choice made: the slot page, opened next, starts the game
void game_start_commit() { g_start.go = g_start.page != 0; }
// orig: (none) — enhancement: the save the pages are for (0..4), -1 a new game
int32_t game_start_save() { return g_start.what == 2 ? lw(0x0015ee34) : -1; }
// orig: (none) — enhancement: the level it starts on: the save's, from its summary (save_menus.cpp), a new game's 0
int32_t game_start_level() { return g_start.what == 2 ? lw(0x0013d290u + lwu(0x0015ee34) * 0x1c + 0x20) : 0; }
// orig: (none) — enhancement: true once, on the slot page, when the game asked (`what`) is to start now; New Game's windows'
// choices applied
bool game_start_go(int32_t what) {
    if (!g_start.go || g_start.what != what) return false;
    g_start.go = false;
    if (what != 2) new_game_apply();
    return true;
}
// orig: (none) — enhancement: the slot page left without starting it (the card gone)
void game_start_cancel() { g_start.go = false; }

}  // namespace rac1
