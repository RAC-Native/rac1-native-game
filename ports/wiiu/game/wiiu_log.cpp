#include "wiiu_log.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include <coreinit/debug.h>
#include <coreinit/event.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <sys/iosupport.h>
#include <unistd.h>
#include <whb/log.h>

namespace {
constexpr uint32_t kRing = 256 * 1024;   // (a power of two)
constexpr uint32_t kLine = 1023;         // (a longer line goes out in pieces)
constexpr uint32_t kPacket = 1400;       // (the lines sent together, a datagram that the network does not cut: fewer calls)
char g_ring[kRing];
std::atomic<uint32_t> g_in{0}, g_out{0};  // (bytes ever written, ever sent)
std::mutex g_in_m;   // the writers: the game's thread's lines, the workers', the main thread's
std::mutex g_out_m;  // who sends
std::atomic<bool> g_apart{false};
OSEvent g_more;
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
        OSConsoleWrite(packet + n, k);
        n += k;
        out += k;
    }
    if (n == 0) return false;
    packet[n] = 0;
    WHBLogWrite(packet);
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
    if (const char* e = std::getenv("RAC1_WIIU_LOG_THREAD"); e != nullptr && std::atoi(e) == 0) return;
    OSInitEvent(&g_more, FALSE, OS_EVENT_MODE_AUTO);
    if (!OSCreateThread(&g_thread, sender, 0, nullptr, g_stack + sizeof g_stack, sizeof g_stack, 30, OS_THREAD_ATTRIB_AFFINITY_ANY)) return;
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
            return;
        }
        OSSleepTicks(OSMillisecondsToTicks(1));
    }
}
