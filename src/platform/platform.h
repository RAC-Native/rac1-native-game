// The host's operating system, behind one small interface (docs/platforms.md): the only place
// with Linux (POSIX) or Windows calls. Each function has a POSIX implementation (*_posix.cpp, Linux)
// and a Windows one (*_win32.cpp); CMake compiles one set. The rest of the code (runtime/,
// src/game/, src/host/...) calls these and stays standard C++.
//
// Host code: no game decision here.
#ifndef RAC1_PLATFORM_PLATFORM_H
#define RAC1_PLATFORM_PLATFORM_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace rac1::platform {

// ---- The game frame's coroutine (docs/decisions.md, 12) ----
// A second stack on the calling thread, switched to and from by hand. One per process, used by one
// thread at a time (runtime/ee/ee_thread.cpp: the main thread, or the game thread when the game's update runs beside the
// drawing; the coroutine goes back to whichever thread resumed it). POSIX: a hand-written switch on x86-64 and
// AArch64, ucontext elsewhere (src/platform/ctx_switch.h). Windows: a fiber.

// Reserves the coroutine's stack, `bytes` (committed as it is touched, a guard below it). False when
// it cannot be had.
bool coroutine_create(std::size_t bytes);
// The next coroutine_resume runs `entry` from its start, with the calling thread's FPU modes (the
// rounding of docs/decisions.md, 11). Only when the coroutine is not suspended in coroutine_yield.
void coroutine_start(void (*entry)());
// Runs the coroutine until it yields or `entry` returns; then returns here.
void coroutine_resume();
// On the coroutine: back to coroutine_resume's caller; the next resume continues from here.
void coroutine_yield();

// ---- Files ----

// std::fopen on a path (on Windows a wide path, so any name works).
std::FILE* open_file(const std::filesystem::path& path, const char* mode);
// The file written whole: `n` bytes into `path`.tmp, then renamed over `path` (a crash, a full disk or a failed write
// never leaves half a file: the old one stays). False on any failure. (Standard C++ on both systems: here.)
inline bool write_file_replace(const std::filesystem::path& path, const void* data, std::size_t n) {
    std::filesystem::path tmp = path;
    tmp += ".tmp";
    std::FILE* f = open_file(tmp, "wb");
    if (f == nullptr) return false;
    const bool wrote = n == 0 || std::fwrite(data, 1, n, f) == n;
    std::error_code ec;
    if (std::fclose(f) != 0 || !wrote) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::error_code ec2;
        std::filesystem::remove(tmp, ec2);
        return false;
    }
    return true;
}
inline bool write_file_replace(const std::filesystem::path& path, const std::string& text) { return write_file_replace(path, text.data(), text.size()); }
// Reads up to `n` bytes at `offset` without moving a shared position (several threads read the same
// file at once). Returns the bytes read, 0 at the end, -1 on an error.
std::int64_t read_at(std::FILE* f, std::uint64_t offset, void* dst, std::size_t n);
// A hint that these bytes are read soon (nothing where the system has no such hint).
void will_need(std::FILE* f, std::uint64_t offset, std::uint64_t bytes);
// The whole file mapped read-only into memory. False when it cannot be opened, is empty, or cannot be mapped.
bool map_file(const std::filesystem::path& path, const std::byte** data, std::size_t* size);
void unmap_file(const std::byte* data, std::size_t size);

// ---- Reserved memory ----

// `bytes` of address space reserved for a block that grows in place (the EE memory: 64 MB, more for a custom-level
// session). Nothing is usable until committed. nullptr when it cannot be had.
void* memory_reserve(std::size_t bytes);
// [0, bytes) of a reserved block usable, read and written as zeros until written. The pages cost memory only once touched
// (POSIX: an anonymous mapping, demand-zero; Windows: committed pages, demand-zero). False when it cannot be had.
bool memory_commit(void* base, std::size_t bytes);
// [from, to) of a committed block given back: zeros again when next used (still committed on POSIX; decommitted on
// Windows, committed again by the next memory_commit).
void memory_discard(void* base, std::size_t from, std::size_t to);
void memory_release(void* base, std::size_t bytes);

// ---- The player's folders ----

// The settings' folder (rac1-native's own): $XDG_CONFIG_HOME/rac1-native, else ~/.config/rac1-native;
// Windows: %APPDATA%\rac1-native. Empty when there is none (the callers then use the working directory).
std::filesystem::path config_dir();
// The data's folder (the memory card): $XDG_DATA_HOME/rac1-native, else ~/.local/share/rac1-native;
// Windows: %APPDATA%\rac1-native. Empty when there is none.
std::filesystem::path data_dir();
// This program's own file (empty when unknown).
std::filesystem::path executable_path();
// The system's language for the user, as a lowercase ISO 639-1 code ("en", "fr", "it" ...); empty when unknown.
// Linux: $LC_ALL, $LC_MESSAGES, $LANG (in that order); Windows: the user's default locale.
std::string system_language();

// ---- Processes and the environment ----

// Runs a program (looked up in PATH) with `args` (args[0] the program), its standard output
// discarded, and waits for it. Its exit code; -1 when it could not be started or did not exit.
int run_quiet(const std::vector<std::string>& args);
// Starts the setup in update mode (`args`, in `cwd`) as the game quits: on Linux, replaces this
// process (execvp); on Windows, starts a new console process so this executable can exit before the
// setup replaces it.
void launch_updater(const std::vector<std::string>& args, const std::filesystem::path& cwd);
// The game process started again with the arguments and environment it has (the GPU / Renderer rows' Restart now, after the
// game's clean shutdown): can_relaunch_self says before the shutdown whether this program's file is known; relaunch_self then
// does it - POSIX: execv of that file (it returns only when that failed); Windows: CreateProcessW with the same command line and
// working directory (it returns true once started: the caller ends the process)
bool can_relaunch_self(int argc, char** argv);
bool relaunch_self(int argc, char** argv);
// An environment variable set (the restarted game's RAC1_RELAUNCHED marker)
void set_environment(const char* name, const char* value);
// The Python interpreter's name for run_quiet: python3; Windows: $RAC1_PYTHON (the setup sets it), else python.
std::string python_program();
// The names of the environment's variables that start with `prefix`.
std::vector<std::string> environment_names(const char* prefix);
// Removes a variable from the environment.
void unset_environment(const char* name);
// Sets a variable in the environment (the child processes started after it see it too).
void set_environment(const char* name, const std::string& value);

// ---- Threads, time ----

// The system's id of the calling thread (Linux: gettid; Windows: GetCurrentThreadId).
std::uint64_t thread_id();
// The calling thread's CPU time, in milliseconds.
double thread_cpu_ms();
// `t` as the local time (localtime_r). False on an error.
bool local_time(std::time_t t, std::tm* out);

// ---- The process's resources (the debug menu's profiler, src/profiler/) ----

// The process's memory in bytes: resident now, its peak, the address space (0 where unknown).
// Linux: /proc/self/status (VmRSS, VmHWM, VmSize); Windows: GetProcessMemoryInfo (working set, its peak, the commit).
struct ProcessMemory {
    std::uint64_t resident = 0, resident_peak = 0, virtual_size = 0;
};
bool process_memory(ProcessMemory* out);
// The CPU time of the whole process (every thread, user + system) in milliseconds; the logical processors.
double process_cpu_ms();
int cpu_count();
// The process's threads: the system's id, its name where the system keeps one (Linux: comm; Windows: the
// thread's description), its CPU time so far in milliseconds. False when they cannot be listed.
struct ThreadTime {
    std::uint64_t tid = 0;
    std::string name;
    double cpu_ms = 0.0;
};
bool process_threads(std::vector<ThreadTime>* out);
// The GPU as the kernel's driver accounts it for this process (Linux DRM: /proc/self/fdinfo's drm-* keys, the
// device's sysfs mem_info_*), in bytes / milliseconds; ok = false where there is no such accounting (Windows: the
// profiler falls back on the GL driver's own extensions).
struct GpuClientInfo {
    bool ok = false;
    std::string driver;                           // "amdgpu", "i915", "xe", ...
    std::uint64_t vram = 0, gtt = 0;              // this process's buffers resident in VRAM / in system memory mapped for the GPU
    double engine_ms = -1.0;                      // this process's GPU time so far on the gfx engine (cumulative; -1 when not given)
    std::uint64_t vram_total = 0, vram_used = 0;  // the device's, every process (0 when unknown)
    std::uint64_t gtt_total = 0, gtt_used = 0;
};
bool gpu_client_info(GpuClientInfo* out);

// ---- The process's host settings ----

// At the game's start: Windows: the console's QuickEdit mode turned off (with it, a click in the console's window
// starts a text selection, and while one is up every write to the console waits: the game's thread, which logs, stops
// there - the game frozen until the selection ends) and the system timer's period set to 1 ms (a sleep wakes up to
// 15.6 ms late otherwise: the frame pacing's wait and a host frame's wait for the next game frame overslept, the
// frames' timing uneven). Nothing on Linux. process_end puts both back (the console's mode for the shell it belongs to).
void process_begin();
void process_end();

// ---- Debugging ----

// The calling thread's call stack (up to `frames` return addresses) printed on stderr; nothing where
// it is not supported.
void print_backtrace(int frames);

}  // namespace rac1::platform

#endif
