// The host's operating system on Linux (POSIX and glibc): see platform.h. Host code.
#include "platform.h"

#include <fcntl.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <pthread.h>
#endif
#if defined(__GLIBC__) || defined(__APPLE__)
#include <execinfo.h>
#endif

#include <dirent.h>

#include "ctx_switch.h"
#if defined(RAC1_CTX_UCONTEXT)
#include <ucontext.h>
#endif

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern char** environ;

#if !defined(MAP_STACK)
#define MAP_STACK 0  // (macOS: no such flag; a plain anonymous mapping)
#endif

// ThreadSanitizer (a -fsanitize=thread build, testing): the coroutine's stack switches told to it as a fiber's
#if defined(__SANITIZE_THREAD__)
#define RAC1_TSAN_FIBERS 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define RAC1_TSAN_FIBERS 1
#endif
#endif
#if defined(RAC1_TSAN_FIBERS)
extern "C" {
void* __tsan_get_current_fiber(void);
void* __tsan_create_fiber(unsigned flags);
void __tsan_switch_to_fiber(void* fiber, unsigned flags);
}
#endif

namespace rac1::platform {

// ---- The coroutine: a hand-written switch on x86-64 and AArch64, ucontext elsewhere (ctx_switch.h) ----
namespace {
constexpr std::size_t kGuard = 1u << 16;  // the guard page(s) below the stack

struct Coroutine {
    void* stack = nullptr;
    std::size_t bytes = 0;
#if defined(RAC1_CTX_ASM)
    void* host_sp = nullptr;
    void* game_sp = nullptr;
    void (*entry)() = nullptr;
#endif
#if defined(RAC1_CTX_UCONTEXT)
    ucontext_t host{};
    ucontext_t game{};
#endif
#if defined(RAC1_CTX_ASM) && defined(RAC1_CTX_UCONTEXT)
    bool ucontext = false;  // testing: RAC1_COROUTINE=ucontext, the switch before the hand-written one (to compare)
#endif
#if defined(RAC1_TSAN_FIBERS)
    void* tsan_game = nullptr;  // (the coroutine's fiber; the host's: the resuming thread's at each resume)
    void* tsan_host = nullptr;
#endif
};
Coroutine g_co;

#if defined(RAC1_CTX_ASM)
[[noreturn]] void co_main() {
    g_co.entry();
#if defined(RAC1_TSAN_FIBERS)
    __tsan_switch_to_fiber(g_co.tsan_host, 0);
#endif
    void* dead = nullptr;
    rac1_ctx_switch(&dead, g_co.host_sp);  // (entry returned: back to the host, as ucontext's uc_link)
    __builtin_trap();
}
#endif

// The hand-written switch, unless ucontext is the only one compiled or asked for
bool use_asm() {
#if defined(RAC1_CTX_ASM) && defined(RAC1_CTX_UCONTEXT)
    return !g_co.ucontext;
#elif defined(RAC1_CTX_ASM)
    return true;
#else
    return false;
#endif
}
}  // namespace

bool coroutine_create(std::size_t bytes) {
    if (g_co.stack != nullptr) return true;
    void* p = mmap(nullptr, bytes + kGuard, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
    if (p == MAP_FAILED) return false;
    mprotect(p, kGuard, PROT_NONE);
    g_co.stack = p;
    g_co.bytes = bytes;
#if defined(RAC1_CTX_ASM) && defined(RAC1_CTX_UCONTEXT)
    const char* e = std::getenv("RAC1_COROUTINE");
    g_co.ucontext = e != nullptr && std::strcmp(e, "ucontext") == 0;
    if (g_co.ucontext) std::fprintf(stderr, "[platform] RAC1_COROUTINE=ucontext: the coroutine switches with swapcontext\n");
#endif
    return true;
}

void coroutine_start(void (*entry)()) {
    // (the host thread's float modes, the rounding of decisions 11, carried into the coroutine)
#if defined(RAC1_CTX_ASM)
    if (use_asm()) {
        g_co.entry = entry;
        const auto top = (reinterpret_cast<std::uintptr_t>(g_co.stack) + kGuard + g_co.bytes) & ~static_cast<std::uintptr_t>(15);
        g_co.game_sp = ctx_new_frame(top, &co_main);
        return;
    }
#endif
#if defined(RAC1_CTX_UCONTEXT)
    getcontext(&g_co.game);
    g_co.game.uc_stack.ss_sp = static_cast<char*>(g_co.stack) + kGuard;
    g_co.game.uc_stack.ss_size = g_co.bytes;
    g_co.game.uc_link = &g_co.host;  // (entry returning resumes the host)
    makecontext(&g_co.game, entry, 0);
#endif
}

void coroutine_resume() {
#if defined(RAC1_TSAN_FIBERS)
    if (g_co.tsan_game == nullptr) g_co.tsan_game = __tsan_create_fiber(0);
    g_co.tsan_host = __tsan_get_current_fiber();
    __tsan_switch_to_fiber(g_co.tsan_game, 0);
#endif
#if defined(RAC1_CTX_ASM)
    if (use_asm()) {
        rac1_ctx_switch(&g_co.host_sp, g_co.game_sp);
        return;
    }
#endif
#if defined(RAC1_CTX_UCONTEXT)
    swapcontext(&g_co.host, &g_co.game);
#endif
}

void coroutine_yield() {
#if defined(RAC1_TSAN_FIBERS)
    __tsan_switch_to_fiber(g_co.tsan_host, 0);
#endif
#if defined(RAC1_CTX_ASM)
    if (use_asm()) {
        rac1_ctx_switch(&g_co.game_sp, g_co.host_sp);
        return;
    }
#endif
#if defined(RAC1_CTX_UCONTEXT)
    swapcontext(&g_co.game, &g_co.host);
#endif
}

// ---- Files ----

std::FILE* open_file(const std::filesystem::path& path, const char* mode) { return std::fopen(path.c_str(), mode); }

std::int64_t read_at(std::FILE* f, std::uint64_t offset, void* dst, std::size_t n) {
    return static_cast<std::int64_t>(pread(fileno(f), dst, n, static_cast<off_t>(offset)));
}

void will_need(std::FILE* f, std::uint64_t offset, std::uint64_t bytes) {
#if defined(__APPLE__)
    // (macOS has no posix_fadvise: F_RDADVISE asks for the same read-ahead)
    radvisory ra{};
    ra.ra_offset = static_cast<off_t>(offset);
    ra.ra_count = static_cast<int>(bytes > 0x7fffffffu ? 0x7fffffffu : bytes);
    fcntl(fileno(f), F_RDADVISE, &ra);
#else
    posix_fadvise(fileno(f), static_cast<off_t>(offset), static_cast<off_t>(bytes), POSIX_FADV_WILLNEED);
#endif
}

bool map_file(const std::filesystem::path& path, const std::byte** data, std::size_t* size) {
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) return false;
    struct stat st {};
    if (::fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        return false;
    }
    void* p = ::mmap(nullptr, static_cast<std::size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (p == MAP_FAILED) return false;
    *data = static_cast<const std::byte*>(p);
    *size = static_cast<std::size_t>(st.st_size);
    return true;
}

void unmap_file(const std::byte* data, std::size_t size) {
    if (data != nullptr) ::munmap(const_cast<std::byte*>(data), size);
}

// ---- Reserved memory ----

void* memory_reserve(std::size_t bytes) {
    // (the whole range mapped at once, readable and writable: pages are given on first touch, zero-filled; MAP_NORESERVE:
    // no swap is set aside for the untouched part. memory_commit has nothing more to do)
    void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    return p == MAP_FAILED ? nullptr : p;
}

bool memory_commit(void* base, std::size_t) { return base != nullptr; }

void memory_discard(void* base, std::size_t from, std::size_t to) {
    if (base == nullptr || to <= from) return;
#if defined(__APPLE__)
    // (macOS: MADV_FREE keeps the old bytes until the system takes the pages; zeros are wanted: mapped anew over them)
    mmap(static_cast<char*>(base) + from, to - from, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE, -1, 0);
#else
    madvise(static_cast<char*>(base) + from, to - from, MADV_DONTNEED);  // (a private anonymous mapping: zeros at the next touch)
#endif
}

void memory_release(void* base, std::size_t bytes) {
    if (base != nullptr) munmap(base, bytes);
}

// ---- The player's folders ----

std::filesystem::path config_dir() {
#if defined(__APPLE__)
    // (macOS: the settings and the saves in ~/Library/Application Support/rac1-native, as %APPDATA% on Windows)
    if (const char* h = std::getenv("HOME"); h != nullptr && *h != 0)
        return std::filesystem::path(h) / "Library" / "Application Support" / "rac1-native";
    return {};
#endif
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x != nullptr && *x != 0) return std::filesystem::path(x) / "rac1-native";
    if (const char* h = std::getenv("HOME"); h != nullptr && *h != 0) return std::filesystem::path(h) / ".config" / "rac1-native";
    return {};
}

std::filesystem::path data_dir() {
#if defined(__APPLE__)
    return config_dir();
#endif
    if (const char* x = std::getenv("XDG_DATA_HOME"); x != nullptr && *x != 0) return std::string(x) + "/rac1-native";
    if (const char* h = std::getenv("HOME"); h != nullptr && *h != 0) return std::string(h) + "/.local/share/rac1-native";
    return {};
}

std::filesystem::path executable_path() {
    std::error_code ec;
#if defined(__APPLE__)
    char buf[4096];
    uint32_t n = sizeof buf;
    if (_NSGetExecutablePath(buf, &n) != 0) return {};
    std::filesystem::path p = std::filesystem::canonical(buf, ec);
#else
    std::filesystem::path p = std::filesystem::read_symlink("/proc/self/exe", ec);
#endif
    return ec ? std::filesystem::path() : p;
}

std::string system_language() {
    for (const char* v : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* s = std::getenv(v);
        if (s == nullptr || *s == 0) continue;
        std::string l;
        for (const char* c = s; *c >= 'a' && *c <= 'z' && l.size() < 3; ++c) l += *c;  // ("it_IT.UTF-8" -> "it")
        return l.size() == 2 ? l : std::string();
    }
    return {};
}

// ---- Processes and the environment ----

int run_quiet(const std::vector<std::string>& args) {
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    const int err = posix_spawnp(&pid, argv[0], &fa, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    if (err != 0) return -1;
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

void launch_updater(const std::vector<std::string>& args, const std::filesystem::path& cwd) {
    if (args.empty()) return;
    if (!cwd.empty()) {
        if (::chdir(cwd.c_str()) != 0) return;
    }
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    ::execvp(argv[0], argv.data());
}

namespace {
// orig: (host) this program's file: Linux /proc/self/exe, macOS _NSGetExecutablePath, else argv[0] when it holds a slash
std::string self_exe(int argc, char** argv) {
    char buf[4096];
#if defined(__linux__)
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n > 0) {
        buf[n] = 0;
        std::string p = buf;
        const std::string gone = " (deleted)";
        if (p.size() > gone.size() && p.compare(p.size() - gone.size(), gone.size(), gone) == 0) p.resize(p.size() - gone.size());
        return p;
    }
#elif defined(__APPLE__)
    uint32_t size = sizeof buf;
    if (_NSGetExecutablePath(buf, &size) == 0) {
        char real[PATH_MAX];
        return ::realpath(buf, real) != nullptr ? std::string(real) : std::string(buf);
    }
#endif
    if (argc > 0 && argv != nullptr && argv[0] != nullptr && std::strchr(argv[0], '/') != nullptr) {
        char real[PATH_MAX];
        if (::realpath(argv[0], real) != nullptr) return real;
    }
    return std::string();
}
}  // namespace

bool can_relaunch_self(int argc, char** argv) {
    const std::string exe = self_exe(argc, argv);
    return !exe.empty() && ::access(exe.c_str(), X_OK) == 0;
}

bool relaunch_self(int argc, char** argv) {
    const std::string exe = self_exe(argc, argv);
    if (exe.empty() || argv == nullptr) return false;
    std::vector<char*> args;
    for (int i = 0; i < argc; ++i) args.push_back(argv[i]);
    args.push_back(nullptr);
    ::execv(exe.c_str(), args.data());
    return false;  // (execv returns only when it failed)
}

void set_environment(const char* name, const char* value) { ::setenv(name, value, 1); }

std::string python_program() { return "python3"; }

std::vector<std::string> environment_names(const char* prefix) {
    std::vector<std::string> out;
    for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
        const std::string kv = *e;
        if (kv.rfind(prefix, 0) != 0) continue;
        out.push_back(kv.substr(0, kv.find('=')));
    }
    return out;
}

void unset_environment(const char* name) { unsetenv(name); }

void set_environment(const char* name, const std::string& value) { setenv(name, value.c_str(), 1); }

// ---- Threads, time ----

std::uint64_t thread_id() {
#if defined(__APPLE__)
    std::uint64_t t = 0;
    pthread_threadid_np(nullptr, &t);
    return t;
#else
    return static_cast<std::uint64_t>(syscall(SYS_gettid));
#endif
}

double thread_cpu_ms() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) * 1e-6;
}

bool local_time(std::time_t t, std::tm* out) { return localtime_r(&t, out) != nullptr; }

// ---- The process's resources ----

namespace {
// the whole of a small /proc or /sys file (empty when it cannot be read)
std::string read_small(const char* path) {
    std::string s;
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return s;
    char buf[4096];
    for (;;) {
        const ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0) break;
        s.append(buf, static_cast<std::size_t>(n));
        if (s.size() > (1u << 20)) break;
    }
    close(fd);
    return s;
}
// the number after `key` ("\nVmRSS:" -> "VmRSS:   1234 kB")
std::uint64_t field_u64(const std::string& s, const char* key) {
    const std::size_t at = s.find(key);
    if (at == std::string::npos) return 0;
    return std::strtoull(s.c_str() + at + std::strlen(key), nullptr, 10);
}
// the rest of the line after `key`, its leading blanks skipped
std::string field_str(const std::string& s, const char* key) {
    std::string v;
    const std::size_t at = s.find(key);
    if (at == std::string::npos) return v;
    const char* p = s.c_str() + at + std::strlen(key);
    while (*p == ' ' || *p == '\t') ++p;
    while (*p != 0 && *p != '\n') v.push_back(*p++);
    return v;
}
}  // namespace

bool process_memory(ProcessMemory* out) {
#if defined(__APPLE__)
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return false;
    out->resident = info.resident_size;
    out->resident_peak = info.resident_size_max;
    out->virtual_size = info.virtual_size;
    return true;
#endif
    const std::string s = read_small("/proc/self/status");
    if (s.empty()) return false;
    out->resident = field_u64(s, "\nVmRSS:") * 1024;
    out->resident_peak = field_u64(s, "\nVmHWM:") * 1024;
    out->virtual_size = field_u64(s, "\nVmSize:") * 1024;
    return true;
}

double process_cpu_ms() {
    timespec ts{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) * 1e-6;
}

int cpu_count() {
    const long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? static_cast<int>(n) : 1;
}

bool process_threads(std::vector<ThreadTime>* out) {
    out->clear();
    DIR* d = opendir("/proc/self/task");
    if (d == nullptr) return false;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        ThreadTime t;
        t.tid = std::strtoull(e->d_name, nullptr, 10);
        char path[320];
        std::snprintf(path, sizeof path, "/proc/self/task/%s/comm", e->d_name);
        t.name = read_small(path);
        while (!t.name.empty() && (t.name.back() == '\n' || t.name.back() == ' ')) t.name.pop_back();
        // (schedstat's first field: the time on a CPU in ns; stat's utime + stime are clock ticks only)
        std::snprintf(path, sizeof path, "/proc/self/task/%s/schedstat", e->d_name);
        const std::string ss = read_small(path);
        if (!ss.empty()) {
            t.cpu_ms = static_cast<double>(std::strtoull(ss.c_str(), nullptr, 10)) * 1e-6;
        } else {
            std::snprintf(path, sizeof path, "/proc/self/task/%s/stat", e->d_name);
            const std::string st = read_small(path);
            const std::size_t rp = st.rfind(')');
            if (rp != std::string::npos && rp + 2 < st.size()) {  // (the fields after the name: the state is 3, utime 14, stime 15)
                const char* p = st.c_str() + rp + 2;
                unsigned long long ut = 0, sti = 0;
                for (int field = 3; field <= 15 && *p != 0; ++field) {
                    if (field == 14) ut = std::strtoull(p, nullptr, 10);
                    if (field == 15) sti = std::strtoull(p, nullptr, 10);
                    while (*p != 0 && *p != ' ') ++p;
                    while (*p == ' ') ++p;
                }
                t.cpu_ms = static_cast<double>(ut + sti) * 1000.0 / static_cast<double>(sysconf(_SC_CLK_TCK));
            }
        }
        out->push_back(std::move(t));
    }
    closedir(d);
    return true;
}

bool gpu_client_info(GpuClientInfo* out) {
    *out = GpuClientInfo{};
    DIR* d = opendir("/proc/self/fdinfo");
    if (d == nullptr) return false;
    std::vector<unsigned long long> clients;  // (several descriptors may share one DRM client: counted once)
    std::string pdev;
    bool engine = false;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char path[320];
        std::snprintf(path, sizeof path, "/proc/self/fdinfo/%s", e->d_name);
        const std::string s = read_small(path);
        if (s.find("drm-driver:") == std::string::npos) continue;
        const std::size_t cid = s.find("drm-client-id:");
        const unsigned long long id = cid != std::string::npos ? std::strtoull(s.c_str() + cid + 14, nullptr, 10) : 0;
        if (std::find(clients.begin(), clients.end(), id) != clients.end()) continue;
        clients.push_back(id);
        out->ok = true;
        if (out->driver.empty()) out->driver = field_str(s, "drm-driver:");
        if (pdev.empty()) pdev = field_str(s, "drm-pdev:");
        // (newer kernels: drm-resident-<region>, older: drm-memory-<region>; the unit after the number)
        auto region = [&s](const char* a, const char* b) -> std::uint64_t {
            std::size_t at = s.find(a), len = std::strlen(a);
            if (at == std::string::npos) at = s.find(b), len = std::strlen(b);
            if (at == std::string::npos) return 0;
            char* end = nullptr;
            const std::uint64_t v = std::strtoull(s.c_str() + at + len, &end, 10);
            while (end != nullptr && (*end == ' ' || *end == '\t')) ++end;
            if (end != nullptr && std::strncmp(end, "KiB", 3) == 0) return v * 1024;
            if (end != nullptr && std::strncmp(end, "MiB", 3) == 0) return v * 1024 * 1024;
            return v;
        };
        out->vram += region("drm-resident-vram:", "drm-memory-vram:");
        out->gtt += region("drm-resident-gtt:", "drm-memory-gtt:");
        const std::size_t eg = s.find("drm-engine-gfx:");
        if (eg != std::string::npos) {
            out->engine_ms = (engine ? out->engine_ms : 0.0) + static_cast<double>(std::strtoull(s.c_str() + eg + 15, nullptr, 10)) * 1e-6;
            engine = true;
        }
    }
    closedir(d);
    if (!pdev.empty() && pdev.find('/') == std::string::npos) {  // the device's own totals (amdgpu's sysfs)
        const std::string base = "/sys/bus/pci/devices/" + pdev + "/";
        auto num = [&base](const char* f) { return static_cast<std::uint64_t>(std::strtoull(read_small((base + f).c_str()).c_str(), nullptr, 10)); };
        out->vram_total = num("mem_info_vram_total");
        out->vram_used = num("mem_info_vram_used");
        out->gtt_total = num("mem_info_gtt_total");
        out->gtt_used = num("mem_info_gtt_used");
    }
    return out->ok;
}

// ---- The process's host settings ----

void process_begin() {}

void process_end() {}

// ---- Debugging ----

void print_backtrace(int frames) {
#if defined(__GLIBC__) || defined(__APPLE__)
    void* f[64];
    const int n = frames < 64 ? frames : 64;
    backtrace_symbols_fd(f, backtrace(f, n), 2);
#else
    (void)frames;
#endif
}

}  // namespace rac1::platform
