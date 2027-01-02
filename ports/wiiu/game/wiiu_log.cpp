#include "wiiu_log.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include <coreinit/debug.h>
#include <coreinit/event.h>
#include <coreinit/filesystem_fsa.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/iosupport.h>
#include <sys/socket.h>
#include <unistd.h>
#include <whb/log.h>

#include "rac1_sim_id.h"
#include "wiiu_heap.h"
#include <rac1_version.h>

extern "C" ssize_t __real_sendto(int fd, const void* buf, size_t size, int flags, const struct sockaddr* to, socklen_t to_size);  // (wiiu_net_thread.cpp's is for the game's)

namespace {
constexpr uint32_t kRing = 256 * 1024;   // (a power of two)
constexpr uint32_t kLine = 1023;         // (a longer line goes out in pieces)
constexpr uint32_t kPacket = 1400;       // (the lines sent together, a datagram that the network does not cut: fewer calls)
char g_ring[kRing];
std::atomic<uint32_t> g_in{0}, g_out{0};  // (bytes ever written, ever sent)
std::mutex g_in_m;   // the writers: the game's thread's lines, the workers', the main thread's
std::mutex g_out_m;  // who sends
std::atomic<bool> g_apart{false};
bool g_console = true;  // (the system's own log written too, RAC1_WIIU_LOG_CONSOLE)
OSEvent g_more;
// RAC1_WIIU_LOG_TO=<address>: the lines sent to that machine alone, and again when the socket is full. WHBLogWrite's go to everybody and are not looked
// at again: what an access point says to everybody it says slowly, and a long run of lines lost two in three
int g_fd = -1;
sockaddr_in g_to{};
uint32_t g_packets = 0, g_again = 0, g_given_up = 0;
void to_it(const char* p, uint32_t n) {
    ++g_packets;
    for (int k = 0; k < 60; ++k) {
        if (__real_sendto(g_fd, p, n, 0, reinterpret_cast<const sockaddr*>(&g_to), sizeof g_to) == static_cast<ssize_t>(n)) return;
        ++g_again;
        OSSleepTicks(OSMillisecondsToTicks(1));
    }
    ++g_given_up;
}
OSThread g_thread;
alignas(16) unsigned char g_stack[16 * 1024];

// the oldest whole lines, a packet's; false: none
bool send_some() {
    static char packet[kPacket + 1];
    std::lock_guard<std::mutex> lk(g_out_m);
    uint32_t out = g_out.load(std::memory_order_relaxed), n = 0;
    const uint32_t in = g_in.load(std::memory_order_acquire);
    for (;;) {
        uint32_t k = 0;
        bool whole = false;
        while (out + k != in && k < kLine && !whole) whole = g_ring[(out + k++) % kRing] == '\n';
        if (!whole && k < kLine) break;  // (its end not written yet)
        if (n + k > kPacket) break;      // (the next packet's)
        for (uint32_t i = 0; i < k; ++i) packet[n + i] = g_ring[(out + i) % kRing];
        packet[n + k] = 0;
        if (g_console) OSConsoleWrite(packet + n, k);
        n += k;
        out += k;
    }
    if (n == 0) return false;
    packet[n] = 0;
    if (g_fd >= 0) to_it(packet, n);
    else WHBLogWrite(packet);
    g_out.store(out, std::memory_order_release);
    return true;
}
int sender(int, const char**) {
    for (;;) {
        while (send_some()) {
        }
        OSWaitEvent(&g_more);
    }
    return 0;
}

ssize_t console_write(struct _reent*, void*, const char* p, size_t n) {
    std::lock_guard<std::mutex> lk(g_in_m);
    for (size_t done = 0; done < n;) {
        const uint32_t in = g_in.load(std::memory_order_relaxed), room = kRing - (in - g_out.load(std::memory_order_acquire));
        if (room == 0) {  // (full: this thread waits for the sender, or sends)
            if (g_apart.load(std::memory_order_relaxed)) {
                OSSignalEvent(&g_more);
                OSSleepTicks(OSMillisecondsToTicks(1));
            } else if (!send_some()) {
                break;
            }
            continue;
        }
        const auto k = static_cast<uint32_t>(std::min<size_t>({n - done, room, kRing - in % kRing}));
        std::memcpy(g_ring + in % kRing, p + done, k);
        g_in.store(in + k, std::memory_order_release);
        done += k;
    }
    if (g_apart.load(std::memory_order_relaxed)) OSSignalEvent(&g_more);
    else
        while (send_some()) {
        }
    return static_cast<ssize_t>(n);
}
devoptab_t g_dot = {};
}  // namespace

void wiiu_log_start() {
    g_dot.name = "console";
    g_dot.write_r = &console_write;
    devoptab_list[STD_OUT] = &g_dot;
    devoptab_list[STD_ERR] = &g_dot;
    if (const char* e = std::getenv("RAC1_WIIU_LOG_CONSOLE"); e != nullptr) g_console = std::atoi(e) != 0;
    if (const char* e = std::getenv("RAC1_WIIU_LOG_TO"); e != nullptr && inet_aton(e, &g_to.sin_addr) != 0) {
        g_to.sin_family = AF_INET;
        g_to.sin_port = htons(4405);
        g_fd = socket(AF_INET, SOCK_DGRAM, 0);
    }
    if (const char* e = std::getenv("RAC1_WIIU_LOG_THREAD"); e != nullptr && std::atoi(e) == 0) return;
    uint32_t cores = OS_THREAD_ATTRIB_AFFINITY_ANY;
    if (const char* e = std::getenv("RAC1_WIIU_LOG_CORE"); e != nullptr && std::atoi(e) >= 0 && std::atoi(e) <= 2) cores = OS_THREAD_ATTRIB_AFFINITY_CPU0 << std::atoi(e);
    OSInitEvent(&g_more, FALSE, OS_EVENT_MODE_AUTO);
    if (!OSCreateThread(&g_thread, sender, 0, nullptr, g_stack + sizeof g_stack, sizeof g_stack, 30, static_cast<OSThreadAttributes>(cores))) return;
    OSSetThreadName(&g_thread, "rac1 log");
    g_apart.store(true);
    OSResumeThread(&g_thread);
}

void wiiu_log_sync() {
    g_apart.store(false);
    for (int k = 0; k < 300; ++k) {  // (a sender stopped in the middle of its line: not waited for ever)
        if (g_out_m.try_lock()) {
            g_out_m.unlock();
            while (send_some()) {
            }
            break;
        }
        OSSleepTicks(OSMillisecondsToTicks(1));
    }
    if (g_fd < 0) return;
    char s[96];
    std::snprintf(s, sizeof s, "%u packets of lines, %u times again, %u given up", static_cast<unsigned>(g_packets), static_cast<unsigned>(g_again), static_cast<unsigned>(g_given_up));
    wiiu_log_say(s);
}

bool wiiu_log_say(const char* s) {
    if (g_fd < 0) return false;
    char line[256];
    std::snprintf(line, sizeof line, "rac1-wiiu: %s\n", s);
    to_it(line, static_cast<uint32_t>(std::strlen(line)));
    return true;
}

// ---- crash.txt ----
// By a file client of this file's own: the C library's files may be in the hands of the thread that fell.
namespace {
constexpr const char* kFall = "/vol/external01/rac1-native/crash.txt";
constexpr const char* kFallBefore = "/vol/external01/rac1-native/crash-before.txt";
constexpr uint32_t kFallLog = 160 * 1024;  // (of the log's ring: an evening of play writes little)
constexpr int kFallLines = 4;
char g_fall_line[kFallLines][512];
std::atomic<uint32_t> g_fall_n{0};
alignas(64) char g_fall_out[8 * 1024];
struct Fall {
    int fsa = -1;
    FSAFileHandle file = 0;
    uint32_t n = 0;
    void send() {
        if (n != 0) FSAWriteFile(fsa, g_fall_out, 1, n, file, 0);
        n = 0;
    }
    void put(char c) {
        g_fall_out[n++] = c;
        if (n == sizeof g_fall_out) send();
    }
    void put(const char* s) {
        while (*s != 0) put(*s++);
    }
};
// four numbers with a dot between them at ring place `i`: how many characters (0: not an address)
uint32_t fall_address(uint32_t i, uint32_t end) {
    const uint32_t from = i;
    for (int part = 0; part < 4; ++part) {
        if (part != 0 && (i == end || g_ring[i++ % kRing] != '.')) return 0;
        uint32_t digits = 0;
        while (i != end && digits < 4 && g_ring[i % kRing] >= '0' && g_ring[i % kRing] <= '9') ++i, ++digits;
        if (digits == 0 || digits > 3) return 0;
    }
    return i != end && g_ring[i % kRing] == '.' ? 0 : i - from;
}
}  // namespace

void wiiu_fall_line(const char* s) {
    char* to = g_fall_line[g_fall_n.fetch_add(1) % kFallLines];
    std::strncpy(to, s, sizeof g_fall_line[0] - 1);
}
void wiiu_fall_tell(const char* why) {
    static std::atomic<bool> told{false};
    if (told.exchange(true)) return;
    FSAInit();
    Fall f;
    f.fsa = FSAAddClient(nullptr);
    if (f.fsa < 0) return;
    FSARemove(f.fsa, kFallBefore);
    FSARename(f.fsa, kFall, kFallBefore);
    if (FSAOpenFileEx(f.fsa, kFall, "w", static_cast<FSMode>(0x666), static_cast<FSOpenFileFlags>(0), 0, &f.file) == FS_ERROR_OK) {
        char s[600], heap[200];
        OSCalendarTime t;
        OSTicksToCalendarTime(OSGetTime(), &t);
        const char* thread = OSGetThreadName(OSGetCurrentThread());
        std::snprintf(s, sizeof s, "RAC1 Native for Wii U fell: %s, in the thread \"%s\"\n%04d-%02d-%02d %02d:%02d:%02d, version %s, build %s\n", why, thread != nullptr ? thread : "?",
                      static_cast<int>(t.tm_year), static_cast<int>(t.tm_mon) + 1, static_cast<int>(t.tm_mday), static_cast<int>(t.tm_hour), static_cast<int>(t.tm_min),
                      static_cast<int>(t.tm_sec), RAC1_VERSION, RAC1_SIM_ID);
        f.put(s);
        wiiu_heap_line(heap, sizeof heap);
        f.put("memory: ");
        f.put(heap);
        f.put("\n\nWhat was thrown last, the oldest first:\n");
        const uint32_t lines = g_fall_n.load();
        for (uint32_t i = lines > kFallLines ? lines - kFallLines : 0; i < lines; ++i) {
            f.put(g_fall_line[i % kFallLines]);
            f.put('\n');
        }
        f.put("\nThe log's last lines:\n");
        const uint32_t end = g_in.load(std::memory_order_acquire);
        uint32_t i = end > kFallLog ? end - kFallLog : 0;
        if (i != 0)
            while (i != end && g_ring[i++ % kRing] != '\n') {
            }
        for (bool number = false; i != end;) {
            const char c = g_ring[i % kRing];
            const bool digit = c >= '0' && c <= '9';
            if (const uint32_t n = digit && !number ? fall_address(i, end) : 0; n != 0) {
                f.put("(address)");
                i += n;
            } else {
                f.put(c);
                ++i;
            }
            number = digit || c == '.';
        }
        f.send();
        FSACloseFile(f.fsa, f.file);
        FSAFlushVolume(f.fsa, "/vol/external01");
    }
    FSADelClient(f.fsa);
}
