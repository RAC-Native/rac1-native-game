// The pads of the Wii U for the game's host (src/host/orig_main.cpp pad_packet): the GamePad (VPAD) and the Pro / Classic
// controllers (KPAD), as one gamepad in GLFW's layout (host_input.h HostState: the buttons by GLFW_GAMEPAD_BUTTON_*, the
// axes by GLFW_GAMEPAD_AXIS_*), so the bindings and the pad's packet are the PC's. The buttons by their place, as a PC
// pad's: the bottom one (Nintendo's B) is GLFW's A (the DualShock's cross), the right one (A) GLFW's B (circle), the left
// (Y) X (square), the top (X) Y (triangle). And ProcUI each frame: the HOME menu, the closing of the application.
#include "wiiu_on_main.h"
#include "wiiu_seats.h"
#include "host/host_input.h"
#include <game/ovl/frame_stages.h>

#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <coreinit/time.h>
#include <vpad/input.h>
#include <whb/proc.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace hi = rac1::host_input;

namespace {
// GLFW's gamepad indices (GLFW/glfw3.h)
enum : int { kA = 0, kB, kX, kY, kLB, kRB, kBack, kStart, kGuide, kLThumb, kRThumb, kUp, kRight, kDown, kLeft };
enum : int { kLX = 0, kLY, kRX, kRY, kLT, kRT };

struct Map {
    uint32_t bit;
    int button;
};
constexpr Map kVpad[] = {{VPAD_BUTTON_B, kA},       {VPAD_BUTTON_A, kB},       {VPAD_BUTTON_Y, kX},          {VPAD_BUTTON_X, kY},
                         {VPAD_BUTTON_L, kLB},      {VPAD_BUTTON_R, kRB},      {VPAD_BUTTON_MINUS, kBack},   {VPAD_BUTTON_PLUS, kStart},
                         {VPAD_BUTTON_STICK_L, kLThumb}, {VPAD_BUTTON_STICK_R, kRThumb}, {VPAD_BUTTON_UP, kUp}, {VPAD_BUTTON_RIGHT, kRight},
                         {VPAD_BUTTON_DOWN, kDown}, {VPAD_BUTTON_LEFT, kLeft}};
// (the Pro Controller's and the Classic Controller's buttons have the same bits, but for the sticks' clicks: the Classic Controller has
// none, and its bits there - WPAD_CLASSIC_STICK_L_EMULATION_LEFT / _RIGHT - say that its left stick is pushed left / right: read with the
// Pro Controller's map, walking to the left opened the map (R3) and to the right the HUD (L3))
constexpr Map kPro[] = {{WPAD_PRO_BUTTON_B, kA},       {WPAD_PRO_BUTTON_A, kB},       {WPAD_PRO_BUTTON_Y, kX},          {WPAD_PRO_BUTTON_X, kY},
                        {WPAD_PRO_TRIGGER_L, kLB},     {WPAD_PRO_TRIGGER_R, kRB},     {WPAD_PRO_BUTTON_MINUS, kBack},   {WPAD_PRO_BUTTON_PLUS, kStart},
                        {WPAD_PRO_BUTTON_STICK_L, kLThumb}, {WPAD_PRO_BUTTON_STICK_R, kRThumb}, {WPAD_PRO_BUTTON_UP, kUp}, {WPAD_PRO_BUTTON_RIGHT, kRight},
                        {WPAD_PRO_BUTTON_DOWN, kDown}, {WPAD_PRO_BUTTON_LEFT, kLeft}};
constexpr Map kClassic[] = {{WPAD_CLASSIC_BUTTON_B, kA},  {WPAD_CLASSIC_BUTTON_A, kB},  {WPAD_CLASSIC_BUTTON_Y, kX},      {WPAD_CLASSIC_BUTTON_X, kY},
                            {WPAD_CLASSIC_BUTTON_L, kLB}, {WPAD_CLASSIC_BUTTON_R, kRB}, {WPAD_CLASSIC_BUTTON_MINUS, kBack}, {WPAD_CLASSIC_BUTTON_PLUS, kStart},
                            {WPAD_CLASSIC_BUTTON_UP, kUp}, {WPAD_CLASSIC_BUTTON_RIGHT, kRight}, {WPAD_CLASSIC_BUTTON_DOWN, kDown}, {WPAD_CLASSIC_BUTTON_LEFT, kLeft}};

// (the Minus button held, the menu's Exit: rac1_wiiu_frame says the game is to end. Atomic: the pads are read by the game thread
// while the main thread draws - orig_main.cpp's Wii U branch, runtime/ee/game_thread.h)
std::atomic<bool> g_quit_asked{false};
// (the GamePad's last sample, whoever read it: rac1_wiiu_vpad below, the only place that calls VPADRead)
std::mutex g_last_m;
VPADStatus g_last_v{};
bool g_last_ok = false;
bool g_kpad = false;
// Sampled once by pad_packet, consumed by players_pad on the same thread.
hi::HostState g_second;
// ((2026-12-28)) the GamePad's touches for the chat's keyboard (wiiu_pad_chat.cpp): every sample, not the last alone. VPAD keeps the last sixteen between
// two reads, and in an online game, at 20 to 30 frames a second, a quick tap falls between two of them
bool g_touch_on = false;
VPADTouchData g_touch[64];
int g_touch_n = 0;

// (testing, RAC1_WIIU_PAD_TEST=1: how old the GamePad's state is when the game takes it, a line every 600 of its reads)
// orig: (host)
struct PadTest {
    const bool on = std::getenv("RAC1_WIIU_PAD_TEST") != nullptr && std::atoi(std::getenv("RAC1_WIIU_PAD_TEST")) != 0;
    OSTime sampled = 0;                              // the state's own time: when a read took it from VPAD
    uint32_t reads = 0, fresh = 0, menu_fresh = 0;   // the game's reads, those with a new sample, the samples the menu's reads took
    uint32_t late = 0;                               // the game's reads whose state was older than two frames
    double sum = 0.0, most = 0.0;                    // the state's age at the game's reads, ms
    void game(bool got) {
        if (!on) return;
        const OSTime now = OSGetTime();
        if (got) sampled = now, ++fresh;
        const double age = sampled == 0 ? 0.0 : static_cast<double>(OSTicksToMicroseconds(now - sampled)) / 1000.0;
        sum += age;
        if (age > most) most = age;
        if (age > 33.4) ++late;
        if (++reads < 600) return;
        std::printf("[pads] %u reads of the GamePad by the game: %u with a new sample, its state %.1f ms old on average, %.1f ms at most, %u times older than two frames; %u samples taken by the debug menu\n", reads, fresh,
                    sum / reads, most, late, menu_fresh);
        reads = fresh = menu_fresh = late = 0;
        sum = most = 0.0;
    }
};
PadTest g_test;
// (RAC1_WIIU_PAD_SHARED=0: the debug menu reads VPAD for itself, as before 2026-12-26)
const bool g_shared = std::getenv("RAC1_WIIU_PAD_SHARED") == nullptr || std::atoi(std::getenv("RAC1_WIIU_PAD_SHARED")) != 0;

// one pad's state merged into the host's (hi::merge_pad: the buttons OR'ed, the stick deflected furthest)
template <size_t N>
void merge(hi::HostState& st, const Map (&map)[N], uint32_t hold, float lx, float ly, float rx, float ry, bool zl, bool zr) {
    bool buttons[15] = {};
    for (const Map& m : map) buttons[m.button] = (hold & m.bit) != 0;
    // (the sticks up positive, GLFW's down positive; ZL / ZR digital: the triggers -1 or 1)
    const float axes[6] = {lx, -ly, rx, -ry, zl ? 1.0f : -1.0f, zr ? 1.0f : -1.0f};
    hi::merge_pad(st, buttons, axes);
    st.pad_present = true;
}
}  // namespace

// The GamePad read, for whoever needs it - the game's pads and the debug menu: its latest state, true while it is there. VPADRead hands
// each sample (one every ~5 ms) out once, to the first who asks: the debug menu, which read VPAD for itself whenever the game thread was
// between two steps, took the samples the game was about to read, and the game went on with the state it had - for many frames when the
// step is short (the pause menu, a quiet scene): the GamePad's buttons answered late, at random, and a Classic / Pro Controller's never
// (2026-12-26, Daino's play). Now a sample read by one is seen by both. A read with no new sample keeps the state: taken as "nothing
// held", a held button was released and pressed again (a menu moving two places) and a short press could fall in a read that saw none.
// (One read at a time: the two are on different threads.)
bool rac1_wiiu_vpad(VPADStatus* out, bool menu) {
    std::lock_guard<std::mutex> lk(g_last_m);
    VPADStatus nv{};
    VPADReadError ve = VPAD_READ_SUCCESS;
    bool got;
    if (g_touch_on) {
        static VPADStatus all[16];  // (the newest first)
        const uint32_t n = std::min<uint32_t>(static_cast<uint32_t>(VPADRead(VPAD_CHAN_0, all, 16, &ve)), 16u);
        got = n >= 1 && ve == VPAD_READ_SUCCESS;
        if (got) nv = all[0];
        for (uint32_t i = got ? n : 0; i-- > 0;) {
            if (g_touch_n == 64) std::memmove(g_touch, g_touch + 1, 63 * sizeof g_touch[0]), g_touch_n = 63;
            g_touch[g_touch_n++] = all[i].tpNormal;
        }
    } else {
        got = VPADRead(VPAD_CHAN_0, &nv, 1, &ve) == 1 && ve == VPAD_READ_SUCCESS;
    }
    if (menu && !g_shared) {  // (as before: the sample kept for the menu alone)
        if (got) ++g_test.menu_fresh, *out = nv;
        return got;
    }
    if (got) {
        g_last_v = nv;
        g_last_ok = true;
    } else if (ve != VPAD_READ_NO_SAMPLES) {
        g_last_ok = false;  // (the GamePad gone)
    }
    if (menu) {
        if (got) ++g_test.menu_fresh, g_test.sampled = OSGetTime();
    } else {
        g_test.game(got);
    }
    if (g_last_ok) *out = g_last_v;
    return g_last_ok;
}

// Merge all controllers in solo. Local reserves seats in connection order.
hi::HostState rac1_wiiu_pad_state() {
    hi::HostState st;
    // (a read with no new sample - KPAD samples less often than VPAD, and a late host frame reads them once for each of the game
    // frames it runs, back to back - keeps the last state read: rac1_wiiu_vpad)
    VPADStatus v{};
    const bool v_ok = rac1_wiiu_vpad(&v, false);
    // (Daino's quit: the GamePad's Minus held a second ends the game by itself - its main returns, the way back to the menu that works;
    // closing from the HOME menu hung the console, 2026-10-28)
    {
        static OSTime held_since = 0;
        const bool minus = v_ok && (v.hold & VPAD_BUTTON_MINUS) != 0;
        if (!minus) held_since = 0;
        else if (held_since == 0) held_since = OSGetTime();
        else if (!g_quit_asked.load() && OSTicksToMilliseconds(OSGetTime() - held_since) >= 1000) {
            g_quit_asked = true;
            VPADStopMotor(VPAD_CHAN_0);
            std::printf("[wiiu] Minus held: the game ends\n");
        }
    }
    const bool split = rac1::g_split_views >= 2;
    static rac1::WiiuSeats seats;
    auto gamepad = [&](hi::HostState& pad) {
        merge(pad, kVpad, v.hold, v.leftStick.x, v.leftStick.y, v.rightStick.x, v.rightStick.y,
              (v.hold & VPAD_BUTTON_ZL) != 0, (v.hold & VPAD_BUTTON_ZR) != 0);
    };
    if (split) g_second = {};
    else {
        if (seats.players[0]) seats = {};
        if (v_ok) gamepad(st);
    }
    if (!g_kpad) {
        KPADInit();
        WPADEnableURCC(TRUE);  // (the Pro Controller)
        g_kpad = true;
    }
    for (int c = 0; c < 4; ++c) {
        static KPADStatus last[4] = {};
        static bool last_ok[4] = {};
        KPADStatus nk{};
        KPADError ke = KPAD_ERROR_OK;
        if (KPADReadEx(static_cast<KPADChan>(c), &nk, 1, &ke) >= 1 && ke == KPAD_ERROR_OK) {
            last[c] = nk;
            last_ok[c] = true;
        } else if (ke != KPAD_ERROR_NO_SAMPLES) {
            last_ok[c] = false;  // (no controller on the channel)
        }
        if (!last_ok[c]) continue;
        const KPADStatus& k = last[c];
        if (k.extensionType != WPAD_EXT_PRO_CONTROLLER && k.extensionType != WPAD_EXT_CLASSIC && k.extensionType != WPAD_EXT_MPLUS_CLASSIC) continue;
        int seat = 1;
        if (split) {
            WPADAddress address{};
            WPADGetAddress(static_cast<WPADChan>(c), &address);
            seat = seats.seat(rac1::WiiuSeats::controller(address.btDeviceAddress, c));
            if (!seat) continue;
        }
        auto& pad = seat == 2 ? g_second : st;
        if (k.extensionType == WPAD_EXT_PRO_CONTROLLER)
            merge(pad, kPro, k.pro.hold, k.pro.leftStick.x, k.pro.leftStick.y, k.pro.rightStick.x, k.pro.rightStick.y, (k.pro.hold & WPAD_PRO_TRIGGER_ZL) != 0,
                  (k.pro.hold & WPAD_PRO_TRIGGER_ZR) != 0);
        else if (k.extensionType == WPAD_EXT_CLASSIC || k.extensionType == WPAD_EXT_MPLUS_CLASSIC)
            merge(pad, kClassic, k.classic.hold, k.classic.leftStick.x, k.classic.leftStick.y, k.classic.rightStick.x, k.classic.rightStick.y,
                  (k.classic.hold & WPAD_CLASSIC_BUTTON_ZL) != 0, (k.classic.hold & WPAD_CLASSIC_BUTTON_ZR) != 0);
    }
    if (split && v_ok) {
        const int seat = seats.seat(rac1::WiiuSeats::gamepad);
        if (seat) gamepad(seat == 2 ? g_second : st);
    }
    return st;
}

hi::HostState rac1_wiiu_second_pad() { return g_second; }

// the game asked to end by itself (the GamePad debug menu's "Exit game"; the Minus button held does the same)
void rac1_wiiu_quit() {
    g_quit_asked = true;
    VPADStopMotor(VPAD_CHAN_0);
}

// (the touches kept from now on, or no more)
// the GamePad answered the last time it was asked
bool rac1_wiiu_gamepad_there() {
    std::lock_guard<std::mutex> lk(g_last_m);
    return g_last_ok;
}
void rac1_wiiu_touches_keep(bool on) {
    std::lock_guard<std::mutex> lk(g_last_m);
    g_touch_on = on;
    g_touch_n = 0;
}
// the touches since the last call, the oldest first: how many (at most `max`: the last ones)
int rac1_wiiu_touches(VPADTouchData* out, int max) {
    std::lock_guard<std::mutex> lk(g_last_m);
    const int n = std::min(max, g_touch_n);
    std::memcpy(out, g_touch + (g_touch_n - n), static_cast<size_t>(n) * sizeof out[0]);
    g_touch_n = 0;
    return n;
}

// the GamePad's last sample read, without a read (false: none, or the GamePad gone)
bool rac1_wiiu_last_vpad(VPADStatus* out) {
    std::lock_guard<std::mutex> lk(g_last_m);
    if (g_last_ok) *out = g_last_v;
    return g_last_ok;
}

// a host frame's picture (wiiu_gfx.cpp) and ProcUI (the HOME menu handled meanwhile): false when the application is to close
void wiiu_gfx_frame();  // wiiu_gfx.cpp (nothing without the picture)
bool rac1_wiiu_frame() {
    wiiu_gfx_frame();
    return wiiu_proc_running() && !g_quit_asked.load();
}
