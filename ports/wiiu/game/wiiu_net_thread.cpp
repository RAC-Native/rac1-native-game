// wiiu_net_thread.cpp: the game's UDP sockets on two threads of their own (RAC1_WIIU_NET_THREAD, default 1; 0: each call asks the console there and then, as before).
//
// A socket call on this console is a question to its I/O processor: the thread that makes it stands still until the answer comes, some tenths of a millisecond, also when there is
// nothing to read. The engine (rac/net/udp.cpp) reads until nothing is left and sends two or three packets at each step of a game over the network, all of it on the game's
// thread: 2 to 3 ms of a step's 16.7 were spent so. Here recvfrom() takes from a ring that one thread fills as the packets come, and sendto() puts into a ring that
// another empties at once; both stand still on the first core, where there is room. What is sent and read, and when the game looks at it, is as before.
//
// The three calls are the linker's --wrap (CMakeLists.txt): the engine's file is the PC's. Only the sockets recvfrom() is called for are taken over (the engine's UDP ones; curl's are
// read with recv).
#include "wiiu_net_thread.h"

#include <coreinit/event.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <netinet/in.h>
#include <platform/pinned_thread.h>
#include <sys/select.h>
#include <sys/socket.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>

extern "C" {
ssize_t __real_recvfrom(int fd, void* buf, size_t size, int flags, struct sockaddr* from, socklen_t* from_size);
ssize_t __real_sendto(int fd, const void* buf, size_t size, int flags, const struct sockaddr* to, socklen_t to_size);
int __real_close(int fd);
}

namespace {
constexpr size_t kMost = 1472;     // (what fits an Ethernet frame; the engine's packets are 1200 bytes at most)
constexpr uint32_t kIn = 512, kOut = 256;  // packets (a joining state comes in bursts of some hundred)
constexpr int kSockets = 4;

struct Packet {
    sockaddr_in at;
    int fd;
    uint32_t size;
    uint8_t data[kMost];
};
struct Ring {  // (one writer, one reader)
    std::atomic<uint32_t> in{0}, out{0};
    uint32_t waiting() const { return in.load(std::memory_order_acquire) - out.load(std::memory_order_acquire); }
};
struct Socket {
    std::atomic<int> fd{-1};
    Ring ring;
    std::unique_ptr<Packet[]> packets;
};
Socket g_sockets[kSockets];
std::mutex g_table;  // (a socket taken over or given back)
std::mutex g_send;   // (the writers of the ring of what is sent: the game's thread, the keepalive's, the menu's)
Ring g_out;
std::unique_ptr<Packet[]> g_out_packets;
OSEvent g_new_socket, g_more_out;
std::atomic<uint32_t> g_rounds{0};  // (the reader's rounds: a socket closed is out of its select() two rounds later)
std::atomic<uint32_t> g_n_in{0}, g_n_out{0}, g_n_direct{0}, g_n_lost{0}, g_most_in{0};
rac1::PinnedThread* g_threads = nullptr;  // (two; never destroyed: a thread asleep would be waited for for ever)
bool g_started = false, g_on = false;
std::atomic<bool> g_stop{false};
// (0: the reader stands still in select() until a packet comes. Else it looks every so many us: the emulator's select() holds its whole core, and nothing else of the first
// core's ran. RAC1_WIIU_NET_LOOK)
uint32_t g_look_us = 0;

Socket* taken(int fd) {
    if (fd < 0) return nullptr;
    for (Socket& s : g_sockets)
        if (s.fd.load(std::memory_order_acquire) == fd) return &s;
    return nullptr;
}

bool read_into(Socket& s, int fd) {  // (whether there was a packet)
    for (bool any = false;; any = true) {
        const uint32_t in = s.ring.in.load(std::memory_order_relaxed);
        if (in - s.ring.out.load(std::memory_order_acquire) >= kIn) return any;  // (full: left with the console until the game takes some)
        Packet& p = s.packets[in % kIn];
        socklen_t len = sizeof p.at;
        const ssize_t n = __real_recvfrom(fd, p.data, sizeof p.data, 0, reinterpret_cast<sockaddr*>(&p.at), &len);
        if (n < 0) return any;
        p.fd = fd;
        p.size = static_cast<uint32_t>(n);
        s.ring.in.store(in + 1, std::memory_order_release);
        g_n_in.fetch_add(1, std::memory_order_relaxed);
        const uint32_t w = in + 1 - s.ring.out.load(std::memory_order_relaxed);
        if (w > g_most_in.load(std::memory_order_relaxed)) g_most_in.store(w, std::memory_order_relaxed);
    }
}

void reader() {
    while (!g_stop.load(std::memory_order_acquire)) {
        g_rounds.fetch_add(1, std::memory_order_acq_rel);
        fd_set set;
        FD_ZERO(&set);
        int fds[kSockets], top = -1;
        bool full = false;
        for (int i = 0; i < kSockets; ++i) {
            fds[i] = g_sockets[i].fd.load(std::memory_order_acquire);
            if (fds[i] < 0) continue;
            if (g_sockets[i].ring.waiting() >= kIn) {
                full = true;
                fds[i] = -1;
                continue;
            }
            FD_SET(fds[i], &set);
            top = std::max(top, fds[i]);
        }
        if (top < 0) {
            if (full) OSSleepTicks(OSMillisecondsToTicks(1));
            else OSWaitEventWithTimeout(&g_new_socket, OSMillisecondsToTicks(100));
            continue;
        }
        timeval wait{0, g_look_us != 0 ? 0 : 20'000};
        const int n = select(top + 1, &set, nullptr, nullptr, &wait);
        if (n < 0) OSSleepTicks(OSMillisecondsToTicks(1));  // (a socket closed meanwhile)
        if (n == 0 && g_look_us != 0) OSSleepTicks(OSMicrosecondsToTicks(g_look_us));
        if (n <= 0) continue;
        bool any = false;
        for (int i = 0; i < kSockets; ++i)
            if (fds[i] >= 0 && FD_ISSET(fds[i], &set) && g_sockets[i].fd.load(std::memory_order_acquire) == fds[i]) any = read_into(g_sockets[i], fds[i]) || any;
        if (!any) OSSleepTicks(OSMillisecondsToTicks(1));  // (nothing after all: this thread is above the core's others)
    }
}

void writer() {
    while (!g_stop.load(std::memory_order_acquire)) {
        OSWaitEvent(&g_more_out);
        for (;;) {
            const uint32_t out = g_out.out.load(std::memory_order_relaxed);
            if (out == g_out.in.load(std::memory_order_acquire)) break;
            const Packet& p = g_out_packets[out % kOut];
            if (__real_sendto(p.fd, p.data, p.size, 0, reinterpret_cast<const sockaddr*>(&p.at), sizeof p.at) != static_cast<ssize_t>(p.size))
                g_n_lost.fetch_add(1, std::memory_order_relaxed);
            g_n_out.fetch_add(1, std::memory_order_relaxed);
            g_out.out.store(out + 1, std::memory_order_release);
        }
    }
}

// (under g_table)
void start() {
    if (g_started) return;
    g_started = true;
    if (const char* e = std::getenv("RAC1_WIIU_NET_THREAD"); e != nullptr && std::atoi(e) == 0) return;
    g_out_packets.reset(new (std::nothrow) Packet[kOut]);
    if (g_out_packets == nullptr) return;
    if (const char* e = std::getenv("RAC1_WIIU_NET_LOOK")) g_look_us = static_cast<uint32_t>(std::max(0, std::atoi(e)));
    else if (const char* c = std::getenv("RAC1_WIIU_CEMU"); c != nullptr && std::atoi(c) != 0) g_look_us = 1000;
    OSInitEvent(&g_new_socket, FALSE, OS_EVENT_MODE_AUTO);
    OSInitEvent(&g_more_out, FALSE, OS_EVENT_MODE_AUTO);
    g_threads = new rac1::PinnedThread[2];
    // (above the other threads of the first core: they run for some microseconds a packet and stand still the rest)
    g_on = g_threads[0].start(0, 9, "rac1 net in", reader, 32u * 1024u);
    g_on = g_threads[1].start(0, 9, "rac1 net out", writer, 32u * 1024u) && g_on;
    std::printf("[wiiu] the UDP sockets on threads of their own: %s\n", g_on ? "yes" : "no thread: as before");
}

Socket* take_over(int fd) {
    if (fd < 0 || fd >= FD_SETSIZE) return nullptr;
    std::lock_guard<std::mutex> lock(g_table);
    start();
    if (!g_on) return nullptr;
    if (Socket* s = taken(fd)) return s;
    for (Socket& s : g_sockets) {
        if (s.fd.load(std::memory_order_acquire) >= 0) continue;
        if (s.packets == nullptr) s.packets.reset(new (std::nothrow) Packet[kIn]);
        if (s.packets == nullptr) return nullptr;
        s.ring.in.store(0, std::memory_order_relaxed);
        s.ring.out.store(0, std::memory_order_relaxed);
        s.fd.store(fd, std::memory_order_release);
        OSSignalEvent(&g_new_socket);
        return &s;
    }
    return nullptr;
}
}  // namespace

extern "C" ssize_t __wrap_recvfrom(int fd, void* buf, size_t size, int flags, struct sockaddr* from, socklen_t* from_size) {
    Socket* s = taken(fd);
    if (s == nullptr) s = take_over(fd);
    if (s == nullptr) return __real_recvfrom(fd, buf, size, flags, from, from_size);
    const uint32_t out = s->ring.out.load(std::memory_order_relaxed);
    if (out == s->ring.in.load(std::memory_order_acquire)) {
        errno = EWOULDBLOCK;
        return -1;
    }
    const Packet& p = s->packets[out % kIn];
    const size_t n = std::min<size_t>(size, p.size);
    std::memcpy(buf, p.data, n);
    if (from != nullptr && from_size != nullptr) {
        std::memcpy(from, &p.at, std::min<size_t>(*from_size, sizeof p.at));
        *from_size = sizeof p.at;
    }
    s->ring.out.store(out + 1, std::memory_order_release);
    return static_cast<ssize_t>(n);
}

extern "C" ssize_t __wrap_sendto(int fd, const void* buf, size_t size, int flags, const struct sockaddr* to, socklen_t to_size) {
    if (taken(fd) != nullptr && size <= kMost && to != nullptr && to_size == sizeof(sockaddr_in)) {
        std::lock_guard<std::mutex> lock(g_send);
        const uint32_t in = g_out.in.load(std::memory_order_relaxed);
        if (in - g_out.out.load(std::memory_order_acquire) < kOut) {
            Packet& p = g_out_packets[in % kOut];
            std::memcpy(&p.at, to, sizeof p.at);
            p.fd = fd;
            p.size = static_cast<uint32_t>(size);
            std::memcpy(p.data, buf, size);
            g_out.in.store(in + 1, std::memory_order_release);
            OSSignalEvent(&g_more_out);
            return static_cast<ssize_t>(size);
        }
        // (the ring full, a state on its way to a newcomer: this one waits for the console itself)
    }
    g_n_direct.fetch_add(1, std::memory_order_relaxed);
    return __real_sendto(fd, buf, size, flags, to, to_size);
}

extern "C" int __wrap_close(int fd) {
    if (Socket* s = taken(fd)) {
        rac1_wiiu_net_flush(100);  // (its last words)
        std::lock_guard<std::mutex> lock(g_table);
        s->fd.store(-1, std::memory_order_release);
        // (the reader out of the select() that has it)
        for (const uint32_t from = g_rounds.load(std::memory_order_acquire); g_rounds.load(std::memory_order_acquire) - from < 2;) {
            OSSignalEvent(&g_new_socket);
            OSSleepTicks(OSMillisecondsToTicks(1));
        }
    }
    return __real_close(fd);
}

// Counted on the clock. Asleep it would be up to 2,000 naps a second while a player is held up, each with its alarm, and in the first of such naps the slow steps of wiiu_slow.h began
void rac1_wiiu_nap(unsigned us) {
    static const bool asleep = std::getenv("RAC1_WIIU_NAPS") != nullptr && std::atoi(std::getenv("RAC1_WIIU_NAPS")) != 0;
    const uint32_t ticks = static_cast<uint32_t>(OSMicrosecondsToTicks(us)), from = static_cast<uint32_t>(OSGetSystemTick());
    if (asleep) return OSSleepTicks(ticks);
    while (static_cast<uint32_t>(OSGetSystemTick()) - from < ticks) {
    }
}

void rac1_wiiu_net_end() {
    if (!g_on) return;
    rac1_wiiu_net_flush(200);
    std::lock_guard<std::mutex> lock(g_table);
    g_on = false;
    for (Socket& s : g_sockets) s.fd.store(-1, std::memory_order_release);  // (from here on each call asks the console itself)
    g_stop.store(true, std::memory_order_release);
    OSSignalEvent(&g_new_socket);
    OSSignalEvent(&g_more_out);
    g_threads[0].join();
    g_threads[1].join();
}

extern "C" void rac1_wiiu_net_flush(int ms) {
    for (int k = 0; k < ms && g_out.waiting() != 0; ++k) OSSleepTicks(OSMillisecondsToTicks(1));
}

extern "C" void rac1_wiiu_net_counts(WiiuNetCounts* c) {
    c->in = g_n_in.load(std::memory_order_relaxed);
    c->out = g_n_out.load(std::memory_order_relaxed);
    c->direct = g_n_direct.load(std::memory_order_relaxed);
    c->most_in = g_most_in.load(std::memory_order_relaxed);
    c->lost = g_n_lost.load(std::memory_order_relaxed);
}
