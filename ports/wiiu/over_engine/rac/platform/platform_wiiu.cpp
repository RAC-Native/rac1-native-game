// rac/platform/platform_wiiu.cpp — the operating system's calls on the Wii U (Cafe OS through wut and devkitPPC's newlib),
// behind rac/platform/platform.h: the coroutine's hand-written switch (coroutine_ppc.S), files through newlib with the SD
// card's work-arounds (several handles a file, reads in pieces, files kept in memory, folders' packs), and stand-ins for
// what the console has no use for (helper programs, the updater, the GPU's accounts, the cores' placement). Host code.
// From rac1-native-game port/wiiu 58ad18c's ports/wiiu/game/platform_wiiu.cpp (the SD card's measurements are in that
// branch's ports/wiiu/STATO_LAVORI.md, points 58-65). The game's environment variables keep their names: RAC_ENV's prefix.
//
// The console's form of the engine's file (ports/wiiu/game/CMakeLists.txt, rac1_wiiu_over_engine). What differs: the files kept in memory. The
// engine's reads each whole on the thread that asks, in a level's load: 25-55 MB of sound banks, 1.3-2.7 s with the picture still. Here a file is
// in the list from its first byte on, its readers take what is there or wait for the rest, and a list of files can be planned (ahead_plan) and read
// by a thread of its own (ahead_read: the port's wiiu_ahead.cpp) while the movies or the flight to a level play.
#include <rac/core/env.h>
#include <rac/platform/platform.h>
#include <rac/platform/ctx_switch.h>

#include <coreinit/memdefaultheap.h>
#include <coreinit/memory.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <coreinit/userconfig.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <malloc.h>
#include <memory>
#include <fstream>
#include <map>
#include <sstream>
#include <mutex>
#include <set>
#include <string>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace rac::platform {

// ---- The coroutine ----
namespace {
struct Coroutine {
    void* stack = nullptr;
    std::size_t bytes = 0;
    void* host_sp = nullptr;
    void* game_sp = nullptr;
    void (*entry)() = nullptr;
};
Coroutine g_co;

[[noreturn]] void co_main() {
    g_co.entry();
    void* dead = nullptr;
    rac_ctx_switch(&dead, g_co.host_sp);
    __builtin_trap();
}
}  // namespace

bool coroutine_create(std::size_t bytes) {
    if (g_co.stack != nullptr) return true;
    g_co.stack = MEMAllocFromDefaultHeapEx(static_cast<uint32_t>(bytes), 64);
    if (g_co.stack == nullptr) return false;
    g_co.bytes = bytes;
    return true;
}

void coroutine_start(void (*entry)()) {
    g_co.entry = entry;
    const auto top = (reinterpret_cast<std::uintptr_t>(g_co.stack) + g_co.bytes) & ~static_cast<std::uintptr_t>(15);
    g_co.game_sp = ctx_new_frame(top, &co_main);
}

bool coroutine_stack(std::uintptr_t& low, std::uintptr_t& high) {
    low = reinterpret_cast<std::uintptr_t>(g_co.stack);
    high = low + g_co.bytes;
    return g_co.stack != nullptr;
}

void coroutine_resume() { rac_ctx_switch(&g_co.host_sp, g_co.game_sp); }
void coroutine_yield() { rac_ctx_switch(&g_co.game_sp, g_co.host_sp); }

// ---- Files ----
// A file read at far apart places (the disc image: the level's data, two music streams) is read through up to four handles
// of its own: each read takes the handle that is already just before it. The SD card's file system walks a file's cluster
// chain from its start to seek back: a 2 KB read of a stream behind another, 3 GB into the image, took ~96 ms; ahead, ~10.
// The calls into the card's file system one at a time (g_fs_m), as they always were, but a long read in pieces of 512 KB: the lock
// held for the whole read had a stream's 64 KB wait behind the level's data.wad, 13-19 MB read whole (0.6-0.85 s); between two pieces
// another read goes. A file's handles under a lock of their own.
// The files kept in memory (keep_in_memory, on the caller's thread; ahead_read, on the thread that reads ahead): read from their first byte to
// their last, their reads served from memory as far as that has come. RAC1_WIIU_PRELOAD_MB (default 160; 0: none) the most kept; a file is not
// read in when less than RAC1_WIIU_PRELOAD_FLOOR_MB (default 96) of the app's memory would be left.
// (In October 2026 a thread of its own reading them froze the console 3 times in 7 runs, at a level's start: never explained. The processor's
// stwcx. without a dcbst before it, wiiu_stubs.cpp, was put right in December; the runs since then are in ports/wiiu/STATUS.md)
namespace {
struct Handle {
    std::FILE* f = nullptr;
    std::uint64_t pos = ~0ull;  // (where its next read starts; ~0: unknown)
    std::uint64_t used = 0;
};
// a file's bytes, not zeroed when made (a vector's 55 MB of zeros, written over at once: ~0.3 s of a load), read by one thread from the first on:
// `in` of them there so far, `over` when no more will come. malloc, not new: where there is no room the file is not kept, and nothing else is let
// go for it (wiiu_stubs.cpp's operator new)
struct Blob {
    std::uint8_t* const p;
    const std::size_t n;
    std::atomic<std::size_t> in{0};
    std::atomic<bool> over{false};
    std::atomic<bool> stop{false};  // (nobody wants it any more: its reading ends)
    std::mutex m;
    std::condition_variable more;
    explicit Blob(std::size_t size) : p(static_cast<std::uint8_t*>(std::malloc(size))), n(size) {}
    ~Blob() { std::free(p); }
    Blob(const Blob&) = delete;
    Blob& operator=(const Blob&) = delete;
    std::uint8_t* data() { return p; }
    std::size_t size() const { return n; }
    void came(std::size_t to, bool last) {
        {
            std::scoped_lock lock(m);
            in.store(to, std::memory_order_release);
            if (last) over.store(true, std::memory_order_release);
        }
        more.notify_all();
    }
    // Whether the bytes [at, at + k) are there. Those on their way are waited for when the reading is close to them (1 MB, or as much as is
    // asked for: by then a read of its own from the card would not be done either), or `always`
    bool has(std::uint64_t at, std::size_t k, bool always = false) {
        if (at + k > n) return false;
        const std::size_t now = in.load(std::memory_order_acquire);
        if (at + k <= now) return true;
        if (!always && at > now + std::max<std::size_t>(1u << 20, k)) return false;
        std::unique_lock lock(m);
        more.wait(lock, [&] { return over.load(std::memory_order_acquire) || at + k <= in.load(std::memory_order_acquire); });
        return at + k <= in.load(std::memory_order_acquire);
    }
};
using Bytes = std::shared_ptr<Blob>;
struct Handles {
    std::mutex m;  // (its handles and their positions)
    std::string path;
    Handle h[4];
    int n = 0;
    Bytes ram;  // (the file kept in memory: its reads from here)
};
std::mutex g_files_m;  // (the map, and the files kept in memory)
std::mutex g_fs_m;     // (the card: one call into its file system at a time, as before - with four threads in it at once the console hung)
std::map<std::FILE*, Handles> g_files;  // (the files opened for reading, by their first handle)
std::atomic<std::uint64_t> g_reads{0};
// The calls into the card other than a file's reading ahead, while one is on: that reading waits between two of its pieces. (An open is many small
// reads, each of which came after a piece of 512 KB: beside a file read ahead one took 0.8-2.3 s, the picture still)
std::atomic<int> g_front{0};
struct Front {
    Front() { g_front.fetch_add(1, std::memory_order_acq_rel); }
    ~Front() { g_front.fetch_sub(1, std::memory_order_acq_rel); }
    Front(const Front&) = delete;
    Front& operator=(const Front&) = delete;
};
void give_way(const std::atomic<bool>& stop) {
    while (g_front.load(std::memory_order_acquire) > 0 && !stop.load()) OSSleepTicks(OSMillisecondsToTicks(1));
}
std::map<std::string, Bytes> g_ram;  // (the files kept in memory, by their path)
std::map<std::string, int> g_ram_group;
std::uint64_t g_ram_bytes = 0;
struct Planned {
    int group;
    std::string path;
    bool wanted = false;  // (somebody waits for it: read now, or not kept)
};
std::deque<Planned> g_plan;            // (the files to be read ahead, in their order: ahead_plan)
std::condition_variable g_plan_moved;  // (one of them begun, or let go)
std::string g_ahead_folder;            // (the level's whose files are read ahead or were: ahead_plan; keep_in_memory keeps no other's)
std::uint64_t preload_cap() {
    static const std::uint64_t mb = std::getenv(RAC_ENV("WIIU_PRELOAD_MB")) != nullptr ? std::strtoull(std::getenv(RAC_ENV("WIIU_PRELOAD_MB")), nullptr, 10) : 160;
    return mb << 20;
}
// the app's memory left: MEM2 past the heap's end and the heap's free space (wut's sbrk does not refuse past the end: see wiiu_gfx.cpp)
std::uint64_t app_memory_left() {
    std::uint32_t m2 = 0, m2_size = 0;
    OSGetMemBound(OS_MEM2, &m2, &m2_size);
    const auto brk = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(sbrk(0)));
    const std::uint64_t past = brk >= m2 && brk <= m2 + m2_size ? m2 + m2_size - brk : 0;
    return past + static_cast<std::uint32_t>(mallinfo().fordblks);
}
std::uint64_t preload_floor() {
    static const std::uint64_t mb = std::getenv(RAC_ENV("WIIU_PRELOAD_FLOOR_MB")) != nullptr ? std::strtoull(std::getenv(RAC_ENV("WIIU_PRELOAD_FLOOR_MB")), nullptr, 10) : 96;
    return mb << 20;
}
bool preload_log() {
    static const bool on = std::getenv(RAC_ENV("WIIU_PRELOAD_LOG")) != nullptr;
    return on;
}
double ms_from(OSTime t0) { return static_cast<double>(OSTicksToMicroseconds(OSGetTime() - t0)) / 1000.0; }
Planned* planned(const std::string& path) {  // (under g_files_m)
    const auto it = std::find_if(g_plan.begin(), g_plan.end(), [&](const Planned& p) { return p.path == path; });
    return it != g_plan.end() ? &*it : nullptr;
}
// The file `path` as it is kept; one planned and not begun yet is waited for with `wait` (not a level's banks, group 0: they wait for the
// level before to be let go, and are read from the card until then)
Bytes kept(const std::string& path, bool wait) {
    std::unique_lock lock(g_files_m);
    for (;;) {
        if (const auto it = g_ram.find(path); it != g_ram.end()) return it->second;
        Planned* const p = wait ? planned(path) : nullptr;
        if (p == nullptr || p->group == 0) return nullptr;
        p->wanted = true;
        g_plan_moved.wait(lock);
    }
}
// The files of `group` but those of `but` taken out of the list, the planned ones too; their memory is `dropped`'s to free, after the lock
void take_out(int group, const std::vector<std::filesystem::path>& but, std::vector<Bytes>& dropped) {
    const auto stays = [&](const std::string& path) { return std::any_of(but.begin(), but.end(), [&](const std::filesystem::path& p) { return p.string() == path; }); };
    std::scoped_lock lock(g_files_m);
    for (auto it = g_ram_group.begin(); it != g_ram_group.end();) {
        if (it->second != group || stays(it->first)) {
            ++it;
            continue;
        }
        if (auto r = g_ram.find(it->first); r != g_ram.end()) {
            g_ram_bytes -= r->second->size();
            r->second->stop = true;
            dropped.push_back(std::move(r->second));
            g_ram.erase(r);
        }
        for (auto& [fp, hs] : g_files)
            if (hs.path == it->first) dropped.push_back(std::move(hs.ram));
        it = g_ram_group.erase(it);
    }
    std::erase_if(g_plan, [&](const Planned& p) { return p.group == group && !stays(p.path); });
    g_plan_moved.notify_all();
}
// One file read into the list, on this thread. One of the plan's (`stop`: its thread's end) waits for room: the level before is let go as the
// next one's flight begins, or at its arrival; not once somebody waits for it
bool read_in(int group, const std::string& path, const std::atomic<bool>* stop) {
    const auto begun = [&](const Bytes& b) {  // (in the list, or not to be there: whoever waits for it goes on)
        std::scoped_lock lock(g_files_m);
        std::erase_if(g_plan, [&](const Planned& p) { return p.path == path; });
        if (b != nullptr) {
            g_ram[path] = b;
            g_ram_group[path] = group;
            g_ram_bytes += b->size();
            for (auto& [fp, hs] : g_files)
                if (hs.path == path) hs.ram = b;  // (its handles: their reads from here on)
        }
        g_plan_moved.notify_all();
    };
    std::FILE* f = nullptr;
    long size = 0;
    if (stop != nullptr) give_way(*stop);
    {
        std::scoped_lock fs(g_fs_m);
        f = std::fopen(path.c_str(), "rb");
        if (f != nullptr) {
            std::fseek(f, 0, SEEK_END);
            size = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
        }
    }
    if (f == nullptr) return begun(nullptr), false;
    const auto done = [&] {
        std::scoped_lock fs(g_fs_m);
        std::fclose(f);
    };
    const auto room = [&] {
        std::uint64_t in_list;
        {
            std::scoped_lock lock(g_files_m);
            in_list = g_ram_bytes;
        }
        return in_list + static_cast<std::uint64_t>(size) <= preload_cap() && app_memory_left() > preload_floor() + static_cast<std::uint64_t>(size);
    };
    Bytes b;
    for (int tries = 0; size > 0; ++tries) {
        if (stop != nullptr && stop->load()) break;
        if (room()) {
            b = std::make_shared<Blob>(static_cast<std::size_t>(size));
            if (b->data() != nullptr) break;
            b.reset();
        }
        if (stop == nullptr) break;
        {
            std::scoped_lock lock(g_files_m);
            if (planned(path) == nullptr || std::any_of(g_plan.begin(), g_plan.end(), [](const Planned& p) { return p.wanted; })) break;  // (let go meanwhile; or
                                                                                                                        // it, or one after it, waited for)
        }
        OSSleepTicks(OSMillisecondsToTicks(50));
    }
    begun(b);
    if (b == nullptr) {
        done();
        if (preload_log()) std::printf("[preload] %s: not kept (%ld KB, %llu MB of memory left)\n", path.c_str(), size >> 10, static_cast<unsigned long long>(app_memory_left() >> 20));
        return false;
    }
    // in pieces of 512 KB, as read_at: read whole under the card's lock (25-55 MB, 1.3-3 s) it held the music's and the
    // sounds' streams that long - the sound stalled right before a landing
    bool ok = true;
    for (std::size_t at = 0; at < b->size();) {
        const std::size_t k = std::min<std::size_t>(512 * 1024, b->size() - at);
        std::size_t got = 0;
        if (stop != nullptr) give_way(*stop);
        if (!b->stop.load() && !(stop != nullptr && stop->load())) {
            std::scoped_lock fs(g_fs_m);
            got = std::fread(b->data() + at, 1, k, f);
        }
        at += got;
        ok = got == k;
        b->came(at, !ok || at == b->size());
        if (!ok) break;
    }
    done();
    if (!ok) {  // (cut short: out of the list, and its readers read the card again)
        std::vector<Bytes> dropped;
        std::scoped_lock lock(g_files_m);
        if (const auto r = g_ram.find(path); r != g_ram.end() && r->second == b) {
            g_ram_bytes -= b->size();
            g_ram.erase(r);
            g_ram_group.erase(path);
        }
        for (auto& [fp, hs] : g_files)
            if (hs.ram == b) hs.ram.reset();
    }
    return ok;
}
}  // namespace

namespace {
// (a custom level's session - the EE memory grown past 64 MB, memory_commit -: no file kept in memory while it is on; its sections read
// other levels' worlds, ~20 MB at a time, beside the session's EE memory: the app's memory ran out with the kept files, 2026-11-16)
bool g_session_big = false;
// every kept file dropped (their readers holding one keep it until done)
void drop_all_kept() {
    std::vector<Bytes> dropped;
    {
        std::scoped_lock lock(g_files_m);
        for (auto& [path, b] : g_ram) b->stop = true, dropped.push_back(std::move(b));
        for (auto& [fp, hs] : g_files) dropped.push_back(std::move(hs.ram));
        g_ram.clear();
        g_ram_group.clear();
        g_ram_bytes = 0;
        g_ahead_folder.clear();
        g_plan.clear();
        g_plan_moved.notify_all();
    }
}
}  // namespace


std::uint64_t memory_left() { return app_memory_left(); }

void keep_in_memory(int group, const std::vector<std::filesystem::path>& paths) {
    if (preload_cap() == 0 || group < 0 || group > 3 || g_session_big) return;
    if (!paths.empty()) {  // (another level's file read while this one's are kept - one animation of Blarg's for Kerwan, a class of the Arena's -: 90 MB read
                           // from the card for nothing, 4.5 s)
        std::scoped_lock lock(g_files_m);
        if (!g_ahead_folder.empty() && paths.front().string().compare(0, g_ahead_folder.size(), g_ahead_folder) != 0) return;
    }
    std::vector<Bytes> dropped;  // (freed after the lock)
    take_out(group, paths, dropped);  // (the group's earlier files; a reader holding one keeps it alive)
    dropped.clear();
    const OSTime t0 = OSGetTime();
    std::size_t files = 0;
    for (const auto& p : paths) {
        const std::string path = p.string();
        {
            std::scoped_lock lock(g_files_m);
            if (g_ram.count(path) != 0 || planned(path) != nullptr) continue;  // (there, or on its way)
        }
        if (read_in(group, path, nullptr)) ++files;
    }
    if (preload_log())
        std::printf("[preload] group %d: %zu files read in %.1f ms (%llu MB kept, %llu MB of memory left)\n", group, files, ms_from(t0), static_cast<unsigned long long>(g_ram_bytes >> 20),
                    static_cast<unsigned long long>(app_memory_left() >> 20));
}

// ---- Files read ahead (declared in the port's wiiu_ahead.h, whose thread reads them) ----
bool ahead_plan(const std::string& folder, const std::vector<std::filesystem::path>& data, const std::vector<std::filesystem::path>& banks) {
    std::vector<Bytes> dropped;
    take_out(0, banks, dropped);
    take_out(1, data, dropped);
    std::scoped_lock lock(g_files_m);
    g_ahead_folder = folder;
    if (preload_cap() == 0 || g_session_big || folder.empty()) return false;
    for (int group : {1, 0})
        for (const auto& p : group == 1 ? data : banks)
            if (std::string path = p.string(); g_ram.count(path) == 0 && planned(path) == nullptr) g_plan.push_back({group, std::move(path)});
    return !g_plan.empty();
}
bool ahead_read(const std::atomic<bool>& stop) {
    Planned next;
    {
        std::scoped_lock lock(g_files_m);
        if (stop.load()) g_plan.clear(), g_plan_moved.notify_all();
        if (g_plan.empty()) return false;
        next = g_plan.front();
    }
    {
        const OSTime t0 = OSGetTime();
        const bool ok = read_in(next.group, next.path, &stop);
        if (preload_log())
            std::printf("[preload] ahead: %s %s in %.1f ms (%llu MB kept, %llu MB of memory left)\n", next.path.c_str(), ok ? "read" : "left", ms_from(t0),
                        static_cast<unsigned long long>(g_ram_bytes >> 20), static_cast<unsigned long long>(app_memory_left() >> 20));
    }
    return true;
}
bool ahead_on_its_way(const std::string& path) {
    std::scoped_lock lock(g_files_m);
    if (planned(path) != nullptr) return true;
    const auto r = g_ram.find(path);
    return r != g_ram.end() && !r->second->over.load(std::memory_order_acquire);
}
bool ahead_whole(const std::string& path, std::vector<std::uint8_t>& out) {
    const Bytes b = kept(path, true);
    if (b == nullptr || !b->has(0, b->size(), true)) return false;
    out.assign(b->data(), b->data() + b->size());
    return true;
}
std::shared_ptr<const std::uint8_t> ahead_bytes(const std::string& path, std::size_t& n) {
    const Bytes b = kept(path, false);
    if (b == nullptr || b->in.load(std::memory_order_acquire) != b->size()) return nullptr;
    n = b->size();
    return {b, b->data()};
}
void ahead_let_go(const std::string& path) {
    Bytes b;  // (its memory freed after the lock)
    std::scoped_lock lock(g_files_m);
    std::erase_if(g_plan, [&](const Planned& p) { return p.path == path; });
    g_plan_moved.notify_all();
    if (const auto r = g_ram.find(path); r != g_ram.end()) {
        g_ram_bytes -= r->second->size();
        r->second->stop = true;
        for (auto& [fp, hs] : g_files)
            if (hs.ram == r->second) hs.ram.reset();
        b = std::move(r->second);
        g_ram.erase(r);
        g_ram_group.erase(path);
    }
}

bool read_kept(const std::filesystem::path& path, std::uint64_t offset, void* dst, std::size_t n) {
    const Bytes b = kept(path.string(), n >= (1u << 20));  // (a level's data, read whole: its turn waited for)
    if (b == nullptr || !b->has(offset, n)) return false;
    std::memcpy(dst, b->data() + offset, n);
    return true;
}

// (the SD card's driver writes through at the file's close: fsync is not offered)
bool sync_file(std::FILE* f) { return std::fflush(f) == 0; }

std::FILE* open_file(const std::filesystem::path& path, const char* mode) {
    const Front front;
    std::FILE* f = std::fopen(path.c_str(), mode);  // (outside g_fs_m, as before)
    if (f != nullptr && std::strcmp(mode, "rb") == 0) {
        std::unique_lock lock(g_files_m);
        Handles& hs = g_files[f];  // (a handle of a file closed since: its entry and other handles replaced)
        Bytes ram;
        if (auto it = g_ram.find(path.string()); it != g_ram.end()) ram = it->second;
        std::scoped_lock hl(hs.m, g_fs_m);
        for (int i = 1; i < hs.n; ++i) std::fclose(hs.h[i].f);
        for (Handle& h : hs.h) h = Handle{};
        hs.path = path.string();
        hs.h[0].f = f;
        hs.n = 1;
        hs.ram = ram;
    }
    return f;
}

namespace {
using PackIndex = std::map<std::string, std::pair<std::uint64_t, std::uint64_t>>;  // (a file's offset and size in the pack)
struct Packs {
    std::mutex m;
    std::map<std::string, PackIndex> indexes;  // (by folder, read once; empty: no pack)
    std::string loaded;                        // (the folder whose pack is in memory, read by its first reader)
    std::vector<std::uint8_t> pack;
    std::map<std::string, std::vector<std::uint8_t>> small;  // (the packs under 4 MB, kept once read: the armours', the flight's - every level's load)
} g_packs;
// A folder's pack's list, read once (under g_packs.m)
const PackIndex& pack_index(const std::string& dir) {
    if (const auto it = g_packs.indexes.find(dir); it != g_packs.indexes.end()) return it->second;
    PackIndex ix;
    {
        const Front front;
        std::scoped_lock fs(g_fs_m);
        std::ifstream in(dir + "/files.pack.txt");
        std::string line;
        if (in && std::getline(in, line) && line == "rac1-native files pack 1")
            while (std::getline(in, line)) {
                std::istringstream ls(line);
                std::string name;
                std::uint64_t off = 0, size = 0;
                if (ls >> name >> off >> size) ix[name] = {off, size};
            }
    }
    return g_packs.indexes.emplace(dir, std::move(ix)).first->second;
}
}  // namespace
// The files of a folder, the single ones and its pack's, by name; none: no such folder
std::set<std::string> folder_names(const std::string& dir) {
    std::set<std::string> names;
    {
        const Front front;
        std::scoped_lock fs(g_fs_m);
        if (DIR* const d = opendir(dir.c_str()); d != nullptr) {
            while (const dirent* const e = readdir(d)) names.insert(e->d_name);
            closedir(d);
        }
    }
    std::scoped_lock lock(g_packs.m);
    for (const auto& [name, at] : pack_index(dir)) names.insert(name);
    return names;
}
// A small pack (the armours', the flight's: under 4 MB) read before its first reader asks for it, and kept; on the thread that reads ahead
void ahead_small(const std::string& dir, const std::atomic<bool>& stop) {
    {
        std::scoped_lock lock(g_packs.m);
        if (g_packs.small.count(dir) != 0 || g_packs.loaded == dir) return;
    }
    if (preload_cap() == 0 || g_session_big || stop.load()) return;
    give_way(stop);
    std::FILE* f;
    long size = 0;
    {
        std::scoped_lock fs(g_fs_m);
        f = std::fopen((dir + "/files.pack").c_str(), "rb");
        if (f == nullptr) return;
        std::fseek(f, 0, SEEK_END);
        size = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
    }
    std::vector<std::uint8_t> all;
    if (size > 0 && size < (4 << 20) && app_memory_left() > preload_floor() + static_cast<std::uint64_t>(size)) {
        all.resize(static_cast<std::size_t>(size));
        std::size_t at = 0;
        while (at < all.size() && !stop.load()) {
            give_way(stop);
            const std::size_t k = std::min<std::size_t>(256 * 1024, all.size() - at);
            std::scoped_lock fs(g_fs_m);
            const std::size_t got = std::fread(all.data() + at, 1, k, f);
            at += got;
            if (got < k) break;
        }
        if (at < all.size()) all.clear();
    }
    {
        std::scoped_lock fs(g_fs_m);
        std::fclose(f);
    }
    if (all.empty()) return;
    std::scoped_lock lock(g_packs.m);
    g_packs.small.emplace(dir, std::move(all));
}
void ahead_let_go_pack() {
    std::scoped_lock lock(g_packs.m);
    g_packs.loaded.clear();
    std::vector<std::uint8_t>().swap(g_packs.pack);
}

bool read_packed(const std::string& path, std::vector<std::uint8_t>& out) {
    using Index = PackIndex;
    auto& [m, indexes, loaded, pack, small] = g_packs;
    std::pair<std::uint64_t, std::uint64_t> at_n;
    const size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return false;
    const std::string dir = path.substr(0, slash);
    std::unique_lock lock(m);
    const Index& index = pack_index(dir);
    const auto it = index.find(path.substr(slash + 1));
    if (it == index.end()) return false;
    at_n = it->second;
    if (const auto s = small.find(dir); s != small.end()) {
        if (at_n.first + at_n.second > s->second.size()) return false;
        out.assign(s->second.begin() + static_cast<std::ptrdiff_t>(at_n.first), s->second.begin() + static_cast<std::ptrdiff_t>(at_n.first + at_n.second));
        return true;
    }
    lock.unlock();
    if (const Bytes b = kept(dir + "/files.pack", true); b != nullptr && b->has(at_n.first, static_cast<std::size_t>(at_n.second), true)) {  // (read ahead, or being)
        out.assign(b->data() + at_n.first, b->data() + at_n.first + at_n.second);
        return true;
    }
    lock.lock();
    if (loaded != dir) {  // (the folder's pack read whole, in pieces of 512 KB as read_at: the sound's streams between them)
        const Front front;
        loaded.clear();
        pack.clear();
        pack.shrink_to_fit();
        const OSTime t0 = OSGetTime();
        std::FILE* f;
        long size;
        {
            std::scoped_lock fs(g_fs_m);
            f = std::fopen((dir + "/files.pack").c_str(), "rb");
            if (f == nullptr) return false;
            std::fseek(f, 0, SEEK_END);
            size = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
        }
        pack.resize(size > 0 ? static_cast<std::size_t>(size) : 0);
        bool ok = true;
        for (std::size_t at = 0; at < pack.size();) {
            const std::size_t k = std::min<std::size_t>(512 * 1024, pack.size() - at);
            std::size_t got;
            {
                std::scoped_lock fs(g_fs_m);
                got = std::fread(pack.data() + at, 1, k, f);
            }
            at += got;
            if (got < k) {
                ok = false;
                break;
            }
        }
        {
            std::scoped_lock fs(g_fs_m);
            std::fclose(f);
        }
        if (!ok) {
            pack.clear();
            return false;
        }
        loaded = dir;
        if (std::getenv(RAC_ENV("LOAD_PROF")) != nullptr)
            std::printf("[load] %s/files.pack: %zu files, %zu KB in %.0f ms\n", dir.c_str(), index.size(), pack.size() >> 10,
                        static_cast<double>(OSTicksToMicroseconds(OSGetTime() - t0)) / 1000.0);
    }
    if (at_n.first + at_n.second > pack.size()) return false;
    out.assign(pack.begin() + static_cast<std::ptrdiff_t>(at_n.first), pack.begin() + static_cast<std::ptrdiff_t>(at_n.first + at_n.second));
    if (pack.size() < (4u << 20) && preload_cap() != 0) {
        small.emplace(dir, std::move(pack));
        pack = {};
        loaded.clear();
    }
    return true;
}

void close_file(std::FILE* f) {
    const Front front;
    Handle extra[3];
    int n = 0;
    {
        std::scoped_lock lock(g_files_m);
        if (auto it = g_files.find(f); it != g_files.end()) {
            {
                std::scoped_lock hl(it->second.m);
                for (int i = 1; i < it->second.n; ++i) extra[n++] = it->second.h[i];
            }
            g_files.erase(it);
        }
    }
    std::scoped_lock fs(g_fs_m);
    for (int i = 0; i < n; ++i) std::fclose(extra[i].f);
    std::fclose(f);
}

// (no pread here: a seek and a read under the file's lock)
std::int64_t read_at(std::FILE* f, std::uint64_t offset, void* dst, std::size_t n) {
    static const double slow_ms = std::getenv(RAC_ENV("WIIU_SLOW_READ")) != nullptr ? std::atof(std::getenv(RAC_ENV("WIIU_SLOW_READ"))) : -1.0;
    const OSTime t0 = OSGetTime();
    Handles* hs = nullptr;
    Bytes ram;
    {
        std::scoped_lock lock(g_files_m);
        if (auto it = g_files.find(f); it != g_files.end()) {
            hs = &it->second;
            ram = hs->ram;
        }
    }
    if (ram != nullptr) {  // (kept in memory, as far as it has come)
        if (offset >= ram->size()) return 0;
        const std::size_t k = std::min<std::size_t>(n, ram->size() - offset);
        if (ram->has(offset, k)) {
            std::memcpy(dst, ram->data() + offset, k);
            return static_cast<std::int64_t>(k);
        }
    }
    const Front front;
    Handle one{f};
    std::unique_lock<std::mutex> hl;
    Handle* h = nullptr;
    if (hs != nullptr) {
        hl = std::unique_lock<std::mutex>(hs->m);
        // the handle just before the read (up to 4 MB: ahead within a cluster chain is cheap), else a new one, else the least used lately
        for (int i = 0; i < hs->n; ++i)
            if (hs->h[i].pos != ~0ull && hs->h[i].pos <= offset && offset - hs->h[i].pos <= (4u << 20) && (h == nullptr || hs->h[i].pos > h->pos)) h = &hs->h[i];
        if (h == nullptr && hs->n < 4) {
            std::scoped_lock fs(g_fs_m);
            if (std::FILE* g = std::fopen(hs->path.c_str(), "rb"); g != nullptr) {
                h = &hs->h[hs->n++];
                h->f = g;
            }
        }
        if (h == nullptr) {
            h = &hs->h[0];
            for (int i = 1; i < hs->n; ++i)
                if (hs->h[i].used < h->used) h = &hs->h[i];
        }
    } else {
        h = &one;
    }
    h->used = ++g_reads;
    if (h->pos != offset) {
        std::scoped_lock fs(g_fs_m);
        if (fseeko(h->f, static_cast<off_t>(offset), SEEK_SET) != 0) {
            h->pos = ~0ull;
            return -1;
        }
    }
    std::int64_t r = 0;
    for (std::size_t at = 0; at < n;) {  // (in pieces: another file's read between them)
        const std::size_t k = std::min<std::size_t>(512 * 1024, n - at);
        std::size_t got;
        {
            std::scoped_lock fs(g_fs_m);
            got = std::fread(static_cast<std::uint8_t*>(dst) + at, 1, k, h->f);
        }
        r += static_cast<std::int64_t>(got);
        at += got;
        if (got < k) break;
    }
    h->pos = offset + static_cast<std::uint64_t>(r);
    if (slow_ms >= 0.0) {  // (testing, RAC1_WIIU_SLOW_READ=<ms>: the reads slower than that)
        const double ms = static_cast<double>(OSTicksToMicroseconds(OSGetTime() - t0)) / 1000.0;
        if (ms > slow_ms) std::printf("[wiiu] read %llu bytes at %llu: %.1f ms\n", static_cast<unsigned long long>(n), static_cast<unsigned long long>(offset), ms);
    }
    return r;
}

void will_need(std::FILE*, std::uint64_t, std::uint64_t) {}

// (no memory mapping: the file read whole into memory)
bool map_file(const std::filesystem::path& path, const std::byte** data, std::size_t* size) {
    const Front front;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    auto* buf = static_cast<std::byte*>(std::malloc(n > 0 ? static_cast<std::size_t>(n) : 1));
    const bool ok = buf != nullptr && std::fread(buf, 1, static_cast<std::size_t>(n), f) == static_cast<std::size_t>(n);
    std::fclose(f);
    if (!ok) {
        std::free(buf);
        return false;
    }
    *data = buf;
    *size = static_cast<std::size_t>(n);
    return true;
}

void unmap_file(const std::byte* data, std::size_t) { std::free(const_cast<std::byte*>(data)); }

// ---- Reserved memory: no virtual memory to reserve in, so the whole block allocated at once (zeros); the EE memory's sessions
// grow inside it (ee_memory.cpp: 64 MB, a custom level's session up to RAC1_SESSION_RAM_MB - wiiu_main.cpp's 128 by default) ----
void* memory_reserve(std::size_t bytes) {
    void* p = std::aligned_alloc(4096, bytes);
    if (p != nullptr) std::memset(p, 0, bytes);
    return p;
}
bool memory_commit(void* base, std::size_t bytes) {
    // (a session's memory on: the kept files dropped, none kept while it is. The original's own 64 MB come with their slack, ps2's EE_SLACK)
    if (base != nullptr && bytes > (65u << 20) && !g_session_big) {
        const std::uint64_t kept = g_ram_bytes;
        g_session_big = true;
        drop_all_kept();
        std::printf("[preload] a session's memory on (%zu MB): %llu MB of kept files dropped, none kept until it ends; %llu MB of memory left\n", bytes >> 20,
                    static_cast<unsigned long long>(kept >> 20), static_cast<unsigned long long>(app_memory_left() >> 20));
    }
    return base != nullptr;
}
void memory_discard(void* base, std::size_t from, std::size_t to) {
    if (base != nullptr && to > from) std::memset(static_cast<char*>(base) + from, 0, to - from);
    if (from <= (64u << 20)) g_session_big = false;  // (back to the original's 64 MB: files kept again)
}
void memory_release(void* base, std::size_t) { std::free(base); }

// ---- Folders: everything beside the game's data on the SD card (the working directory) ----
// (<PREFIX>_WIIU_CONFIG_DIR: another folder for the options, for a run that must leave the player's alone)
std::filesystem::path config_dir() {
    static const std::filesystem::path d = std::getenv(RAC_ENV("WIIU_CONFIG_DIR")) != nullptr ? std::getenv(RAC_ENV("WIIU_CONFIG_DIR")) : "config";
    return d;
}
std::filesystem::path data_dir() { return "data"; }
std::filesystem::path executable_path() { return RAC_GAME_APP_NAME ".rpx"; }
// The language chosen in the console's System Settings, only read: what a game starts in before the player has chosen one in it. "en" when it cannot be told
std::string system_language() {
    static const std::string chosen = [] {
        constexpr const char* kNames[] = {"ja", "en", "fr", "de", "it", "es", "zh", "ko", "nl", "pt", "ru", "zh"};  // (the system's order)
        const std::string other = "en";
        const UCHandle h = UCOpen();
        if (h < 0) return other;
        alignas(0x40) static std::uint32_t value = 1;
        alignas(0x40) static UCSysConfig asked{};
        std::strcpy(asked.name, "cafe.language");
        asked.dataType = UC_DATATYPE_UNSIGNED_INT, asked.dataSize = sizeof value, asked.data = &value;
        const UCError e = UCReadSysConfig(h, 1, &asked);
        UCClose(h);
        std::printf("[wiiu] the console's own language: %u (read: %d, %d)\n", static_cast<unsigned>(value), static_cast<int>(e), static_cast<int>(asked.error));
        return e == UC_ERROR_OK && asked.error == UC_ERROR_OK && value < std::size(kNames) ? std::string(kNames[value]) : other;
    }();
    return chosen;
}

// ---- Programs: none on the console ----
int run_quiet(const std::vector<std::string>&) { return -1; }
void launch_updater(const std::vector<std::string>&, const std::filesystem::path&) {}
std::string python_program() { return ""; }

// ---- The environment ----
std::vector<std::string> environment_names(const char* prefix) {
    std::vector<std::string> out;
    const std::size_t n = std::strlen(prefix);
    for (char** e = environ; e != nullptr && *e != nullptr; ++e)
        if (std::strncmp(*e, prefix, n) == 0) {
            const char* eq = std::strchr(*e, '=');
            out.emplace_back(*e, eq != nullptr ? static_cast<std::size_t>(eq - *e) : std::strlen(*e));
        }
    return out;
}
void unset_environment(const char* name) { unsetenv(name); }
void set_environment(const char* name, const char* value) { ::setenv(name, value, 1); }
void set_environment(const char* name, const std::string& value) { ::setenv(name, value.c_str(), 1); }

// ---- The restart: an .rpx does not start itself again ----
bool can_relaunch_self(int, char**) { return false; }
bool relaunch_self(int, char**) { return false; }

// ---- Threads and time ----
std::uint64_t thread_id() { return reinterpret_cast<std::uintptr_t>(OSGetCurrentThread()); }
void set_thread_name(const char* name) { OSSetThreadName(OSGetCurrentThread(), name); }
// (the cores: each thread is created on the core it runs on, by the game's Wii U code; nothing to place here)
void place_thread(ThreadKind) {}
void placement_report() {}
double thread_cpu_ms() { return static_cast<double>(OSTicksToMicroseconds(OSGetSystemTime())) / 1000.0; }
bool local_time(std::time_t t, std::tm* out) { return localtime_r(&t, out) != nullptr; }

// ---- The process: no accounts here ----
bool process_memory(ProcessMemory*) { return false; }
double process_cpu_ms() { return thread_cpu_ms(); }
int cpu_count() { return 3; }
bool process_threads(std::vector<ThreadTime>*) { return false; }
bool gpu_client_info(GpuClientInfo*) { return false; }
void process_begin() {}
void process_end() {}
void print_backtrace(int) {}
int capture_backtrace(void**, int) { return 0; }
void print_backtrace_frames(void* const*, int) {}

}  // namespace rac::platform
