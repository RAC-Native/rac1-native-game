// The game's window as a desktop's window, and what a crash does to it: see host_window.h. Host code.
#include "host_window.h"

#include "update_check.h"

#include <rac/crash/crash.h>

#include <GLFW/glfw3.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

namespace rac1 {

namespace {

#ifdef _WIN32
std::atomic<HWND> g_hwnd{nullptr};

// orig: (host) the game crashed: the window out of the way, the monitor's desktop mode back. From any thread: the window's own
// may be the one stuck. ShowWindowAsync and the display settings call never wait for it; the process's end destroys the window anyway
void out_of_the_way() {
    if (HWND h = g_hwnd.load(); h != nullptr) ShowWindowAsync(h, SW_HIDE);
    ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);  // (a fullscreen mode of its own: the desktop's back)
}
#endif

}  // namespace

// orig: (host) see host_window.h
bool host_crash_start(bool message) {
    static std::string version;
    version = update_check::version_text();
    rac::crash::Options o;
    o.title = "Ratchet & Clank";
    o.version = version.c_str();
    o.report_url = "https://github.com/RAC-Native/rac1-native-game/issues";
    o.message = message;
#ifdef _WIN32
    o.on_crash = out_of_the_way;
#endif
    return rac::crash::start(o);
}

// (0.8.2's window handling - the fullscreen window taken out of the topmost band each frame, the focus asked at the start -
// broke the mouse on some Windows systems, #175: off again unless RAC1_WINDOW_NOT_TOPMOST=1)
static bool window_not_topmost() {
    static const bool on = [] { const char* e = std::getenv("RAC1_WINDOW_NOT_TOPMOST"); return e != nullptr && e[0] == '1'; }();
    return on;
}

// orig: (host) see host_window.h
void host_window_created(GLFWwindow* w) {
#ifdef _WIN32
    HWND h = w != nullptr ? glfwGetWin32Window(w) : nullptr;
    g_hwnd.store(h);
#endif
    if (!window_not_topmost()) return;
    host_window_frame(w);
#ifdef _WIN32
    // (no longer topmost, a window that did not get the focus at its start would open behind the others: asked to the front
    // once - Windows allows it to a game started by the player, from the launcher or a click - else its taskbar button
    // flashes until it is clicked)
    if (h != nullptr && GetForegroundWindow() != h && !SetForegroundWindow(h)) {
        FLASHWINFO fi{sizeof fi, h, FLASHW_TRAY | FLASHW_TIMERNOFG, 0, 0};
        FlashWindowEx(&fi);
    }
#endif
}

// orig: (host) see host_window.h
void host_window_frame(GLFWwindow* w) {
#ifdef _WIN32
    if (w == nullptr || !window_not_topmost()) return;
    HWND h = glfwGetWin32Window(w);
    if (h == nullptr) return;
    if ((GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0) return;
    // (its place and size, its focus kept: only out of the topmost band)
    SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    static int said = 0;
    if (said++ < 3) std::printf("[window] the fullscreen window made an ordinary one (not always on top)\n");
#else
    (void)w;
#endif
}

}  // namespace rac1
