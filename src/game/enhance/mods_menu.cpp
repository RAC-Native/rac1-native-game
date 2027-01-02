// The Mods page (see mods_menu.h). Not a port: everything here is new, made as the Controls page (controls.cpp): a copy
// of the Camera page (0x1b5a60) with its settings widget (0x27ef00 / 0x27f0a8) in the tall box of page 0x1b6678 and a copy
// of the Options help label (0x1b4b68) in the Options help box. Each row's byte is a "step" byte (two values, both the
// row's value text, made at each lookup): cross steps it, mods_setting_changed acts and puts it back to 0.
//
// The rows' words, the help, the window over the mods and the confirmation of a mod with code are the engine's (rac/mods/menu.h,
// its docs/mods-menu.md; they were here until 2026-12-25): this file is the page in the game's widgets.
//
// EE RAM block MOD (0xf7400..0xf8000): past the Controls page's texts (controls.cpp: up to 0xf7400), in the PS2 kernel's
// first megabyte: nothing of the game or the runtime lives there.
#include <game/enhance/mods_menu.h>
#include <game/enhance/ee_text.h>  // (the menus' strings as the PS2's bytes)

#include <game/enhance/advanced.h>
#include <game/enhance/options_ui.hpp>
#include <game/enhance/voice_language.h>  // (pages_language)
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <runtime/kernel/mods.h>

#include <rac/mods/menu.h>
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_pack.h>
#endif

#include <algorithm>
#include <any>
#include <string>
#include <string_view>

namespace rac1 {

namespace {
constexpr uint32_t MOD = 0x000f7400u;
constexpr uint32_t PAGE = MOD;                 // the page (a copy of Camera's)
constexpr uint32_t TITLE = MOD + 0x90;         // its title (a copy of Camera's label)
constexpr uint32_t ROWS_WIDGET = MOD + 0xe0;   // its settings widget (a copy of Camera's)
constexpr uint32_t HELP_WIDGET = MOD + 0x130;  // its help label (a copy of Options')
constexpr uint32_t STEPS = MOD + 0x180;        // the shown rows' step bytes (the settings widget writes them)
constexpr uint32_t ROW_HELP = MOD + 0x190;     // the help label's texts, one per shown row
constexpr uint32_t NOTICE = MOD + 0x1c0;       // the "Mods on" line's text
constexpr uint32_t ROWS = MOD + 0x200;         // the settings widget's rows (0x18 bytes, ended by text 0)
constexpr uint32_t STRINGS = MOD + 0x340;      // the texts, made at each lookup (..0xf7c00)

// The game's data the page is made from (Veldin's addresses, relocated: also in the boot module)
constexpr OvConst<0x001b4950u> OPTIONS_PAGE{};
constexpr OvConst<0x001b4b68u> OPTIONS_HELP{};
constexpr OvConst<0x001b5a60u> CAMERA_PAGE{};
constexpr OvConst<0x001b5ae8u> CAMERA_TITLE{};
constexpr OvConst<0x001b5ba0u> CAMERA_SETTINGS{};
constexpr OvConst<0x001b6678u> TALL_PAGE{};  // its slot 3 box: the Graphics page's settings box
constexpr OvConst<0x001b9cf0u> MENU_STATE{};  // the menu's state

constexpr int VISIBLE = 10;  // the rows the box shows at once

// The texts' ids: 0x7d00..0x7d16, below the update notice's 0x7e00.. (the ids past 0x7f00 are the other pages': the Controls
// page's reach 0x7ff5)
constexpr int32_t TEXT_FIRST = 0x7d00;
enum : int32_t { I_TITLE = 0, I_OPTIONS_HELP = 1, I_NAME = 2, I_VALUE = I_NAME + VISIBLE, I_HELP = I_VALUE + VISIBLE, I_COUNT };
static_assert(TEXT_FIRST + I_COUNT <= 0x7e00, "the Mods page's text ids end where the update notice's begin");
constexpr uint32_t STRING_SIZE[] = {0x40, 0x80, 0x30, 0x20, 0x180};  // title, Options help, names, values, help
static_assert(STRINGS + 0x40 + 0x80 + 0x30 * VISIBLE + 0x20 * VISIBLE + 0x180 <= 0x000f8000u, "the Mods page's texts end at 0xf8000");

// orig: (none) — enhancement: the mods the page is over: mods_list()
class PageMods final : public rac::mods::Source {
public:
#if defined(__WIIU__)
    int count() const override { return static_cast<int>(mods_list().size()) + pack::installed(); }
#else
    int count() const override { return static_cast<int>(mods_list().size()); }
#endif
    rac::mods::Item item(int i) const override {
#if defined(__WIIU__)
        if (i == int(mods_list().size()))
            return {"packs", "HD texture pack", {}, {}, "Level textures from packs/ on the SD card.", {}, {}, {},
                    false, pack::selected(), pack::enabled()};
#endif
        const ModInfo& m = mods_list()[static_cast<size_t>(i)];
        // (why it is not on: what it needs of another game, else no usable build: its level's reason, else its code's)
        const std::string& wait = !m.borrow_wait.empty() ? m.borrow_wait : !m.level_wait.empty() ? m.level_wait : m.code_wait;
        rac::mods::Item it{m.folder, m.name, m.author, m.version, m.description, m.error, wait, m.code_error,
                           m.code, m.enabled, m.active};
        it.needs_game = !m.borrow_wait.empty();  // ("Needs a game", not "Needs setup")
        return it;
    }
#if defined(__WIIU__)
    void set_enabled(int i, bool on) override {
        if (i == int(mods_list().size())) pack::select(on);
        else mods_set_enabled(static_cast<size_t>(i), on);
    }
#else
    void set_enabled(int i, bool on) override { mods_set_enabled(static_cast<size_t>(i), on); }
#endif
};

// orig: (none) — enhancement: a manifest's text in the game's font: printable ASCII only (others '?')
std::string font_safe(std::string_view s) {
    std::string out;
    for (const char c : s) out += c >= 0x20 && c < 0x7f ? c : '?';
    return out;
}

PageMods g_mods;
rac::mods::Menu g_menu(g_mods, VISIBLE, &font_safe);
bool g_built = false;

// orig: (none) — enhancement: the text language now (0x15ed88: 0 English, 2 French (in English for now, as the other pages), 3
// German, 4 Spanish, 5 Italian)
rac::mods::Lang lang() {
    const int code = static_cast<int>(pages_language());
    return rac::mods::lang_of_game(code == 2 ? 0 : code);
}
// orig: (none) — enhancement: the engine's UTF-8 texts in the game's font. Its codes 0x80..0xa7 (movie_subtitles_to_game's table):
// A a E e I i O o U u, each with the acute, the grave, the circumflex and the diaeresis; any other letter with a mark plain
std::string game_text(std::string_view s) {
    // (U+00C0..U+00DF, the second byte's low five bits; the lower case has the same marks four codes on)
    static constexpr uint8_t kUpper[32] = {0x81, 0x80, 0x82, 0, 0x83, 0, 0, 0, 0x89, 0x88, 0x8a, 0x8b, 0x91, 0x90, 0x92, 0x93,
                                           0, 0, 0x99, 0x98, 0x9a, 0, 0x9b, 0, 0, 0xa1, 0xa0, 0xa2, 0xa3, 0, 0, 0};
    std::string out;
    size_t plain = 0;  // (from here on, not written yet)
    for (size_t i = 0; i + 1 < s.size(); ++i) {
        if (static_cast<uint8_t>(s[i]) != 0xc3) continue;
        const uint8_t second = static_cast<uint8_t>(s[i + 1]);
        const uint8_t code = kUpper[second & 31];
        if (code == 0) continue;
        out += rac::mods::ascii(s.substr(plain, i - plain));
        out += static_cast<char>(second < 0xa0 ? code : code + 4);
        plain = ++i + 1;
    }
    return out + rac::mods::ascii(s.substr(plain));
}
// orig: (none) — enhancement: a word of the page's in the text language
std::string word(rac::mods::Word w) { return game_text(rac::mods::word(w, lang())); }

int mod_count() { return g_mods.count(); }

// orig: (none) — enhancement: n bytes (a multiple of 4) copied in EE RAM
void ee_copy(uint32_t dst, uint32_t src, uint32_t n) {
    for (uint32_t i = 0; i < n; i += 4) sw(dst + i, lwu(src + i));
}
// orig: (none) — enhancement: the page `page`'s slots holding `from` pointed at `to`
void slot_replace(uint32_t page, uint32_t from, uint32_t to) {
    for (uint32_t i = 0; i < 14; ++i)
        if (lwu(page + 0x44 + i * 4) == from) sw(page + 0x44 + i * 4, to);
}

// orig: (none) — enhancement: the widget's rows for the window (as many as the mods, ten at most)
void rows_write() {
    uint32_t row = ROWS;
    const int n = std::min(VISIBLE, mod_count());
    for (int i = 0; i < n; ++i, row += 0x18) {
        const uint32_t vt = static_cast<uint32_t>(TEXT_FIRST + I_VALUE + i);
        sw(row, static_cast<uint32_t>(TEXT_FIRST + I_NAME + i));
        sw(row + 4, STEPS + static_cast<uint32_t>(i));
        sw(row + 8, vt);  // (two values, both the value's text: cross steps the byte, mods_setting_changed acts)
        sw(row + 0xc, vt);
        sw(row + 0x10, 0);
        sw(row + 0x14, 0);
        sb(STEPS + static_cast<uint32_t>(i), 0);
        sw(ROW_HELP + static_cast<uint32_t>(i) * 4, static_cast<uint32_t>(TEXT_FIRST + I_HELP));
    }
    for (uint32_t i = 0; i < 0x18; i += 4) sw(row + i, 0);
}

}  // namespace

// orig: (none) — enhancement (mods_menu.h)
uint32_t mods_page_install(uint32_t parent) {
    g_built = false;
#if defined(__WIIU__)
    if (g_advanced_disabled || mod_count() == 0) return 0;
#else
    if (g_advanced_disabled || mods_list().empty()) return 0;
#endif
    g_menu.open();
    ee_copy(PAGE, CAMERA_PAGE, 0x84);
    ee_copy(TITLE, CAMERA_TITLE, 0x50);
    ee_copy(ROWS_WIDGET, CAMERA_SETTINGS, 0x50);
    ee_copy(HELP_WIDGET, OPTIONS_HELP, 0x50);
    sw(TITLE + 0x34, static_cast<uint32_t>(TEXT_FIRST + I_TITLE));
    rows_write();
    sw(ROWS_WIDGET + 0x34, ROWS);
    sw(ROWS_WIDGET + 0x38, 0);
    sw(ROWS_WIDGET + 0x40, 0);
    // the help label: the focused widget's +0x40 (the selection, mirrored) as the index into its texts (flag 0x80); its
    // box the Options page's help box (slot 1), the rows in page 0x1b6678's taller box (as controls.cpp)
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
    g_built = true;
    return PAGE;
}

// orig: (none) — the page's host side of one pause menu, as controls_menu_state
void mods_menu_state(std::any* out, const std::any* in) {
    using S = rac::mods::Menu::State;
    if (out != nullptr) *out = g_menu.state();
    const S* const s = in != nullptr ? std::any_cast<S>(in) : nullptr;
    g_menu.set_state(s != nullptr ? *s : S{});
}

// orig: (none) — enhancement (mods_menu.h)
uint32_t mods_page() { return g_built ? PAGE : 0; }
// orig: (none) — enhancement (mods_menu.h)
int32_t mods_title_text() { return TEXT_FIRST + I_TITLE; }
// orig: (none) — enhancement (mods_menu.h)
int32_t mods_help_text() { return TEXT_FIRST + I_OPTIONS_HELP; }

namespace {
// orig: (none) — enhancement: the address of string `slot` of kind `kind` (STRING_SIZE's order)
uint32_t string_at(int kind, int slot) {
    uint32_t at = STRINGS;
    for (int k = 0; k < kind; ++k) at += STRING_SIZE[k] * (k >= 2 && k <= 3 ? VISIBLE : 1);
    return at + STRING_SIZE[kind] * static_cast<uint32_t>(slot);
}
// orig: (none) — enhancement: row `slot`'s name, shortened where it would touch its value ("Needs a game", "Off at restart"):
// menu_settings_draw puts the one 0xc from the box's left and the other's end 0xc from its right
std::string row_name(int slot) {
    constexpr int32_t EDGES = 2 * 0xc, GAP = 8;
    std::string s = g_menu.name(g_menu.top() + slot);
    const int32_t box = lw(ROWS_WIDGET + 0x20);
    if (box <= EDGES) return s;
    const uint32_t at = string_at(2, slot);  // (measured in its own place, where the caller writes it)
    const auto width = [&](const std::string& t) {
        ee_put_text(at, t.c_str(), STRING_SIZE[2]);
        return text_width_small(at, -1);
    };
    const int32_t room = box - EDGES - GAP - width(game_text(g_menu.value(g_menu.top() + slot, lang())));
    if (width(s) <= room) return s;
    s.resize(std::min<size_t>(s.size(), STRING_SIZE[2] - 1));
    while (s.size() > 1 && width(s + "...") > room) s.pop_back();
    while (s.size() > 1 && s.back() == ' ') s.pop_back();
    return s + "...";
}
}  // namespace

// orig: (none) — enhancement (mods_menu.h)
uint32_t mods_text(int32_t id) {
    const int32_t i = id - TEXT_FIRST;
#if defined(__WIIU__)
    if (i < 0 || i >= I_COUNT || mod_count() == 0) return 0;
#else
    if (i < 0 || i >= I_COUNT || mods_list().empty()) return 0;
#endif
    std::string s;
    int kind = 0, slot = 0;  // (the string's kind: title, Options help, name, value, help; its slot)
    if (i == I_TITLE) {
        s = word(rac::mods::Word::kTitle);
    } else if (i == I_OPTIONS_HELP) {
        s = word(rac::mods::Word::kOptionsHelp);
        kind = 1;
    } else if (i < I_VALUE) {
        slot = i - I_NAME;
        s = row_name(slot);
        kind = 2;
    } else if (i < I_HELP) {
        slot = i - I_VALUE;
        s = game_text(g_menu.value(g_menu.top() + slot, lang()));
        kind = 3;
    } else {
        s = game_text(g_menu.help(g_menu.top() + lw(ROWS_WIDGET + 0x38), lang()));
        kind = 4;
    }
    const uint32_t at = string_at(kind, slot);
    ee_put_text(at, s.c_str(), STRING_SIZE[kind]);
    return at;
}

// orig: (none) — enhancement (mods_menu.h)
bool mods_setting_changed(uint32_t byte) {
    if (!g_built || byte < STEPS || byte >= STEPS + VISIBLE) return false;
    sb(byte, 0);
    g_menu.step(g_menu.top() + static_cast<int>(byte - STEPS));
    return true;
}

// orig: (none) — enhancement (mods_menu.h)
bool mods_settings_dpad(uint32_t w, uint32_t e, uint32_t pressed) {
    if (!g_built || w != ROWS_WIDGET) return false;
    const int sel = lw(w + 0x38);
    // (up / down: a confirmation waiting is dropped, and the window moved when they go past its ends: the widget stops there)
    if (g_menu.scroll((pressed & 0x1000u) != 0, (pressed & 0x4000u) != 0, sel)) moby_sound_start(1, 0x11, lwu(w + 0x14));
    sw(w + 0x40, static_cast<uint32_t>(sel));  // (the help label's index)
    if ((pressed & 0xa000u) == 0) return false;
    const uint32_t b = lwu(e + 4);
    if (b < STEPS || b >= STEPS + VISIBLE) return false;
    g_menu.step(g_menu.top() + static_cast<int>(b - STEPS));  // (left / right: two values, either way the other)
    return true;
}

// orig: (none) — enhancement (mods_menu.h)
void mods_notice_draw() {
    if (!mods_on()) return;  // (a vanilla run: never)
    size_t count = 0;
    for (const auto& m : mods_list()) if (m.active) ++count;
    const std::string s = game_text(rac::mods::notice(count, lang()));
    ee_put_text(NOTICE, s, 0x40);
    // the small font (effect texture 1, its table 0x1c3150), as the menus' buttons draw it (the GS's alpha blend and test), its
    // shadow first; at the frame's bottom left (0x13e504: the frame's height)
    sub_002a0ba8(0x42, 0x44);
    sub_002a0ba8(0x47, 0x2004b);
    // (lower on the pages of options_ui.hpp, under their box of buttons)
    const int32_t y = lw(0x0013e504) - (options_ui::active(MENU_STATE) ? 0x15 : 0x24);
    text_draw(0x19, y + 1, 0x80000000ull, NOTICE, -1, effect_tex0(1), OV(0x001c3150));
    text_draw(0x18, y, 0x80a0a0a0ull, NOTICE, -1, effect_tex0(1), OV(0x001c3150));
}

}  // namespace rac1
