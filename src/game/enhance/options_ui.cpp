// Native Options and Controls. The original widgets still own the destination
// pages. Keep the table in disc order so its parallel help and picture arrays
// stay valid, and translate only the visual index.
#include <game/enhance/options_ui.hpp>
#include <game/enhance/ee_text.h>  // (the menus' strings as the PS2's bytes)
#include <host/menu_pointer.h>
#include <ui/atlas.h>
#include <game/enhance/advanced.h>
#include <game/enhance/controls.h>
#include <game/enhance/graphics.h>
#include <game/enhance/language.h>
#include <game/enhance/bug_fixes.h>
#include <game/enhance/mods_menu.h>
#include <game/enhance/skins_menu.h>
#include <game/enhance/voice_language.h>  // (pages_language)
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/pause_menu.h>
#include <algorithm>
#include <any>
#include <atomic>
#include <cstring>

namespace rac1 {
uint32_t exit_menu_page();
int32_t mp_menu_entry_text();  // (mp_menu.cpp)
void menu_model_box(uint32_t w, int32_t x, int32_t y, int32_t bw, int32_t bh);  // (pause_menu_draw.cpp)
}

namespace rac1::options_ui {
namespace {
constexpr uint16_t masks[][16] = {
#include "menu_icons.inc"
};
constexpr uint32_t blue = 0x80ffa888;
constexpr uint32_t cross = 0x40, back = 0x10, left = 0x8000, right = 0x2000, up = 0x1000, down = 0x4000;
constexpr int hub = -1, style = 1, buttons = 2, feedback = 4;
struct State {
    int section = hub, link = 0, row = 0, top = 0, fade = 0, flight = 0;
    bool first = true;
    int previous = hub;
    uint32_t question = 0;
    bool yes = false;
} ui;
// Only the existing quit and card widgets can own these two answers.
// Other pages also use Circle, for example to start without a save.
std::atomic<bool> keyboard_question{false};
bool question(uint32_t p) {
    if (!p) return false;
    const auto w = lwu(p + 0x40);
    const auto kind = w ? ovl_code_to_veldin(lwu(w)) : 0;
    return kind == 0x27c410 || kind == 0x27f700;
}
int extra = 0;
uint32_t options() {
    return ovl_reloc_level() == OVL_FRONT ? OV(0x001b8888) : OV(0x001b4950);
}
struct Entry {
    int index, icon;
};
// Multiplayer's icon came last, its tile stands before the game's own entries.
// Skins' came after it, and stands after Gameplay.
constexpr int skins_icon = 22;
constexpr int order(int icon) {
    return icon == 21 ? 31 : icon == skins_icon ? 13 : icon * 2;
}
struct Grid {
    Entry entries[max_entries]{};
    int count = 0, selected = 0;
    uint32_t list;
    explicit Grid(uint32_t w) : list(lwu(w + 0x34)) {
        for (int i = 0; i < max_entries && lh(list + i * 12); ++i) {
            uint32_t target = lwu(list + i * 12 + 4);
            const int id = lh(list + i * 12);
            // The common destinations use their icon order as display order.
            int icon = 4;  // Sound
            if (target == controls_page())
                icon = 0;
            else if (target == OV(0x001b5a60))
                icon = 1;
            else if (target == graphics_display_page())
                icon = 2;
            else if (id == graphics_title_text())
                icon = 3;
            else if (target == language_page())
                icon = 5;
            else if (id == gameplay_text())
                icon = 6;
            else if (target == advanced_page())
                icon = 7;
            else if (id == updates_text())
                icon = 8;
            else if (id == mp_menu_entry_text())
                icon = 21;
            else if (target == bug_fixes_page())
                icon = 14;
            else if (target == mods_page())
                icon = 15;
            else if (id == skins_title_text())
                icon = skins_icon;
            if (ovl_reloc_level() != OVL_FRONT) {
                if (target == OV(0x001b5308)) icon = 16;  // Subtitles
                if (target == OV(0x001b4bc0)) icon = 17;  // HelpDesk
                if (target == OV(0x001b56c8)) icon = 18;  // Save
                if (target == OV(0x001b5750)) icon = 19;  // Load
                if (target == OV(0x001b5be0)) icon = 20;  // Quit
            }
            int k = count++;
            while (k > 0 && order(entries[k - 1].icon) > order(icon)) {
                entries[k] = entries[k - 1];
                --k;
            }
            entries[k] = {i, icon};
        }
        for (int i = 0; i < count; ++i)
            if (entries[i].index == lw(w + 0x40)) selected = i;
    }
};
const char* tr(const char* en, const char* fr, const char* de, const char* es, const char* it) {
    switch (pages_language()) {
        case 2:
            return fr;
        case 3:
            return de;
        case 4:
            return es;
        case 5:
            return it;
        default:
            return en;
    }
}
const char* section(int i) {
    switch (i) {
        case 0:
            return tr("Controller", "Manette", "Controller", "Mando", "Controller");
        case 1:
            return tr("Style", "Style", "Stil", "Estilo", "Stile");
        case 2:
            return tr("Buttons", "Touches", "Tasten", "Botones", "Tasti");
        case 3:
            return tr("Mouse", "Souris", "Maus", "Rat\x9cn", "Mouse");
        default:
            return tr("Feedback", "Vibrations", "Vibration", "Vibraci\x9cn", "Vibrazione");
    }
}
const char* tab(int i) {
    // The official words of R&C 3 / Deadlocked's Camera Mode (their short forms, 0xf2a); accents in the font's codes
    // (0x80..0xa7: the game's text_draw puts the mark over the letter).
    if (i == 0) return tr("Modern", "Moderne", "Modern", "Moderno", "Moderno");
    if (i == 1) return tr("Third Person", "3\x8dme personne", "Dritte Person", "Tercera persona", "3a persona");
    return tr("Lock-Strafe", "Verr. d\x8cpl.-lat\x8cral", "Erfassen Seitw.", "Fij. despl.-lateral", "Blocco spostamento");
}
int current() {
    return style_tab(setting(2));
}
#if defined(__WIIU__)
// (no mouse on the console: its page is not in the list, the four others spread over its height)
constexpr int kLinks = 4;
constexpr int link_section(int row) { return row < 3 ? row : row + 1; }
#endif
int rows(int section) {
    switch (section) {
        case hub:
#if defined(__WIIU__)
            return kLinks;
#else
            return 5;
#endif
        case 0:
            return 1;
        case style:
            return 1 + style_rows(current(), setting(2) == 2);
        case buttons:
            return 20;
        case 3:
            return 5;
        default:
            return setting(9) < 0 ? 1 : 2;
    }
}
void sound(uint32_t w, int id) {
    moby_sound_start(id, 0x11, lwu(w + 0x14));
}
void enter(int s) {
    ui.previous = ui.section;
    ui.section = s;
    ui.row = s == hub ? ui.link : 0;
    ui.top = 0;
    ui.fade = 0;
    ui.flight = 12;
}
void change_style(int dir) {
    int next = (current() + dir + 3) % 3;
    int v = style_aiming(next);
    setting(2, v - setting(2));
    ui.row = 0;
}
// The Style page's rows (after the tabs' own, 0), by tab.
enum class Choice { Move, View, Distance, Side, Height, Buttons, Speed, UpDown, LeftRight, Assist };
Choice choice(int row) {
    if (current() != 2) {  // (the Side Offset is the shoulder view's: centred has none)
        constexpr Choice modern[] = {Choice::Move, Choice::View, Choice::Distance, Choice::Side, Choice::Height};
        return modern[std::clamp(setting(2) == 2 && row > 3 ? row : row - 1, 0, 4)];
    }
    constexpr Choice lock[] = {Choice::Buttons, Choice::Speed, Choice::UpDown, Choice::LeftRight, Choice::Assist, Choice::Move};
    return lock[std::clamp(row - 1, 0, 5)];
}
void change_choice(int row, int dir) {
    switch (choice(row)) {
        case Choice::Move:
            // Original (0) disables modern aiming in the original preference
            // handler. Do not silently leave a tab while changing its movement.
            if (setting(2) != 0) dir = setting(3) == 1 ? 1 : -1;
            setting(3, dir);
            break;
        case Choice::View:
            setting(2, setting(2) == 1 ? 1 : -1);
            break;
        case Choice::Distance:
            setting(26, dir);
            break;
        case Choice::Side:
            setting(27, dir);
            break;
        case Choice::Height:
            setting(25, dir);
            break;
        case Choice::Buttons:
            setting(20, 1);
            break;
        case Choice::Speed: {  // 0..64 as the later games', by fours
            const int v = setting(21);
            setting(21, (dir > 0 ? (v / 4 + 1) * 4 : (v - 1) / 4 * 4) - v);
            break;
        }
        case Choice::UpDown:
            setting(22, 1);
            break;
        case Choice::LeftRight:
            setting(23, 1);
            break;
        case Choice::Assist:
            setting(24, 1);
            break;
    }
}
void controls(uint32_t ms, uint32_t w, uint32_t pad) {
    if (poll()) return;
    if (ui.flight) {
        --ui.flight;
        if (ui.flight) return;
        ui.fade = 0;
    }
    if (pad & back) {
        if (ui.section == hub)
            sw(ms + 8, options());
        else {
            enter(hub);
            sound(w, 3);
        }
        return;
    }
    if (pad & 0x800) {
        if (!lw(ms + 0x124)) sw(ms + 0xc, 1);
        return;
    }
    if (ui.section == style && ((pad & 12) || (!ui.row && (pad & (left | right | cross))))) {
        change_style(pad & (left | 4) ? -1 : 1);
        sound(w, 1);
        ui.fade = 0;
        return;
    }
    int old = ui.row;
    ui.row = std::clamp(old + int(bool(pad & down)) - int(bool(pad & up)), 0, rows(ui.section) - 1);
    if (ui.row != old) {
        ui.top = std::clamp(ui.top, ui.row - 9, ui.row);
        ui.fade = 0;
        sound(w, 1);
        return;
    }
    if (!(pad & (left | right | cross))) return;
    int dir = (pad & left) ? -1 : 1;
    if (ui.section == hub) {
        if (!(pad & cross)) return;
        ui.link = ui.row;
#if defined(__WIIU__)
        enter(link_section(ui.link));
#else
        enter(ui.link);
#endif
        sound(w, 4);
        return;
    }
    if (ui.section == style) {
        change_choice(ui.row, dir);
    } else if (ui.section == feedback)
        setting(ui.row ? 9 : 6, dir);
    else
        step(ui.section, ui.row, dir, pad & cross);
    sound(w, 0);
}
}  // namespace
bool asking() { return keyboard_question.load(std::memory_order_relaxed); }

uint32_t answer(uint32_t ms, uint32_t keys) {
    if (!ui.question || ui.question != lwu(ms + 4) || !enabled()) return keys;
    // Keep the original result, card checks and page transitions. Only
    // translate a fresh accept edge, never repeat a held accept.
    const auto edge = lwu(0x13c940 + 0x1a4);
    if (keys & (back | 0xd00)) {
        ui.yes = false;
        return keys & (back | 0xd00);
    }
    if (!(edge & cross)) return 0;
    const bool yes = ui.yes;
    ui.yes = false;
    return yes ? 0x20 : back;
}
void end_answer() {
    ui.question = 0;
    ui.yes = false;
    keyboard_question = false;
}

uint32_t screen_answer(uint32_t key, uint32_t affirmative) {
    if (!key || !enabled()) {
        end_answer();
        menu_pointer::screen_frame();
        return lwu(0x13c940 + 0x1a4);
    }
    if (ui.question != key) {
        ui.question = key;
        ui.yes = false;
    }
    keyboard_question = true;
    menu_pointer::answer_frame(key, ui.yes);
    const auto edge = lwu(0x13c940 + 0x1a4);
    if (edge & back) return back;
    if (edge & cross) return ui.yes ? affirmative : back;
    if (edge & (up | down | left | right)) ui.yes = !ui.yes;
    return 0;
}

void reset() {
    keyboard_question = false;
    ui = {};
}
void resize(int w, int h) {
    extra = spread(w, h);
}
// Keep the game's normal animation path for all stock pages. On the final
// approach to a grid, fan the last projected boxes out to the new locations.
// The reverse transition converges before handing back to the original path.
static bool custom(uint32_t page) {
    if (page && page == skins_page()) return grid();
    return page && ((page == options() && grid()) || page == controls_page() || graphics_values_page(page));
}
static int transition(uint32_t ms) {
    if (lw(ms) != 1 || lwu(ms + 4)) return 0;
    bool from = custom(lwu(ms + 0xd0)), to = custom(lwu(ms + 8));
    int left = lw(ms + 0x14);
    if (from && to) return 1;
    if (to && left <= 6) return 2;
    if (from && left > 6) return 3;
    return 0;
}
bool active(uint32_t ms) {
    if (!enabled()) return false;
    uint32_t p = lwu(ms + 4);
    return custom(p) || question(p) || transition(ms);
}
bool update(uint32_t ms) {
    const uint32_t current = lwu(ms + 4);
    const bool ask = enabled() && question(current);
    keyboard_question.store(ask, std::memory_order_relaxed);
    if (!ask || ui.question != current) ui.yes = false;
    ui.question = ask ? current : 0;
    if (!active(ms) || !current) return false;
    uint32_t p = lwu(ms + 4), w = lwu(p + 0x40), pad = lwu(0x13c940 + 0x1c4);
    if (ui.fade < 60) ++ui.fade;
    if (ask) {
        const auto edge = lwu(0x13c940 + 0x1a4);
        if ((edge & (up | left | down | right)) && !(edge & (cross | back))) {
            ui.yes = !ui.yes;
            ui.fade = 0;
            sound(w, 1);
        }
        return false;
    }
    if (graphics_values_page(p)) {
        if (pad & (up | down | left | right | cross)) ui.fade = 0;
        return false;  // the existing settings widget handles every action
    }
    if (p == controls_page()) {
        controls(ms, w, pad);
        return true;
    }
    Grid g(w);
    if (!g.count) return false;
    if (ui.first) {
        ui.fade = 0;
        ui.first = false;
        sw(w + 0x40, g.entries[0].index);
        g.selected = 0;
    }
    if (pad & back) ui.first = true;
    if (pad & cross) ui.fade = 0;
    if (pad & (cross | back | 0xd00)) return false;  // original action, focus-out, sound and page flight
    int next = move(g.selected, g.count, pad);
    if (next != g.selected) {
        sw(w + 0x40, g.entries[next].index);
        sound(w, 1);
        ui.fade = 0;
    }
    return true;
}

// The mouse's side (src/game/enhance/menu_pointer.cpp): the row chosen on our pages (false: not ours), one chosen, a style.
bool pointer_chosen(uint32_t ms, uint32_t& owner, int32_t& index) {
    const uint32_t p = lwu(ms + 4);
    if (enabled() && question(p)) {
        owner = p;
        index = ui.yes ? 0 : 1;
        return true;
    }
    if (!enabled() || !custom(p) || graphics_values_page(p)) return false;
    owner = p;
    index = p == options() ? lw(lwu(p + 0x40) + 0x40) : ui.row;
    return true;
}
void pointer_choose(uint32_t ms, uint32_t owner, int32_t index) {
    const uint32_t p = lwu(ms + 4), w = lwu(p + 0x40);
    if (owner != p || (p == controls_page() && ui.flight)) return;
    if (question(p)) {
        ui.yes = index == 0;
        ui.fade = 0;
        sound(w, 1);
        return;
    }
    if (p == options())
        sw(w + 0x40, index);
    else
        ui.row = std::clamp(index, 0, rows(ui.section) - 1);
    ui.fade = 0;
    ui.first = false;
    sound(w, 1);
}
void pointer_style(uint32_t ms, int tab) {
    if (lwu(ms + 4) != controls_page() || ui.section != style || ui.flight) return;
    if (tab != current()) {
        change_style(tab - current());
        sound(lwu(controls_page() + 0x40), 1);
    }
    ui.row = 0;
    ui.fade = 0;
}

namespace {
int yoffset;
struct Surface {
    Box bounds;
    int pulse;
};
constexpr int max_panels = max_entries + 2;
Surface panels[max_panels];
int panel_count;
constexpr Box title_box{146, 16, 220, 48};
Box hint_box() {
    return ovl_reloc_level() == OVL_FRONT ? Box{112, 352, 288, 46} : Box{24, 352, 464, 46};
}
struct Layout {
    Box boxes[max_panels]{title_box, hint_box()};
    int count = 2;
    void add(Box b) {
        if (count < max_panels) boxes[count++] = b;
    }
};
Layout projected;

Layout layout(uint32_t page, int section) {
    Layout out;
    if (page == options()) {
        const auto w = lwu(page + 0x40);
        int n = w && lwu(w + 0x34) ? Grid(w).count : 0;
        // Front end builds its list at focus-in, after the flight.
        if (n < 5) n = 9 + (mods_page() != 0) + (skins_page() != 0);
        for (int i = 0; i < n; ++i) out.add(tile(i, n, extra));
    } else if (page == skins_page() && skins_preview()) {
        const Box card = skin_card(extra);
        out.add({card.x, card.y, card.w, 104});
        out.add(value_help(extra));
        out.add(skin_model(extra));
        out.add({card.x, card.y + 109, card.w, 104});
    } else if (graphics_values_page(page)) {
        out.add(value_list(extra));
        out.add(value_help(extra));
        out.add({373, 16, 104, 48});
    } else if (section == hub) {
        out.add({52 - extra, 96, 241 + extra, 224});
        out.add({305, 121, 155 + extra, 121});
        out.add({305, 248, 155 + extra, 47});
    } else if (section == style) {
        for (int i = 0; i < 3; ++i) {
            Box b = tile(i, 3, extra);
            b.y = 80;
            b.h = 52;
            out.add(b);
        }
        out.add(style_box(current(), extra, setting(2) == 2));
        out.add({144, current() == 2 ? 297 : 287, 224, 42});
    } else {
        int n = std::min(10, rows(section));
        int h = n * (n > 5 ? 19 : 34) + 24;
        out.add({30 - extra, 178 - h / 2, 452 + 2 * extra, h});
        if (section != feedback) out.add({30 - extra, 291, 452 + 2 * extra, 57});
        if (section == buttons) out.add({373, 16, 101, 48});
    }
    return out;
}
void rect(int x, int y, int w, int h, uint32_t c) {
    gs_flat_rect(x, y + yoffset, x + w, y + yoffset + h, c, 0);
}
// A box of the mouse's (src/host/menu_pointer.h): the options' list entry or the controls' row `index`.
void pointer_item(uint32_t page, int index, Box b, uint32_t action = 0) {
    menu_pointer::item_at(page, index, float(b.x), float(b.y + yoffset), float(b.w), float(b.h), action);
}
uint32_t ink(bool focus) {
    if (!focus) return blue;
    return menu_highlight_colour(ui.fade, -1, -1);
}
void panel(Box b, bool flash = false) {
    auto [x, y, w, h] = b;
    rect(x, y, w, h, 0x802b3333);
    rect(x + 1, y + 1, w - 2, h - 2, 0x8082aaab);
    rect(x + 2, y + 2, w - 4, h - 4, 0x80485f5f);
    rect(x + 4, y + 4, w - 8, h - 8, 0x801a1212);
    if (panel_count < max_panels) panels[panel_count++] = {{x + 4, y + yoffset + 4, w - 8, h - 8}, flash ? ui.fade : -1};
}
void icon(int id, int x, int y, bool focus, int scale = 1) {
    if (id < 0 || id >= int(sizeof(masks) / sizeof(*masks))) return;
    const uint32_t color = ink(focus);
    bool first = true;
    for (int j = 0; j < 16; ++j) {
        int mask = masks[id][j];
        for (int i = 0; i < 16;) {
            if (!(mask & (1 << i))) {
                ++i;
                continue;
            }
            int start = i++;
            while (i < 16 && (mask & (1 << i))) ++i;
            const int left = x + (start - 8) * scale, top = y + yoffset + (j - 8) * scale;
            const auto note = first ? ui_atlas::first(id, start, j) : ui_atlas::continuation;
            gs_flat_rect(left, top, left + (i - start) * scale, top + scale, ui_atlas::ink(color, note), 0);
            first = false;
        }
    }
}
void text(int x, int y, int width, const std::string& str, bool focus = false, bool big = false, bool dim = false, bool align_left = false) {
    if (str.empty()) return;
    uint32_t addr = ee_stack_alloc(0x200);
    std::string s = str.substr(0, 511);
    ee_put_text(addr, s, 0x200);
    int n = static_cast<int>(std::strlen(s.c_str()));
    if (big && text_width_big(addr, -1) > width) big = false;
    if (text_width_small(addr, -1) > width) {
        // Device names are supplied by the OS and can be arbitrarily long.
        while (n > 3 && text_width_small(addr, -1) > width) {
            --n;
            s.resize(static_cast<size_t>(n - 3));
            s += "...";
            ee_put_text(addr, s, 0x200);
        }
    }
    if (n > 0) {
        if (align_left) x += text_width_small(addr, -1) / 2;
        auto print = big ? text_centered : text_centered_small;
        int top = y + yoffset - (big ? 9 : 7);
        print(x + 1, top + 1, 0x80000000, addr, -1);
        print(x, top, dim ? (focus ? 0x80509696u : 0x80797979u) : ink(focus), addr, -1);
    }
    ee_stack_free(0x200);
}
// Two lines for localised captions when the actual game font needs them.
void caption_text(int cx, int cy, int width, const std::string& label, bool focused) {
    auto split = label.find(' ');
    if (split != std::string::npos && label.size() < 512) {
        uint32_t addr = ee_stack_alloc(0x200);
        ee_put_text(addr, label, 0x200);
        int advance = text_width_small(addr, -1);
        ee_stack_free(0x200);
        if (advance > width) {
            text(cx, cy - 8, width, label.substr(0, split), focused);
            text(cx, cy + 7, width, label.substr(split + 1), focused);
            return;
        }
    }
    text(cx, cy, width, label, focused);
}
std::string game_text(int id) {
    const uint32_t s = text_shown(sub_00203ad8(id));  // (over the network: in this machine's own language)
    return s ? ee_get_text(s) : "";
}
const char* controls_label() {
    return tr("Controls", "Commandes", "Steuerung", "Controles", "Controlli");
}

const char* cross_action(bool link) {
    if (link) return tr("Open", "Ouvrir", "\x9b" "ffnen", "Abrir", "Apri");
    if (ui.section == 0) return tr("Detect", "D\x8ctecter", "Erkennen", "Detectar", "Rileva");
    if (ui.section == buttons && ui.row > 0) {
        if (ui.row == rows(buttons) - 1)
            return tr("Reset", "R\x8cinitialiser", "Zur\xa7" "cksetzen", "Restablecer", "Ripristina");
        return tr("Assign", "Attribuer", "Belegen", "Asignar", "Assegna");
    }
    return tr("Change", "Modifier", "\x83ndern", "Cambiar", "Cambia");
}

void heading(const std::string& name, bool link, bool values = false) {
    panel(title_box);
    text(256, 40, 204, name, false, true);
    const auto b = hint_box();
    panel(b);
    const bool pause = ovl_reloc_level() != OVL_FRONT;
    const int step = pause ? 138 : b.w / 2;
    auto hint = [&](int slot, uint32_t action, const std::string& caption) {
        const int x = b.x + slot * step;
        const int width = slot == 2 ? b.w - 2 * step : step;
        menu_pointer::button_at(controls_page(), float(x + 4), float(b.y + 4 + yoffset), float(width - 8), float(b.h - 8), action);
        caption_text(x + width / 2, b.y + b.h / 2, width - 10, caption, false);
    };
    const char* action = values ? tr("Change", "Modifier", "\x83ndern", "Cambiar", "Cambia") : cross_action(link);
    hint(0, cross, prompt(0, "\x10") + " " + action);
    hint(1, back, prompt(3, "\x12") + " " + tr("Back", "Retour", "Zur\xa7" "ck", "Volver", "Indietro"));
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (pause) hint(2, 0x800, prompt(10, "START") + " " + tr("Resume", "Reprendre", "Weiter", "Reanudar", "Riprendi"));
#else
    if (pause) hint(2, 0x800, prompt(10, "Start") + " " + tr("Resume", "Reprendre", "Weiter", "Reanudar", "Riprendi"));
#endif
}
void help(const std::string& message, int width, int cy = 319) {
    std::string lines[3];
    int row = 0;
    uint32_t addr = ee_stack_alloc(0x200);
    for (size_t start = 0; start < message.size();) {
        auto end = message.find(' ', start);
        auto word = message.substr(start, end - start);
        auto line = lines[row].empty() ? word : lines[row] + " " + word;
        ee_put_text(addr, line, 0x200);
        if (text_width_small(addr, -1) > width && row < 2)
            lines[++row] = word;
        else
            lines[row] = line;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    ee_stack_free(0x200);
    for (int i = 0; i <= row; ++i) text(256, cy - row * 7 + i * 14, width, lines[i]);
}
const char* answer_text(int i) {
    return i ? tr("No", "Non", "Nein", "No", "No") : tr("Yes", "Oui", "Ja", "S\x94", "S\x95");
}
void dialog(uint32_t page) {
    const bool close = page == exit_menu_page(), quit = page == OV(0x001b5be0);
    const char* title = close ? tr("Exit", "Quitter", "Beenden", "Salir", "Esci")
        : quit ? tr("Quit game", "Quitter la partie", "Spiel beenden", "Abandonar", "Abbandona")
        : tr("Overwrite save", "Ecraser la sauvegarde", "Spielstand ersetzen", "Sobrescribir", "Sovrascrivi");
    const char* message = close ? tr("Close the game?", "Fermer le jeu ?", "Spiel schliessen?", "Cerrar el juego?", "Chiudere il gioco?")
        : quit ? tr("Return to the main menu?", "Revenir au menu principal ?", "Zum Hauptmenue zurueckkehren?", "Volver al menu principal?", "Tornare al menu principale?")
        : tr("Overwrite this saved game?", "\x88" "craser cette sauvegarde ?", "Diesen Spielstand \xa7" "berschreiben?", "Sobrescribir esta partida?", "Sovrascrivere questo salvataggio?");
    panel({60, 109, 392, 48});
    text(256, 133, 308, title, false, true);
    panel({60, 160, 392, 78});
    help(message, 355, 199);
    for (int i = 0; i < 2; ++i) {
        const Box box{60 + i * 198, 241, 194, 54};
        const bool selected = ui.yes == (i == 0);
        panel(box, selected);
        pointer_item(page, i, box);
        text(box.x + 97, 268, 165, answer_text(i), selected, true);
    }
}
void values(uint32_t page) {
    const auto view = graphics_rows(page);
    const Layout boxes = layout(page, hub);
    const Box list = boxes.boxes[2];
    heading(view.title, false, true);
    const int n = static_cast<int>(view.lines.size());
    panel(boxes.boxes[3]);
    help(view.help, boxes.boxes[3].w - 24);
    if (page == skins_page() && skins_preview()) {
        for (int i = 0; i < n; ++i) {
            const Box card{list.x, list.y + i * 109, list.w, 104};
            const int mid = card.x + card.w / 2;
            const bool selected = i == view.selected;
            panel(card, selected);
            text(mid, card.y + 30, card.w - 24, view.lines[i].label, selected, true);
            text(mid, card.y + 71, card.w - 60, view.lines[i].value, selected, true);
            if (selected) {
                text(card.x + 20, card.y + 71, 18, "<", true);
                text(card.x + card.w - 20, card.y + 71, 18, ">", true);
            }
            pointer_item(view.widget, i, card);
            pointer_item(view.widget, i, {card.x, card.y, card.w / 2, card.h}, left);
        }
        return;
    }
    if (view.total == 1 && n == 1) {
        // Original graphics hides the individual effects.
        const Box card{118 - extra, 104, 276 + 2 * extra, 142};
        const int middle = card.x + card.w / 2;
        panel(card, true);
        icon(3, middle, card.y + 46, false, 4);
        text(middle, card.y + 104, card.w - 60, view.lines.front().value, true, true);
        text(card.x + 20, card.y + 104, 18, "<", true);
        text(card.x + card.w - 20, card.y + 104, 18, ">", true);
        pointer_item(view.widget, 0, card);
        pointer_item(view.widget, 0, {card.x, card.y, card.w / 2, card.h}, left);
        return;
    }
    panel(list);
    const int right_edge = list.x + list.w - 16;
    const int value_x = (256 + right_edge) / 2;
    if (view.total > n && n > 0) {
        const int h = list.h - 24;
        rect(right_edge + 5, list.y + 12, 2, h, 0x80504438);
        rect(right_edge + 5, list.y + 12 + view.first * h / view.total, 2, n * h / view.total, blue);
    }
    for (int i = 0; i < n; ++i) {
        const auto& line = view.lines[i];
        const auto row = value_row(list, i);
        const int y = row.y + row.h / 2;
        const bool selected = i == view.selected;
        const int name_width = 256 - list.x - 20;
        pointer_item(view.widget, i, row);
        text(list.x + 15, y, name_width, line.label, selected, false, line.dimmed, true);
        text(value_x, y, right_edge - 256 - 34, line.value, selected, false, line.dimmed);
        if (line.dimmed) continue;
        pointer_item(view.widget, i, {256, row.y, value_x - 256, row.h}, left);
        if (selected) {
            text(264, y, 16, "<", true);
            text(right_edge - 8, y, 16, ">", true);
        }
        if (line.progress >= 0) {
            rect(value_x - 46, y + 7, 92, 1, 0x80504438);
            rect(value_x - 46 + line.progress * 88 / 100, y + 6, 4, 3, ink(selected));
        }
    }
    if (view.total > n) {
        panel(boxes.boxes[4]);
        text(425, 40, 88, std::to_string(view.first + view.selected + 1) + " / " + std::to_string(view.total));
    }
}
void grid(const Grid& g) {
    heading(tr("Options", "Options", "Optionen", "Opciones", "Opzioni"), true);
    for (int i = 0; i < g.count; ++i) {
        Box b = tile(i, g.count, extra);
        bool f = i == g.selected;
        panel(b, f);
        int x = b.x + b.w / 2;
        auto e = g.entries[i];
        pointer_item(options(), e.index, b);
        // (the icon and the capitals under it: about the same space above, between and below, in each of the three heights)
        icon(e.icon, x, b.y + b.h / 2 - (b.h > 60 ? 10 : 9), f, b.h > 60 ? 2 : 1);
        std::string label = game_text(lh(g.list + e.index * 12));
        if (pages_language() == 3 && e.icon == 14) label = "Korrekturen";
        if (e.icon == 0) label = controls_label();
        if (pages_language() == 2) {
            if (e.icon == 5) label = "Langue";
            if (e.icon == 8) label = "Mises \x85 jour";
            if (e.icon == 14) label = "Correctifs";
        }
        text(x, b.y + b.h / 2 + (b.h > 60 ? 16 : b.h < 60 ? 6 : 9), b.w - 11, label, f);
    }
}
void links() {
    const Layout page = layout(controls_page(), hub);
    panel(page.boxes[2]);
#if defined(__WIIU__)
    for (int i = 0; i < kLinks; ++i) {
        const int y = 129 + 52 * i, k = link_section(i);
        icon(9 + k, 85 - extra, y, i == ui.row);
        text(186 - extra / 2, y, 185 + extra, section(k), i == ui.row);
    }
    panel(page.boxes[3], true);
    icon(9 + link_section(ui.row), 382 + extra / 2, 182, false, 4);
#else
    for (int i = 0; i < 5; ++i) {
        int y = 124 + 42 * i;
        pointer_item(controls_page(), i, {52 - extra, y - 21, 241 + extra, 42});
        icon(9 + i, 85 - extra, y, i == ui.row);
        text(186 - extra / 2, y, 185 + extra, section(i), i == ui.row);
    }
    panel(page.boxes[3], true);
    icon(9 + ui.row, 382 + extra / 2, 182, false, 4);
#endif
    panel(page.boxes[4]);
    // Give each link a live summary of the setting it opens.
    std::string caption;
#if defined(__WIIU__)
    switch (link_section(ui.row)) {
#else
    switch (ui.row) {
#endif
        case 0:
            caption = binding(0, 0, 1);
            break;
        case 1:
            caption = tab(current());
            break;
        case 2:
            caption = binding(buttons, 0, 1);
            break;
        case 3:
            caption = binding(3, 1, 1);
            break;
        default:
            caption = value(6);
            break;
    }
    caption_text(382 + extra / 2, 271, 141 + extra, caption, false);
}
struct RowText {
    std::string name, val;
};
RowText choice_text(Choice c) {
    // (the game's own words where it has them: its Camera options', 0x4fa2..0x4fa5)
    const auto sense = [](int id) { return game_text(setting(id) ? 0x4fa5 : 0x4fa4); };
    switch (c) {
        case Choice::Move:
            return {tr("Movement", "Mouvement", "Bewegung", "Movimiento", "Movimento"), value(3)};
        case Choice::View:
            return {tr("View", "Vue", "Sicht", "Vista", "Visuale"),
                    setting(2) == 1 ? tr("Over the shoulder", "Sur l'\x8cpaule", "Schulterblick", "Al hombro", "In spalla")
                                    : tr("Centred", "Centr\x8c" "e", "Zentriert", "Centrada", "Centrata")};
        case Choice::Distance: {  // (the byte: 0..6 from 3.0 up by halves, 7 2.5; centred, from the follow camera's own place)
            const int v = setting(26), t = (v < 7 ? v : v - 8) * 5, a = t < 0 ? -t : t;
            const auto tenths = [](int n) { return std::to_string(n / 10) + "." + std::to_string(n % 10); };
            return {tr("Aim distance", "Distance de vis\x8c" "e", "Zielabstand", "Distancia apuntado", "Distanza di mira"),
                    setting(2) == 2 ? (t < 0 ? "-" : t ? "+" : "") + tenths(a) : tenths(30 + t)};
        }
        case Choice::Side: {  // (the byte: 0..3 from 0.75 up by 0.15, 4..8 the five from 0.00)
            const int v = setting(27), n = 75 + (v < 4 ? v : v - 9) * 15;
            return {tr("Side offset", "D\x8c" "calage lat\x8cral", "Seitenversatz", "Desv\x94o lateral", "Scarto laterale"),
                    std::to_string(n / 100) + "." + std::to_string(n / 10 % 10) + std::to_string(n % 10)};
        }
        case Choice::Height: {  // (the byte: 0..15 up by tenths, 16..20 the five under 0)
            const int v = setting(25), t = v < 16 ? v : v - 21, a = t < 0 ? -t : t;
            return {tr("Aim height", "Hauteur de vis\x8c" "e", "Zielhoehe", "Altura de apuntado", "Altezza di mira"),
                    (t < 0 ? "-" : t ? "+" : "") + std::to_string(a / 10) + "." + std::to_string(a % 10)};
        }
        case Choice::Buttons:
            return {section(buttons), setting(20) ? "Deadlocked" : "RAC 3"};
        case Choice::Speed:
            return {tr("Rotation speed", "Vitesse de rotation", "Drehtempo", "Velocidad rotaci\x9cn", "Velocit\x85 rotazione"), std::to_string(setting(21))};
        case Choice::UpDown:
            return {game_text(0x4fa3), sense(22)};
        case Choice::LeftRight:
            return {game_text(0x4fa2), sense(23)};
        default:
            return {tr("Aim assist", "Aide \x85 la vis\x8c" "e", "Zielhilfe", "Ayuda al apuntar", "Aiuto mira"), value(24)};
    }
}
void styles() {
    const Layout page = layout(controls_page(), style);
    for (int i = 0; i < 3; ++i) {
        Box b = page.boxes[i + 2];
        bool f = current() == i;
        panel(b, f && !ui.row);
        menu_pointer::button_at(controls_page(), float(b.x), float(b.y + yoffset), float(b.w), float(b.h), menu_pointer::kStyle + unsigned(i));
        caption_text(b.x + b.w / 2, 105, b.w - 14, tab(i), f && !ui.row);
        if (f && ui.row)
            for (int j = -1; j <= 1; ++j) rect(b.x + b.w / 2 + j * 6, 125, 3, 2, blue);  // (clear of a caption's second line)
    }
    panel(page.boxes[5], ui.row);
    const int pitch = style_pitch(current());
    int y = page.boxes[5].y + 6 + pitch / 2;
    for (int r = 1; r < rows(style); ++r, y += pitch) {
        const auto [name, val] = choice_text(choice(r));
        // (the value gets the wider side: "< Spostamento laterale >")
        // (Lock-Strafe's: the names get it, the disc's "Movimento sinistra/destra")
        const bool lock = current() == 2;
        pointer_item(controls_page(), r, {52 - extra, y - pitch / 2, 408 + 2 * extra, pitch});
        // (a click left of the value's middle: the one before)
        pointer_item(controls_page(), r, {215 + extra / 2 + (lock ? 24 : 0), y - pitch / 2, 120 - (lock ? 12 : 0), pitch}, left);
        text(130 - extra / 2 + (lock ? 41 : 0), y, 160 + extra + (lock ? 68 : 0), name, ui.row == r);
        text(335 + extra / 2 + (lock ? 12 : 0), y, 240 + extra - (lock ? 24 : 0), "< " + val + " >", ui.row == r);
    }
    const int aiming = setting(2);
    text(256, y, 390 + 2 * extra,
         aiming == 0   ? tr("Original camera", "Cam\x8cra classique", "Originalkamera", "C\x84mara original", "Telecamera originale")
         : aiming != 3 ? tr("L2 to aim, R2 to fire", "L2 pour viser, R2 pour tirer", "L2 zielt, R2 feuert", "L2 apunta, R2 dispara", "L2 per mirare, R2 per sparare")
         : setting(20) ? tr("R1 fires, L1 jumps, R2 selects", "R1 tire, L1 saute, R2 choisit", "R1 feuert, L1 springt, R2 waehlt", "R1 dispara, L1 salta, R2 elige", "R1 spara, L1 salta, R2 scelta rapida")
                       : tr("R1 fires, L1 jumps, R2 crouches", "R1 tire, L1 saute, R2 accroupit", "R1 feuert, L1 springt, R2 duckt", "R1 dispara, L1 salta, R2 agacha", "R1 spara, L1 salta, R2 accovaccia"));
    const Box tabs = page.boxes[6];
    panel(tabs);
    for (int i = 0; i < 2; ++i)
        menu_pointer::button_at(controls_page(), float(tabs.x + i * tabs.w / 2), float(tabs.y + yoffset),
                                float(tabs.w / 2), float(tabs.h), i ? 8 : 4);
    text(256, tabs.y + 21, 210, prompt(4, "\x14") + "  " + section(1) + "  " + prompt(5, "\x15"));
}
void settings() {
    int n = rows(ui.section), visible = std::min(10, n), pitch = n > 5 ? 19 : 34;
    const Layout page = layout(controls_page(), ui.section);
    int y = page.boxes[2].y;
    panel(page.boxes[2]);
    for (int i = 0; i < visible; ++i) {
        int r = ui.top + i, cy = y + 12 + pitch / 2 + i * pitch;
        bool f = r == ui.row;
        pointer_item(controls_page(), r, {34 - extra, cy - pitch / 2, 444 + 2 * extra, pitch});
        std::string name, val;
        if (ui.section == feedback) {
            name = r ? tr("Adaptive Triggers", "Gachettes", "Adaptive Trigger", "Gatillos", "Grilletti")
                     : tr("Vibration", "Vibration", "Vibration", "Vibraci\x9cn", "Vibrazioni controller");
            val = value(r ? 9 : 6);
        } else {
            name = binding(ui.section, r, 0);
            val = binding(ui.section, r, 1);
        }
        text(144 - extra / 2, cy, 202 + extra, name, f);
        text(365 + extra / 2, cy, 213 + extra, val, f);
    }
    if (ui.section != feedback) {
        panel(page.boxes[3]);
        help(binding(ui.section, ui.row, 2), 430 + 2 * extra);
    }
    if (n > 10) {
        panel(page.boxes[4]);
        text(423, 40, 89, std::to_string(ui.row + 1) + " / " + std::to_string(n));
    }
}
// Shrink in depth midway through the flight, like the menu camera's
// receding panels. Extra slots leave or arrive through the list box.
Box endpoint(const Layout& l, int i) {
    if (i < l.count) return l.boxes[i];
    Box b = l.boxes[2];
    return {b.x + b.w / 2 - 8, b.y + b.h / 2 - 7, 16, 14};
}
void fly(const Layout& a, const Layout& b, int elapsed, int frames) {
    float t = float(elapsed) / frames;
    float f = t * t * (3 - 2 * t);
    for (int i = 0; i < std::max(a.count, b.count); ++i) {
        Box src = endpoint(a, i), dst = endpoint(b, i);
        auto mix = [f](int x, int y) { return x + int((y - x) * f); };
        float depth = 1 + 1.5f * t * (1 - t);
        if (src.x == dst.x && src.y == dst.y && src.w == dst.w && src.h == dst.h) depth = 1;
        int w = int(mix(src.w, dst.w) / depth), h = int(mix(src.h, dst.h) / depth);
        if (w < 14 || h < 14) continue;
        int cx = mix(src.x + src.w / 2, dst.x + dst.w / 2), cy = mix(src.y + src.h / 2, dst.y + dst.h / 2);
        panel({cx - w / 2, cy - h / 2, w, h});
    }
}
}  // namespace

void begin_projection(uint32_t ms) {
    if (lw(ms) == 1 && lw(ms + 0x14) == 7) projected = Layout{};
}
void remember(uint32_t ms, int x, int y, int w, int h) {
    if (!enabled() || lw(ms) != 1 || lw(ms + 0x14) != 7 || !custom(lwu(ms + 8))) return;
    if (w < 14 || h < 14 || x < 0 || x + w > 512 || y < 0 || y + h > lw(0x13e504)) return;
    projected.add({x, y - (lw(0x13e504) - 416) / 2, w, h});
}
// Full-screen card and HelpDesk questions have their own drawing pass.
// Keep its original message and replace only the two button legends.
void screen_choices(uint32_t key, int y) {
    menu_pointer::begin();
    const int saved = yoffset;
    yoffset = 0;
    for (int i = 0; i < 2; ++i) {
        const int x = 132 + 126 * i;
        const bool active = ui.question == key ? ui.yes == (i == 0) : i == 1;
        rect(x, y - 11, 122, 23, active ? 0x8029dcff : 0x8082aaab);
        rect(x + 2, y - 9, 118, 19, 0x801a1212);
        text(x + 61, y, 108, answer_text(i), active);
        pointer_item(key, i, {x, y - 11, 122, 23});
    }
    yoffset = saved;
}

bool draw(uint32_t ms) {
    if (!active(ms)) {
        begin_projection(ms);
        return false;
    }
    panel_count = 0;
    yoffset = (lw(0x13e504) - 416) / 2;
    sub_002a0ba8(0x47, 0x2004b);
    sub_002a0ba8(0x42, 0x8000000044ull);
    uint32_t p = lwu(ms + 4);
    if (const uint32_t w = skins_preview(); w && p == skins_page()) {  // (Ratchet, in the menu mobys' own pass)
        const Box b = skin_model(extra);
        panel(b);
        menu_model_box(w, b.x + 4, b.y + yoffset + 4, b.w - 8, b.h - 8);
        sub_002a0ba8(0x47, 0x2004b);
        sub_002a0ba8(0x42, 0x8000000044ull);
    }
    texture_block_begin(0);
    int phase = transition(ms), left = lw(ms + 0x14);
    if (phase) {
        uint32_t source = lwu(ms + 0xd0), target = lwu(ms + 8);
        Layout bridge;
        bridge.add({190, 114, 132, 188});
        if (phase == 1) fly(layout(source, hub), layout(target, hub), 12 - left, 12);
        if (phase == 2) fly(projected.count > 2 ? projected : bridge, layout(target, hub), 7 - left, 7);
        if (phase == 3) fly(layout(source, hub), bridge, 12 - left, 6);
    } else if (question(p))
        dialog(p);
    else if (ui.flight && p == controls_page()) {
        fly(layout(p, ui.previous), layout(p, ui.section), 12 - ui.flight, 12);
    } else if (p == options())
        grid(Grid(lwu(p + 0x40)));
    else if (graphics_values_page(p))
        values(p);
    else {
        heading(ui.section == hub ? controls_label() : section(ui.section), ui.section == hub);
        if (ui.section == hub)
            links();
        else if (ui.section == style)
            styles();
        else
            settings();
    }
    for (int i = 0; i < panel_count; ++i) {
        auto [x, y, w, h] = panels[i].bounds;
        surface(x, y, w, h, 0, panels[i].pulse);
    }
    texture_block_end();
    return true;
}
}  // namespace rac1::options_ui

namespace rac1 {
// orig: (none) — enhancement: the grid's state (its section, row, transitions) of a menu, as controls_menu_state's: with more players
// each menu has its own (a split screen's views, a room's player's own), and a menu that opens starts from none on every machine
void options_ui_menu_state(std::any* out, const std::any* in) {
    auto& here = options_ui::ui;
    if (out != nullptr) *out = here;
    const auto* const s = in != nullptr ? std::any_cast<std::decay_t<decltype(here)>>(in) : nullptr;
    here = s != nullptr ? *s : std::decay_t<decltype(here)>{};
}
}  // namespace rac1
