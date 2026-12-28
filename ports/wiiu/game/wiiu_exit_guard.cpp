// A console that stops on its way back to the menu says nothing: the log is closed by then. (2026-12-27: twice after a game hosted from the
// title, every step of ours done and the menu never there.) Here the steps past the game's end are kept, down to wut's own last ones, and
// a thread above all others, when the end takes too long, writes them in exit.txt on the SD card - by a file client of this file's own,
// the C library's is closed before the end - with where every thread of the program is, the plugins' too (they live in it), and restarts
// the console: the system's own way first, which needs the program to end, then the hardware's (2026-12-28, tried on a made-up stall: the
// menu back 25 s later).
#include "wiiu_exit_guard.h"

#include "wiiu_stuck.h"

#include <coreinit/debug.h>
#include <coreinit/filesystem_fsa.h>
#include <coreinit/launch.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <mocha/mocha.h>
#include <nn/ac.h>
#include <nsysnet/_socket.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
void __fini_wut_devoptab();
void __fini_wut_newlib();
int RemoveDevice(const char* name);
}

namespace {
constexpr const char* kFile = "/vol/external01/rac1-native/exit.txt";
int g_log = 0, g_seconds = 0, g_restart = 0, g_stall = 0;
int g_fsa = -1;
OSTime g_from = 0;
OSMutex g_lock;
OSThread g_guard __attribute__((aligned(16))), g_restarter __attribute__((aligned(16)));
alignas(16) unsigned char g_guard_stack[24 * 1024], g_restarter_stack[16 * 1024];

struct Step {
    const char* s;
    unsigned ms;
};
Step g_steps[24];  // (the end's steps so far, told when it does not end)
int g_steps_n = 0;

int number(const char* name) {
    const char* e = std::getenv(name);
    return e != nullptr ? std::atoi(e) : 0;
}
void put(const char* s) {
    OSReport("rac1-wiiu: end: %s\n", s);
    if (g_fsa < 0) return;
    alignas(64) static char line[896];
    OSLockMutex(&g_lock);
    const int n = std::snprintf(line, sizeof line, "%6u ms: %s\n", static_cast<unsigned>(OSTicksToMilliseconds(OSGetSystemTime() - g_from)), s);
    FSAFileHandle f = 0;
    if (n > 0 && FSAOpenFileEx(g_fsa, kFile, "a", static_cast<FSMode>(0x666), static_cast<FSOpenFileFlags>(0), 0, &f) == FS_ERROR_OK) {
        FSAWriteFile(g_fsa, line, 1, static_cast<std::uint32_t>(n) < sizeof line ? static_cast<std::uint32_t>(n) : sizeof line - 1, f, 0);
        FSACloseFile(g_fsa, f);
    }
    OSUnlockMutex(&g_lock);
}
void flush() {
    if (g_fsa >= 0) FSAFlushVolume(g_fsa, "/vol/external01");
}

void open_file() {
    OSInitMutex(&g_lock);
    g_from = OSGetSystemTime();
    FSAInit();
    g_fsa = FSAAddClient(nullptr);
}
int restarter_main(int, const char**);
bool make_restarter() {
    static bool made = false;
    if (made) return true;
    if (!OSCreateThread(&g_restarter, restarter_main, 0, nullptr, g_restarter_stack + sizeof g_restarter_stack, sizeof g_restarter_stack, 1, OS_THREAD_ATTRIB_AFFINITY_ANY)) return false;
    OSSetThreadName(&g_restarter, "rac1 restart");
    return made = true;
}

int guard_main(int seconds, const char**) {
    for (int i = 0; i < seconds * 10; ++i) OSSleepTicks(OSMillisecondsToTicks(100));
    char line[160];
    for (int i = 0; g_log == 0 && i < g_steps_n; ++i) {
        std::snprintf(line, sizeof line, "(at %u ms) %s", g_steps[i].ms, g_steps[i].s);
        put(line);
    }
    std::snprintf(line, sizeof line, "NOT FINISHED in %d s: every thread", seconds);
    put(line);
    flush();
    OSResumeThread(&g_restarter);  // (it waits a little: a thread that cannot be stopped, or a name's search that waits, keeps this one from here on)
    wiiu_stuck_tell(put, kStuckStopped);
    flush();
    wiiu_stuck_tell(put, kStuckRunning);
    flush();
    wiiu_stuck_tell(put, kStuckNames);
    put("all told");
    flush();
    return 0;
}
int restarter_main(int, const char**) {
    OSSleepTicks(OSSecondsToTicks(8));
    if (g_restart == 0) return 0;
    if (g_restart != 2) {
        put("the system asked for a restart");
        flush();
        OSLaunchTitlel(OS_TITLE_ID_REBOOT, 0);
        OSSleepTicks(OSSecondsToTicks(15));
        put("still here");
    }
    put("the hardware's reset");
    flush();
    OSSleepTicks(OSSecondsToTicks(1));
    if (Mocha_InitLibrary() == MOCHA_RESULT_SUCCESS) {
        std::uint32_t reset = 1;
        std::int32_t r = 0;
        const int rc = Mocha_IOSUCallSVC(0x72, &reset, 1, &r);  // (IOS_Shutdown: 0 off, 1 the hardware reset)
        char line[64];
        OSSleepTicks(OSSecondsToTicks(3));
        std::snprintf(line, sizeof line, "still here: %d, %d", rc, static_cast<int>(r));
        put(line);
    } else {
        put("no Mocha");
    }
    flush();
    return 0;
}
}  // namespace

void wiiu_exit_step(const char* s) {
    if (g_steps_n < 24) {
        g_steps[g_steps_n].s = s;
        g_steps[g_steps_n++].ms = static_cast<unsigned>(OSTicksToMilliseconds(OSGetSystemTime() - g_from));
    }
    if (g_log != 0) put(s);
}
bool wiiu_exit_told() { return g_fsa >= 0; }
void wiiu_exit_note(const char* format, ...) {
    if (g_fsa < 0) return;
    char s[512];
    va_list a;
    va_start(a, format);
    std::vsnprintf(s, sizeof s, format, a);
    va_end(a);
    put(s);
}
void wiiu_exit_guard_start() {
    g_log = number("RAC1_WIIU_EXIT_LOG");
    g_seconds = number("RAC1_WIIU_EXIT_GUARD");
    g_restart = number("RAC1_WIIU_EXIT_RESTART");
    g_stall = number("RAC1_WIIU_EXIT_STALL");
    if (g_log == 0 && g_seconds <= 0) return;
    open_file();
    if (g_seconds <= 0 || !make_restarter()) return;
    if (!OSCreateThread(&g_guard, guard_main, g_seconds, nullptr, g_guard_stack + sizeof g_guard_stack, sizeof g_guard_stack, 2, OS_THREAD_ATTRIB_AFFINITY_ANY)) return;
    OSSetThreadName(&g_guard, "rac1 end");
    OSResumeThread(&g_guard);
}
void wiiu_restart(const char* why) {
    if (g_fsa < 0) open_file();
    put(why);
    flush();
    if (g_restart == 0) g_restart = 1;
    if (make_restarter()) OSResumeThread(&g_restarter);
}

// wut's last steps, its own ones in its order (crt/wut_crt.c, wutsocket's wut_socket.c: both weak there), each told
extern "C" void __fini_wut_socket() {
    wiiu_exit_step("the network's connection to be closed");
    ACClose();
    wiiu_exit_step("the connection closed");
    ACFinalize();
    RemoveDevice("soc:");
    wiiu_exit_step("the sockets' library to be closed");
    socket_lib_finish();
    wiiu_exit_step("the sockets' library closed");
}
extern "C" void __fini_wut() {
    wiiu_exit_step("the C library's end");
    if (g_log > 1) wiiu_stuck_tell(put, kStuckStopped);
    __fini_wut_socket();
    __fini_wut_devoptab();
    wiiu_exit_step("the files' library closed");
    __fini_wut_newlib();
    if (g_stall > 0) {
        wiiu_exit_step("(a stall, for the test)");
        OSSleepTicks(OSSecondsToTicks(g_stall));
        wiiu_exit_step("(the stall is over)");
    }
    wiiu_exit_step("the program given back to the system");
    if (g_log != 0) flush();
}
