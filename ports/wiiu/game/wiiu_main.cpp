// The Wii U's entry: the game's host (src/host/orig_main.cpp, its main renamed rac1_orig_main) run with the settings of
// rac1-native/run.cfg on the SD card (KEY=VALUE lines, the RAC1_* variables of docs/env-vars.md; RAC1_HEADLESS and
// RAC1_NO_GRAPHICS always on), its output in rac1-native/run.log (stderr in run.err.log), the game's data beside it (rac1-native/assets/: the
// disc image, the boot executable and the level maps the setup made on the PC from the player's own disc). Then back
// to the Wii U Menu.
#include <nn/act.h>
#include <nn/save.h>
#include <coreinit/debug.h>
#include <coreinit/foreground.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <proc_ui/procui.h>
#include <sysapp/launch.h>
#include <whb/log.h>
#include <whb/log_console.h>
#include <whb/log_udp.h>
#include <whb/proc.h>
#include <coreinit/event.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <unistd.h>

#include <game/render/render_view.h>
#include <platform/pinned_thread.h>
#include <runtime/ee/game_thread.h>
#include "wiiu_ee_map.h"
#include "wiiu_on_main.h"
#include "wiiu_heap.h"
#include "wiiu_stacks.h"
#include "wiiu_exit_guard.h"
#include "wiiu_slow.h"
#include "wiiu_stuck.h"
#include "wiiu_net_thread.h"
#include "wiiu_three.h"
#include "wiiu_log.h"
namespace rac1::mp { void lobby_end(); }  // (net_lobby.h)

#include <exception>
#include <typeinfo>

int rac1_orig_main(int argc, char** argv);
void wiiu_net_probe();  // wiiu_net_probe.cpp (RAC1_WIIU_UDP_PROBE)
void wiiu_usb_setup();  // (wiiu_usb.cpp)
unsigned rac1_wiiu_atomic_stores();  // (wiiu_stubs.cpp)
void wiiu_sampler_start();  // wiiu_sampler.cpp
void wiiu_sampler_stop();
bool wiiu_gfx_wanted();  // wiiu_gfx.cpp: the picture (RAC1_WIIU_GFX=1)
bool wiiu_gfx_start();
void wiiu_gfx_stop();
void wiiu_gfx_frame();
void wiiu_gfx_game_ended();
void wiiu_gfx_foreground(bool on);
void rac1_wiiu_debug_tools_gate(int argc, char** argv);  // (src/host/orig_main.cpp)
void rac1_wiiu_gl_none();  // wiiu_gl_none.cpp: the OpenGL entry points' stand-ins

// ---- What goes wrong before main or outside it, on the UDP log (port 4405) ----
// The return addresses up the stack (the PowerPC back chain: r1 points at the caller's frame, its LR saved at +4), with
// this function's own address beside them: the loader moves the code, `addr - here + here's ELF address` finds it in
// the ELF.
// (OSReport does not reach the UDP log once the game runs: the lines go to WHBLogPrintf too, which has no handler yet
// before main)
static void log_backtrace(const char* why) {
    OSReport("rac1-wiiu: %s; log_backtrace at %p\n", why, reinterpret_cast<void*>(&log_backtrace));
    WHBLogPrintf("rac1-wiiu: %s; log_backtrace at %p", why, reinterpret_cast<void*>(&log_backtrace));
    uintptr_t* fp = static_cast<uintptr_t*>(__builtin_frame_address(0));
    for (int i = 0; i < 24 && fp != nullptr && (reinterpret_cast<uintptr_t>(fp) & 3) == 0; ++i) {
        const uintptr_t lr = fp[1];
        OSReport("rac1-wiiu:   #%d %08x\n", i, static_cast<unsigned>(lr));
        WHBLogPrintf("rac1-wiiu:   #%d %08x", i, static_cast<unsigned>(lr));
        fp = reinterpret_cast<uintptr_t*>(fp[0]);
    }
    {  // (for crash.txt; and on the way out, the log closed, a line of the end's own file)
        char s[480];
        int n = std::snprintf(s, sizeof s, "%s in the thread %s; log_backtrace at %p; from", why, OSGetThreadName(OSGetCurrentThread()) != nullptr ? OSGetThreadName(OSGetCurrentThread()) : "?",
                              reinterpret_cast<void*>(&log_backtrace));
        fp = static_cast<uintptr_t*>(__builtin_frame_address(0));
        for (int i = 0; i < 24 && fp != nullptr && (reinterpret_cast<uintptr_t>(fp) & 3) == 0 && n < static_cast<int>(sizeof s) - 12; ++i) {
            n += std::snprintf(s + n, sizeof s - static_cast<size_t>(n), " %08x", static_cast<unsigned>(fp[1]));
            fp = reinterpret_cast<uintptr_t*>(fp[0]);
        }
        wiiu_fall_line(s);
        if (wiiu_exit_told()) wiiu_exit_note("%s", s);
    }
}
// After a failure we can catch (an exception, an abort of our own code; a page fault, a jump to no code or an instruction that is none,
// through wiiu_ee_map.cpp's handler): back to the Wii U Menu instead of a stopped console. (An OS error still shows Aroma's screen:
// power-cycle then.)
static bool g_proc_up = false;  // (WHBProcInit done: the menu reachable)
// ProcUI over: its exit seen (HOME's "close software"). WHBProcIsRunning then shuts ProcUI down (ProcUIShutdown) - and on
// every later call processes its messages again, after that shutdown: ProcUIProcessMessages(TRUE) waits for a message that
// never comes. The console hung there on its way back to the menu (2026-10-28: the log's last line "the game's main
// returned", the next one never written). So no WHBProcIsRunning once ProcUI is over: proc_running.
static volatile bool g_proc_exit = false;
static uint32_t on_proc_exit(void*) {
    g_proc_exit = true;
    return 0;
}
// the picture's foreground (ProcUI's release / acquire: the HOME menu, the exit): no frame drawn without it (wiiu_gfx_frame)
static uint32_t on_proc_release(void*) {
    wiiu_gfx_foreground(false);
    return 0;
}
static uint32_t on_proc_acquire(void*) {
    wiiu_gfx_foreground(true);
    return 0;
}
static OSThread* g_main_thread = nullptr;

// ---- The host's frame on core 2, the game's update on core 1 (RAC1_WIIU_SWAP=1) ----
// Core 1's L2 cache is 2 MB, cores 0 and 2 have 512 KB: the update, which walks the most memory of all, is given core 1; the host's frame
// and GX2 get a thread of their own on core 2 ("rac1 host": everything main() did past its settings). The system's main thread stays
// where it is, on core 1, asleep: ProcUI (and the way back to the menu, and AX's start) answers to it alone, so the host asks it.
static OSThread* g_host_thread = nullptr;  // (null: the main thread is the host's)
static struct {
    OSEvent ask, done;
    void (*fn)(void*) = nullptr;
    void* arg = nullptr;
} g_ask;
void wiiu_on_main(void (*fn)(void*), void* arg) {
    if (g_host_thread == nullptr || OSGetCurrentThread() != g_host_thread) return fn(arg);
    g_ask.fn = fn;
    g_ask.arg = arg;
    OSSignalEvent(&g_ask.ask);
    OSWaitEvent(&g_ask.done);
}
bool wiiu_proc_running() {
    bool r = false;
    wiiu_on_main([](void* p) { *static_cast<bool*>(p) = g_proc_up && !g_proc_exit && ProcUIIsRunning() && WHBProcIsRunning(); }, &r);
    return r;
}
static bool proc_running() { return wiiu_proc_running(); }
[[noreturn]] static void back_to_menu(const char* why) {
    if (g_host_thread != nullptr && OSGetCurrentThread() == g_host_thread) {  // (the main thread takes the program there, and does not come back)
        wiiu_on_main([](void* p) { back_to_menu(static_cast<const char*>(p)); }, const_cast<char*>(why));
        for (;;) OSSuspendThread(OSGetCurrentThread());
    }
    if (g_main_thread != nullptr && OSGetCurrentThread() != g_main_thread) {
        // (only the main thread can take the program to the menu, ProcUI's rule; another one stops here: the console is not stopped with
        // it - what runs beside the game, the SD card's server too, still answers)
        OSReport("rac1-wiiu: %s: this thread stops here\n", why);
        WHBLogPrintf("rac1-wiiu: %s: this thread stops here", why);
        wiiu_exit_note("%s: this thread stops here", why);
        wiiu_fall_tell(why);
        for (;;) OSSuspendThread(OSGetCurrentThread());
    }
    OSReport("rac1-wiiu: %s: back to the menu\n", why);
    wiiu_exit_note("%s: back to the menu", why);
    std::fflush(stdout);
    if (!wiiu_exit_told()) wiiu_fall_tell(why);  // (a fault on the way out is told in exit.txt: the game was over)
    wiiu_log_sync();
    static bool once = false;
    if (!once && g_proc_up) {
        once = true;
        if (proc_running()) {
            SYSLaunchMenu();
            while (proc_running()) OSSleepTicks(OSMillisecondsToTicks(16));
        }
        wiiu_ee_map_stop();
        WHBProcShutdown();
    }
    wiiu_exit_step("the program given back to the system at once");
    std::_Exit(1);
}
static void on_terminate() {
    if (std::exception_ptr e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& x) {
            OSReport("rac1-wiiu: uncaught exception %s: %s\n", typeid(x).name(), x.what());
        } catch (...) {
            OSReport("rac1-wiiu: uncaught exception (not a std::exception)\n");
        }
    }
    log_backtrace("terminate");
    back_to_menu("terminate");
}
extern "C" void __real_abort();
extern "C" void __wrap_abort() {  // (-Wl,--wrap=abort)
    log_backtrace("abort");
    back_to_menu("abort");
}
// Every C++ throw, with where it came from, on the log (-Wl,--wrap=__cxa_throw): the game's errors are exceptions, and
// most of the Wii U's are a field read in the wrong byte order somewhere
extern "C" [[noreturn]] void __real___cxa_throw(void*, void*, void (*)(void*));
extern "C" [[noreturn]] void __wrap___cxa_throw(void* obj, void* tinfo, void (*dest)(void*)) {
    log_backtrace("throw");
    __real___cxa_throw(obj, tinfo, dest);
}

// (among the static constructors: the terminate handler. The static constructors run before main opens the UDP log, so these first
// lines go through OSReport, the system's log: Aroma's LoggingModule sends it on UDP 4405 with its own socket)
__attribute__((constructor(101))) static void early_init() {
    OSReport("rac1-wiiu: static initialisation\n");
    std::set_terminate(on_terminate);
}
__attribute__((constructor(65535))) static void late_init() { OSReport("rac1-wiiu: static initialisation done\n"); }

// (RAC1_WIIU_WATCHDOG=<seconds>) a thread on core 2 that every so often stops the game's thread for an instant and logs
// where it is: its pc, lr and the return addresses up its stack (copied while it is stopped, printed after it runs again,
// so a lock it holds cannot stop the watchdog too). For a game that hangs without a crash.
namespace {
OSThread* g_game_thread = nullptr;
OSThread g_watchdog;
volatile bool g_watchdog_over = false;
bool g_watchdog_up = false;
alignas(16) unsigned char g_watchdog_stack[16 * 1024];
int watchdog_main(int seconds, const char**) {
    for (int tick = 1;; ++tick) {
        for (int i = 0; i < seconds * 10 && !g_watchdog_over; ++i) OSSleepTicks(OSMillisecondsToTicks(100));
        if (g_watchdog_over) break;
        uint32_t pc = 0, lr = 0, sp = 0, chain[16] = {};
        OSSuspendThread(g_game_thread);
        while (!OSIsThreadSuspended(g_game_thread)) OSSleepTicks(OSMillisecondsToTicks(1));
        pc = g_game_thread->context.srr0;
        lr = g_game_thread->context.lr;
        sp = g_game_thread->context.gpr[1];
        // (the back chain climbs the stack, a frame at a time: a value that does not is no chain, and reading there would end the program)
        uintptr_t fp = sp;
        for (int i = 0; i < 16 && fp >= 0x01000000u && (fp & 3) == 0; ++i) {
            const uint32_t* f = reinterpret_cast<const uint32_t*>(fp);
            chain[i] = f[1];
            if (f[0] <= fp || f[0] - fp > 0x00100000u) break;
            fp = f[0];
        }
        OSResumeThread(g_game_thread);
        // (the UDP log too: OSReport alone did not reach it)
        OSReport("rac1-wiiu: watchdog %d s: pc %08x lr %08x sp %08x\n", tick * seconds, pc, lr, sp);
        WHBLogPrintf("rac1-wiiu: watchdog %d s: pc %08x lr %08x sp %08x", tick * seconds, pc, lr, sp);
        for (int i = 0; i < 16 && chain[i] != 0; ++i) {
            OSReport("rac1-wiiu:   ^%d %08x\n", i, chain[i]);
            WHBLogPrintf("rac1-wiiu:   ^%d %08x", i, chain[i]);
        }
    }
    return 0;
}
void watchdog_start(int seconds) {
    g_game_thread = OSGetCurrentThread();
    if (!OSCreateThread(&g_watchdog, watchdog_main, seconds, nullptr, g_watchdog_stack + sizeof g_watchdog_stack,
                        sizeof g_watchdog_stack, 10, OS_THREAD_ATTRIB_AFFINITY_CPU2))
        return;
    OSSetThreadName(&g_watchdog, "rac1 watchdog");
    OSResumeThread(&g_watchdog);
    g_watchdog_up = true;
}
// (before the way back to the menu: the main thread stopped by it while the program ends would never run again)
void watchdog_stop() {
    if (!g_watchdog_up) return;
    g_watchdog_over = true;
    OSJoinThread(&g_watchdog, nullptr);
    g_watchdog_up = false;
}
void last_step(const char* s) { wiiu_exit_step(s); }  // (a test run's: wiiu_exit_guard.h)
struct EndOfObjects {  // (one of the first destroyed, when they are: the_end)
    ~EndOfObjects() { last_step("the program's objects being destroyed"); }
} g_end_of_objects;
}  // namespace

namespace {
constexpr const char* kDir = "fs:/vol/external01/rac1-native";

bool g_console = false;  // (the log's screen: not with the picture, RAC1_WIIU_GFX)
void say(const char* s) {
    OSReport("rac1-wiiu: %s\n", s);
    if (!wiiu_log_say(s)) WHBLogPrintf("rac1-wiiu: %s", s);
    if (g_console) WHBLogConsoleDraw();
}

// (RAC1_WIIU_ISO_CHECK=1) the disc image's blocks of 1 MB at these offsets hashed (FNV-1a), to compare with the PC's
// copy: the SD card's copy read back as the game reads it (FTP cannot read past 2 GB here)
void iso_check() {
    static const unsigned long long offs[] = {0ull, 1073741824ull, 2911633408ull, 2912157696ull, 3500000000ull, 4213047296ull};
    std::FILE* f = std::fopen(std::getenv("RAC1_ISO") != nullptr ? std::getenv("RAC1_ISO") : "assets/iso/rac1-ntsc-u.iso", "rb");
    if (f == nullptr) {
        std::printf("[wiiu] iso check: no assets/iso/rac1-ntsc-u.iso\n");
        return;
    }
    static unsigned char buf[1 << 20];
    for (unsigned long long off : offs) {
        uint32_t h = 2166136261u;
        size_t n = 0;
        if (fseeko(f, static_cast<off_t>(off), SEEK_SET) == 0) n = std::fread(buf, 1, sizeof buf, f);
        for (size_t i = 0; i < n; ++i) {
            h ^= buf[i];
            h *= 16777619u;
        }
        std::printf("[wiiu] iso check @%llu: %zu bytes, fnv %08x\n", off, n, h);
    }
    std::fclose(f);
}

// A test run's settings written into the executable, so that it needs no file of the SD card and leaves run.cfg alone. None in a normal
// build: the text ends at the colon, and what follows says to who writes them how much room there is.
alignas(16) volatile char g_embedded_cfg[8192] = "RAC1_EMBEDDED_CFG:\0ROOM=8192";

bool embedded_has_no_cfg() {
    const char* p = const_cast<const char*>(g_embedded_cfg) + 18;
    return std::strncmp(p, "--no-cfg\n", 9) == 0;
}

int embedded_settings() {
    const char* p = const_cast<const char*>(g_embedded_cfg) + 18;
    if (*p == '\0') return 0;
    int n = 0;
    while (*p != '\0') {
        const char* nl = std::strchr(p, '\n');
        const size_t len = nl != nullptr ? static_cast<size_t>(nl - p) : std::strlen(p);
        std::string l(p, len);
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (!l.empty() && l[0] != '#' && l != "--no-cfg") {
            const size_t eq = l.find('=');
            if (eq != std::string::npos) {
                setenv(l.substr(0, eq).c_str(), l.substr(eq + 1).c_str(), 1);
                ++n;
            }
        }
        if (nl == nullptr) break;
        p = nl + 1;
    }
    return n;
}

int read_settings(bool read_file = true) {
    setenv("RAC1_HEADLESS", "1", 1);
    setenv("RAC1_CLOCK", "0", 1);         // (the console's own clock: a headless run's is a fixed date, and every saved game had it, 14 November 2023)
    setenv("RAC1_AUDIO_DEVICE", "ax", 1); // (a headless run plays its sound only with a device named; RAC1_NO_AUDIO=1 turns it off)
    setenv("RAC1_READ_ISO", "0", 1);      // (assets/disc's extracted files on the SD card, as the PC reads them; run.cfg may say 1: the image)
    // the MRP-lite's settings (MRP_LITE.md; run.cfg may say otherwise): the MRP's mobys with the GS path's work they make needless
    // skipped (RAC1_NO_GRAPHICS=2), the ties / shrubs' culling and relighting off and the game's tfrag pass not run (their drawing is
    // the host's: RAC1_WORLD_PASS_SKIP=6, RAC1_TFRAG_PASS_OFF=1), the moby pass's chain parts and texture uploads not built (the MRP
    // gets the parts from the draw loop: RAC1_MOBY_PASS_MRP=1, moby_pass.h)
    setenv("RAC1_NO_GRAPHICS", "2", 1);
    setenv("RAC1_MOBY_MRP", "1", 1);
    setenv("RAC1_WORLD_PASS_SKIP", "6", 1);
    setenv("RAC1_TFRAG_PASS_OFF", "1", 1);
    setenv("RAC1_MOBY_PASS_MRP", "1", 1);
    setenv("RAC1_SKIP_SHADOWS", "0", 1);     // (drop shadows and draw lists enabled on Wii U: rendered via mrp_world_gx2_draw_fx)
    setenv("RAC1_SKIP_DRAW_LISTS", "0", 1);  // (run.cfg or the debug menu's Game page can still override them)
    setenv("RAC1_DRAW_LAST_STEP", "1", 1);  // (a catch-up game frame, not shown, not drawn: game_skips.h)
    setenv("RAC1_IOP_STATE_ONLY", "1", 1);  // (the mirror plays the sound: the game's IOP keeps its state, unmixed - about 10% of the game thread, 2026-10-28)
    setenv("RAC1_WIIU_GFX", "1", 1);
    setenv("RAC1_WIIU_3D_SCALE", "1.0", 1);  // (the 3D at the TV's native resolution: Daino saw no frame-rate difference against 0.75 on Veldin / Novalis, 2026-10-30 - the CPU holds the frame; run.cfg or the debug menu can lower it)
    setenv("RAC1_WIIU_PREP_SPLIT", "1", 1);  // (the world job's second half on core 0 once the chain reader is done - it ends at ~10 ms of the cycle since 622ff0e: Novalis, the main thread's world join 11.4 -> 6.5 ms, 2026-10-30)
    setenv("RAC1_WIIU_FRAMES_IN_FLIGHT", "2", 1);  // (the GPU draws frame N while the main thread makes N + 1: wiiu_gfx.cpp - Veldin open host 32.2 -> 29.5 ms, Novalis 31.4 -> 30.3, the GPU's wait 11 -> 2, 2026-11-01; =1 as before)
    // (the fast drawing: the packed shaders, the mobys' with one matrix a vertex, the engine's world; PERFORMANCE.md, 26 to 28 December)
    setenv("RAC1_WIIU_PACKED", "7", 1);
    setenv("RAC1_WIIU_MOBY_CTX", "1", 1);
    setenv("RAC1_NATIVE_WORLD", "draw", 1);
    // (an end that never comes is told in exit.txt, and the console restarts by itself: wiiu_exit_guard.h)
    setenv("RAC1_WIIU_EXIT_GUARD", "25", 1);
    setenv("RAC1_WIIU_EXIT_RESTART", "1", 1);
    setenv("RAC1_REALTIME", "1", 1);
    setenv("RAC1_WIIU_MENU", "1", 1);
    setenv("RAC1_BOOT", "1", 1);
    setenv("RAC1_MEMCARD", "1", 1);
    setenv("RAC1_MEMCARD_DIR", "memcard", 1);
    setenv("RAC1_QUIT_ENDS", "0", 1);
    setenv("RAC1_ADVANCED", "1", 1);
    setenv("RAC1_FRAMES", "0", 1);  // (no frame limit: the headless default is 300 frames - the game ended after the intro when run.cfg was empty)
    // the mods (docs/mods.md) as a window's run has them, not a headless one's: looked for, the Mods menu's choices kept in mods.txt (a mod with code
    // on once its code is confirmed there, or "<folder> on-code" in it), and the code of the mods on loaded (their plugins built into
    // the game: ports/wiiu/game/CMakeLists.txt)
    setenv("RAC1_MODS", "1", 1);  // (a headless run looks for none without it)
    setenv("RAC1_MODS_FILE", "mods.txt", 1);
    setenv("RAC1_MOD_CODE", "1", 1);
    // (a custom level's session memory - the EE memory grown, ee_memory.cpp -: allocated whole here, no pages given on first touch; the
    // PC's 256 MB - Daino's Arena's sections need it: ~320 MB of the app's memory left with all six in, streamed one after the other)
    setenv("RAC1_SESSION_RAM_MB", "256", 1);
    if (!read_file) return 0;
    std::FILE* f = std::fopen("run.cfg", "r");
    if (f == nullptr) return 0;
    int n = 0;
    static char line[8192];  // (a pad script of a test is long: RAC1_SIM_EXTRA)
    while (std::fgets(line, sizeof line, f) != nullptr) {
        std::string l = line;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (l.empty() || l[0] == '#') continue;
        const size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        setenv(l.substr(0, eq).c_str(), l.substr(eq + 1).c_str(), 1);
        ++n;
    }
    std::fclose(f);
    return n;
}
}  // namespace

namespace {
int g_cfg_settings = 0, g_embedded_settings = 0;  // (constant-initialised: written before the static constructors)
}  // namespace
// The settings put in the environment before the static constructors, as a PC's environment is there before the program starts: about a
// hundred switches are read by a constructor (`const bool g_x = std::getenv(...)`), and from run.cfg they had no effect here - the
// settings were read by main's body. The constructors run from main's first instruction (GCC's __eabi, then __init: ports/wiiu/game/
// CMakeLists.txt wraps it), after wut's start has the C library and the SD card's files up.
// orig: (host)
extern "C" void __real___init(void);
extern "C" void __wrap___init(void) {
    if (chdir(kDir) != 0) OSReport("rac1-wiiu: cannot enter fs:/vol/external01/rac1-native\n");
    g_cfg_settings = read_settings(!embedded_has_no_cfg());
    g_embedded_settings = embedded_settings();
    if (const char* e = std::getenv("RAC1_WIIU_HEAP_CHECK"); e != nullptr) wiiu_heap_check_start(std::atoi(e));  // (testing)
    __real___init();
}

// the launch's arguments (wiiload's, after the program): RAC1_*=value settings over run.cfg's, `--no-cfg` run.cfg left out - a run
// without FTP (the console's FTP plugin hangs now and then). Returns the settings taken. (2026-10-28: Aroma's wiiload does not pass
// them on - argc 1 -: kept for a loader that does)
int argv_settings(int argc, char** argv) {
    int n = 0;
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        const char* eq = a != nullptr ? std::strchr(a, '=') : nullptr;
        if (eq == nullptr || std::strncmp(a, "RAC1_", 5) != 0) continue;
        setenv(std::string(a, static_cast<size_t>(eq - a)).c_str(), eq + 1, 1);
        ++n;
    }
    return n;
}
bool argv_has(int argc, char** argv, const char* flag) {
    for (int i = 1; i < argc; ++i)
        if (argv[i] != nullptr && std::strcmp(argv[i], flag) == 0) return true;
    return false;
}

// (opt-in, untested on the console: ENGINE_PLAN.md section 3) RAC1_WIIU_SAVES=vol: the saves in the system's save storage,
// fs:/vol/save/<the user's persistent id>, instead of data/saves on the SD card. Aroma redirects a homebrew .wuhb's /vol/save
// to a folder of the SD card, so the files stay on the card either way; the system's data management is what it may add.
// RAC1_SAVES_DIR, when set, wins. Nothing changes without the setting.
void use_system_saves() {
    const char* v = std::getenv("RAC1_WIIU_SAVES");
    if (v == nullptr || std::strcmp(v, "vol") != 0) return;
    if (const char* d = std::getenv("RAC1_SAVES_DIR"); d != nullptr && *d != 0) return;
    if (SAVEInit() != SAVE_STATUS_OK) {
        OSReport("rac1-wiiu: SAVEInit failed: the saves stay on the SD card\n");
        return;
    }
    nn::act::Initialize();
    const uint8_t slot = nn::act::GetSlotNo();
    const uint32_t id = nn::act::GetPersistentId();
    if (SAVEInitSaveDir(slot) != SAVE_STATUS_OK || id == 0) {
        OSReport("rac1-wiiu: no save directory for account slot %u: the saves stay on the SD card\n", static_cast<unsigned>(slot));
        return;
    }
    char dir[64];
    std::snprintf(dir, sizeof dir, "fs:/vol/save/%08x", static_cast<unsigned>(id));
    setenv("RAC1_SAVES_DIR", dir, 1);
    OSReport("rac1-wiiu: saves in %s\n", dir);
}

#if defined(RAC1_WIIU_COUNTS)
extern "C" void __gcov_dump(void);
#endif

static int host_main(int settings, int from_args, int argc);
// host_main on the main thread, with a stack as large as the game's own thread has (wiiu_stacks.h)
static int host_main_deep(int settings, int from_args, int argc) {
    struct Run {
        int settings, from_args, argc, rc;
    } run{settings, from_args, argc, -1};
    wiiu_run_on_large_stack(
        [](void* p) {
            Run& r = *static_cast<Run*>(p);
            r.rc = host_main(r.settings, r.from_args, r.argc);
        },
        &run);
    return run.rc;
}
// The program's end, once the game, the picture and the log are over: the files' last bytes written, wut's own last steps, and the system
// has it. Not exit(): the program's static destructors (269) would run with GX2 and the network gone. One of them, the native world's
// renderer, has the GPU finish before it frees its buffers - GX2DrawDone after GX2Shutdown: a fault at every end, which the faults' handler
// turned into a way back to the menu nobody saw (2026-12-28, exit.txt). What they free is the system's again anyway.
// (RAC1_WIIU_EXIT_OBJECTS=1: as before, for a test)
[[noreturn]] static void the_end(int rc) {
    if (const char* e = std::getenv("RAC1_WIIU_EXIT_OBJECTS"); e != nullptr && std::atoi(e) != 0) std::exit(rc);
    std::fflush(nullptr);
    last_step("the files written");
    _exit(rc);
}
static int program(int argc, char** argv_in);
int main(int argc, char** argv) { the_end(program(argc, argv)); }
static int program(int argc, char** argv_in) {
    OSReport("rac1-wiiu: main\n");
    WHBProcInit();
    g_proc_up = true;
    g_main_thread = OSGetCurrentThread();
    ProcUIRegisterCallback(PROCUI_CALLBACK_EXIT, &on_proc_exit, nullptr, 100);
    OSReport("rac1-wiiu: ProcUI up\n");
    WHBLogUdpInit();
    if (argv_has(argc, argv_in, "--no-cfg") && g_cfg_settings != 0) {  // (run.cfg's settings taken back: all but those a constructor has read)
        std::vector<std::string> names;
        for (char** e = environ; e != nullptr && *e != nullptr; ++e)
            if (const char* eq = std::strchr(*e, '='); eq != nullptr && std::strncmp(*e, "RAC1_", 5) == 0) names.emplace_back(*e, static_cast<size_t>(eq - *e));
        for (const std::string& n : names) unsetenv(n.c_str());
        g_cfg_settings = read_settings(false);
        g_embedded_settings = embedded_settings();
    }
    const int settings = g_cfg_settings;
    const int from_args = g_embedded_settings + argv_settings(argc, argv_in);
    use_system_saves();
    {  // ((2026-10-28) the widescreen: RAC1_WIIU_WIDE=0 the game's 4:3 frame, 1 (the default) 16:9 - the 3D drawn and culled 4/3 wider,
       // render_view.h g_view_draw_widen -; RAC1_WIIU_WIDE_MOBYS=0 the mobys' culling kept 4:3 (the moby pass's frustum not widened); the
       // debug menu's Game page changes both)
        const char* wide = std::getenv("RAC1_WIIU_WIDE");
        rac1::g_view_draw_widen = wide == nullptr || std::atoi(wide) != 0 ? 4.0f / 3.0f : 1.0f;
        const char* wm = std::getenv("RAC1_WIIU_WIDE_MOBYS");
        rac1::g_view_draw_widen_mobys = wm == nullptr || std::atoi(wm) != 0;
    }
    const char* swap = std::getenv("RAC1_WIIU_SWAP");
    if (swap == nullptr || std::atoi(swap) == 0) return host_main_deep(settings, from_args, argc);
    setenv("RAC1_WIIU_GAME_CORE", "1", 0);
    setenv("RAC1_WIIU_IO_CORE", "1", 0);  // (the streams' and the films' reads: with the update, as without the switch)
    setenv("RAC1_WIIU_IOP_TICK_CORE", "2", 0);  // (the sound's tick beside the update: on the host's core)
    OSInitEvent(&g_ask.ask, FALSE, OS_EVENT_MODE_AUTO);
    OSInitEvent(&g_ask.done, FALSE, OS_EVENT_MODE_AUTO);
    static rac1::PinnedThread host;
    static int rc = 0;
    static volatile bool over = false;
    const uint32_t stack = std::max<uint32_t>(1024u * 1024u, static_cast<uint32_t>(static_cast<char*>(g_main_thread->stackStart) - static_cast<char*>(g_main_thread->stackEnd)));
    const bool started = host.start(2, OSGetThreadPriority(g_main_thread), "rac1 host", [=] {
        g_host_thread = OSGetCurrentThread();
        rc = host_main(settings, from_args, argc);
        over = true;
        g_ask.fn = nullptr;
        OSSignalEvent(&g_ask.ask);
    }, stack);
    if (!started) return host_main_deep(settings, from_args, argc);  // (no memory for it: all on the main thread, as without the switch)
    while (!over) {
        OSWaitEvent(&g_ask.ask);
        if (g_ask.fn == nullptr) continue;
        g_ask.fn(g_ask.arg);
        g_ask.fn = nullptr;
        OSSignalEvent(&g_ask.done);
    }
    host.join();
    return rc;
}

// the picture, the game and the way back to the menu: the main thread's, or the host's own (above)
static int host_main(int settings, int from_args, int argc) {
    const bool gfx = wiiu_gfx_wanted();
    if (!gfx) {
        WHBLogConsoleInit();
        g_console = true;
    }
    say("start");
    char msg[160];
    std::snprintf(msg, sizeof msg, "%d settings from run.cfg, %d from the arguments (%d of them); the game's output goes to the system console", settings,
                  from_args, argc);
    say(msg);
    if (const unsigned stores = rac1_wiiu_atomic_stores(); stores != 0) std::snprintf(msg, sizeof msg, "%u atomic stores with a dcbst before each (tools/atomic_stores.py)", stores);
    else std::snprintf(msg, sizeof msg, "tools/atomic_stores.py has not run on this build: its atomic operations are not safe between the cores");
    say(msg);

    // the game's output: the system console and the UDP log, or with RAC1_WIIU_LOG_FILE=1 run.log / run.err.log
    wiiu_log_start();
    if (const char* lf = std::getenv("RAC1_WIIU_LOG_FILE"); lf != nullptr && lf[0] == '1') {
        std::freopen("run.log", "w", stdout);
        std::freopen("run.err.log", "w", stderr);  // (not the same file twice: the filesystem keeps one writer)
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 1024);  // (a line at a time: the log is there whatever happens next)
    static const bool raw = std::getenv("RAC1_WIIU_STDERR_RAW") != nullptr;  // (testing: unbuffered, as until 2026-12-26)
    std::setvbuf(stderr, nullptr, raw ? _IONBF : _IOLBF, raw ? 0 : 1024);  // (not unbuffered: newlib then formats each line in a buffer of 32 KB on the caller's stack)
    const bool ee_map = wiiu_ee_map_start();  // (the EE's memory at its fixed place: without it the game does not start)
    if (!ee_map) say("the EE's memory could not be had at its place (the reason above): the game does not start");
    char arg0[] = "rac1-native";
    char* argv[] = {arg0, nullptr};
    wiiu_usb_setup();  // (the disc's files from the USB storage when a complete copy is there)
    if (const char* c = std::getenv("RAC1_WIIU_ISO_CHECK"); c != nullptr && c[0] == '1') iso_check();
    if (const char* w = std::getenv("RAC1_WIIU_WATCHDOG"); w != nullptr && std::atoi(w) > 0) watchdog_start(std::atoi(w));
    rac1_wiiu_gl_none();
    rac1_wiiu_debug_tools_gate(1, argv);
    wiiu_net_probe();
    say("the game's main");
    const OSTime t0 = OSGetTime();
    int rc = -1;
    const bool gfx_up = ee_map && gfx && wiiu_gfx_start();  // (the picture: GX2 on the TV and the GamePad)
    if (gfx_up) {
        ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, &on_proc_release, nullptr, 100);
        ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, &on_proc_acquire, nullptr, 100);
        wiiu_stuck_start();
        wiiu_slow_start();
    }
    wiiu_sampler_start();  // (RAC1_WIIU_SAMPLE)
    try {
        if (ee_map) rc = rac1_orig_main(1, argv);
    } catch (const std::exception& x) {
        std::printf("[wiiu] exception %s: %s\n", typeid(x).name(), x.what());
        std::fflush(stdout);
        WHBLogPrintf("rac1-wiiu: exception %s: %s", typeid(x).name(), x.what());
        wiiu_sampler_stop();  // (the samples kept up to the failure)
        back_to_menu("exception");
    }
    wiiu_sampler_stop();
    rac1::game_thread::stop();  // ((2026-10-28) the game thread ended before the way back: no job left running, its OS thread joined)
    rac1_wiiu_in_three_end();
    wiiu_slow_stop();
    watchdog_stop();
    wiiu_exit_guard_start();
    last_step("the game ended");
    rac1::mp::lobby_end();  // (the network's sockets and threads ended while the sockets' library is open)
    rac1_wiiu_net_end();
    last_step("the network ended");
    if (std::getenv("RAC1_WIIU_PACK")) {
        const auto h = wiiu_heap();
        std::printf("[heap] peak arena %u KiB, peak large %u KiB, now %u KiB, free %u KiB\n",
                    h.arena_peak >> 10, h.big_most >> 10, (h.big_used + h.small_used) >> 10, h.left() >> 10);
    }
    const unsigned ms = static_cast<unsigned>(OSTicksToMilliseconds(OSGetTime() - t0));
    std::printf("[wiiu] the game's main returned %d after %u ms\n", rc, ms);
    std::fflush(stdout);
    std::snprintf(msg, sizeof msg, "the game's main returned %d after %u ms", rc, ms);
    say(msg);
#if defined(RAC1_WIIU_COUNTS)  // (a build that counts its branches for the compiler: the counts written, a .gcda a source file, where GCOV_PREFIX says)
    __gcov_dump();
    say("the branch counts written");
#endif

    // back to the menu (ProcUI's messages handled meanwhile; the screen given back on its release)
    // (with the picture, GX2 stays up until ProcUI lets go: the WHB helpers' foreground callbacks still use it while the
    // menu takes over; shut down before, the console hung on its way back)
    // (SYSLaunchMenu only when the game ended by itself: after HOME's "close", ProcUI is already shut down - by the
    // WHBProcIsRunning that saw its exit - and neither SYSLaunchMenu nor WHBProcIsRunning may be called again: proc_running)
    const bool still_running = proc_running();
    say(still_running ? "ending: the game ended by itself (ProcUI running)" : "ending: closed from HOME (ProcUI over)");
    wiiu_stuck_stop();
    if (gfx_up) wiiu_gfx_game_ended();
    if (still_running) {
        say("ending: the menu asked for");
        wiiu_on_main([](void*) { SYSLaunchMenu(); }, nullptr);
    }
    // ((2026-12-26) no frame drawn from here on, the last one stays on the screen: the system takes the GPU for the menu at a moment of its
    // own, and a frame's GX2DrawDone may then never return - ProcUI no longer asked, the console hung after "the menu asked for": once
    // in five runs with the host on core 2, RAC1_WIIU_SWAP=1)
    static const bool leave = std::getenv("RAC1_WIIU_LEAVE") != nullptr;  // (testing, the emulator: its menu never comes, the program's end run all the same)
    while (!leave && proc_running()) {
        if (!gfx_up && g_console) WHBLogConsoleDraw();
        OSSleepTicks(OSMillisecondsToTicks(16));
    }
    say("ending: released");
    last_step("released");
    if (gfx_up) wiiu_gfx_stop();
    std::fflush(stdout);
    wiiu_log_sync();
    wiiu_ee_map_stop();
    say("exit");
    if (g_console) WHBLogConsoleFree();
    last_step("the log to be closed");
    WHBLogUdpDeinit();
    last_step("the log closed");
    wiiu_on_main([](void*) { WHBProcShutdown(); }, nullptr);
    last_step("ProcUI shut down");
    return 0;
}
