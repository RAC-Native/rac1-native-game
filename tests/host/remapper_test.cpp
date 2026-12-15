// tests/host/remapper_test.cpp — the Controls page's rebinding (src/host/host_input.h, Remapper): an input that is never let
// go does not hold the menu for ever (#191), Mouse 4 / 5 are bound as any other input. Host code only, no window:
//   cmake --build build --target remapper_test && ./build/remapper_test
#include <host/host_input.h>

#include <platform/platform.h>

#include <GLFW/glfw3.h>

#include <cstdio>

namespace hi = rac1::host_input;

// (host_input.cpp's reading and writing of the controls file alone asks for them: not called here)
// orig: (none) — test
std::filesystem::path rac1::platform::config_dir() { return {}; }
// orig: (none) — test
std::FILE* rac1::platform::open_file(const std::filesystem::path&, const char*) { return nullptr; }

namespace {
int g_failed = 0;

// orig: (none) — test: one check
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

// orig: (none) — test: frames of `s` until the game has its pad back (at most 2000)
int frames_until_back(hi::Remapper& r, hi::Bindings& b, const hi::HostState& s) {
    for (int i = 0; i < 2000; ++i)
        if (!r.frame(b, s)) return i;
    return -1;
}

// orig: (none) — test: the Controls page's row of a button
int row_of(hi::PadControl c) {
    for (int i = 0; i < hi::kRemapRowCount; ++i)
        if (hi::remap_row(i).count == 1 && hi::remap_row(i).controls[0] == c) return i;
    return 0;
}
}  // namespace

// orig: (none) — test
int main() {
    const int square = row_of(hi::PadControl::kSquare), triangle = row_of(hi::PadControl::kTriangle);
    const hi::Device kbm = hi::Device::kKeyboardMouse;
    hi::HostState idle, stuck_pad, stuck_mouse;
    stuck_pad.pad_present = true;
    stuck_pad.pad_buttons[GLFW_GAMEPAD_BUTTON_A] = true;  // (a pad gone silent while Cross was held)
    stuck_mouse.mouse_buttons[GLFW_MOUSE_BUTTON_5] = true;

    for (const int m : {GLFW_MOUSE_BUTTON_4, GLFW_MOUSE_BUTTON_5}) {  // pressed and let go, as anyone does
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(m == GLFW_MOUSE_BUTTON_4 ? square : triangle, kbm);
        hi::HostState press;
        press.mouse_buttons[m] = true;
        for (int i = 0; i < 5; ++i) r.frame(b, idle);
        for (int i = 0; i < 5; ++i) r.frame(b, press);
        const hi::PadControl c = m == GLFW_MOUSE_BUTTON_4 ? hi::PadControl::kSquare : hi::PadControl::kTriangle;
        const auto v = hi::device_inputs(b, c, kbm);
        check(r.take_result(nullptr) == hi::Remapper::Result::kDone && v.size() == 1 && v[0].kind == hi::InputKind::kMouseButton && v[0].code == m &&
                  frames_until_back(r, b, idle) == 1,
              m == GLFW_MOUSE_BUTTON_4 ? "Mouse 4 bound, the pad back at once" : "Mouse 5 bound, the pad back at once");
    }
    {
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(square, kbm);
        check(frames_until_back(r, b, stuck_mouse) >= 0 && r.take_result(nullptr) == hi::Remapper::Result::kCancelled,
              "a mouse button never let go: the rebinding is cancelled and the game gets its pad back");
    }
    {
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(square, hi::Device::kPad);
        check(frames_until_back(r, b, stuck_pad) >= 0 && r.take_result(nullptr) == hi::Remapper::Result::kCancelled,
              "a pad button never let go, rebinding the pad: cancelled, the pad back");
    }
    {  // a stuck pad, and the mouse rebound
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(triangle, kbm);
        for (int i = 0; i < 200; ++i) r.frame(b, stuck_pad);
        hi::HostState both = stuck_pad;
        both.mouse_buttons[GLFW_MOUSE_BUTTON_5] = true;
        r.frame(b, both);
        check(r.take_result(nullptr) == hi::Remapper::Result::kDone, "a pad button never let go: Mouse 5 can still be bound");
        check(frames_until_back(r, b, stuck_pad) >= 0, "... and the game gets its pad back");
    }
    {  // the release after the end: the new input held long
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(square, kbm);
        r.frame(b, idle);
        r.frame(b, stuck_mouse);
        check(r.take_result(nullptr) == hi::Remapper::Result::kDone && frames_until_back(r, b, stuck_mouse) >= 60,
              "the new input held on: the pad idle a while, then back");
    }
    {  // nothing pressed
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(square, kbm);
        const int n = frames_until_back(r, b, idle);
        check(n >= hi::Remapper::kTimeoutFrames && n < hi::Remapper::kTimeoutFrames + 10, "nothing pressed: cancelled after kTimeoutFrames");
    }
    std::printf("%s\n", g_failed == 0 ? "all passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}
