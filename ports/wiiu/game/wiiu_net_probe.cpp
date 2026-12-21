// RAC1_WIIU_UDP_PROBE=<port>: testing the console's sockets before the game, through the engine's UdpTransport (rac/net):
// it opens <port> (IPv6 first, as the lobby does, then IPv4), answers every datagram with "echo:" + it for 20 s, and logs
// each step. A PC sends with: python3 -c "import socket;s=socket.socket(2,2);s.settimeout(2);s.sendto(b'hi',('<ip>',<port>));print(s.recvfrom(99))"
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include <coreinit/thread.h>
#include <coreinit/time.h>

#include <rac/net/transport.h>

namespace {
void probe(uint16_t port);
}

void wiiu_net_probe() {  // (on its own thread, 15 s after the start: the UDP log's listener is up by then)
    const char* e = std::getenv("RAC1_WIIU_UDP_PROBE");
    if (e == nullptr || std::atoi(e) <= 0) return;
    const auto port = static_cast<uint16_t>(std::atoi(e));
    std::thread([port] {
        OSSleepTicks(OSSecondsToTicks(15));
        probe(port);
    }).detach();
}

namespace {
void probe(uint16_t port) {
    std::string err;
    auto t = rac::net::UdpTransport::open(port, true, &err);
    std::printf("[probe] IPv6 open: %s (%s)\n", t ? "ok" : "refused", err.c_str());
    if (!t) {
        err.clear();
        t = rac::net::UdpTransport::open(port, false, &err);
        std::printf("[probe] IPv4 open: %s (%s)\n", t ? "ok" : "refused", err.c_str());
    }
    if (!t) return;
    // the sizes a UDP socket's buffers take (one past the console's limit is refused, not capped)
    if (const int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); s >= 0) {
        for (const int which : {SO_RCVBUF, SO_SNDBUF}) {
            int was = 0;
            socklen_t len = sizeof was;
            getsockopt(s, SOL_SOCKET, which, &was, &len);
            std::printf("[probe] %s: %d by default;", which == SO_RCVBUF ? "SO_RCVBUF" : "SO_SNDBUF", was);
            for (int size = 4 << 20; size >= 16 << 10; size /= 2)
                std::printf(" %dK %s", size >> 10, setsockopt(s, SOL_SOCKET, which, &size, sizeof size) == 0 ? "ok" : "no");
            std::printf("\n");
        }
        close(s);
    }
    std::printf("[probe] listening on port %u\n", static_cast<unsigned>(t->local_address().port));
    const OSTime end = OSGetTime() + OSSecondsToTicks(40);
    int got = 0, fails = 0;
    while (OSGetTime() < end) {
        uint8_t buf[512 + 8];
        rac::net::Address from;
        const int n = t->receive(from, buf, sizeof buf - 8);
        if (n < 0) {
            if (++fails == 1) std::printf("[probe] receive: -1, errno %d (%s)\n", errno, std::strerror(errno));
            OSSleepTicks(OSMillisecondsToTicks(5));
            continue;
        }
        if (n == 0) {
            OSSleepTicks(OSMillisecondsToTicks(5));
            continue;
        }
        ++got;
        std::printf("[probe] %d bytes from %s\n", n, from.to_string().c_str());
        if (n > 6 && std::memcmp(buf, "burst:", 6) == 0) {  // ("burst:<count>": that many 1200-byte datagrams back at once, as a state transfer sends)
            buf[n] = 0;
            const int count = std::atoi(reinterpret_cast<const char*>(buf) + 6);
            static uint8_t big[1200];
            int ok = 0;
            const OSTime t0 = OSGetTime();
            for (int i = 0; i < count; ++i) {
                std::memcpy(big, &i, 4);
                if (t->send(from, big, sizeof big)) ++ok;
            }
            std::printf("[probe] burst: %d of %d sent in %lld us\n", ok, count, static_cast<long long>(OSTicksToMicroseconds(OSGetTime() - t0)));
            std::fflush(stdout);
            continue;
        }
        uint8_t out[520];
        std::memcpy(out, "echo:", 5);
        std::memcpy(out + 5, buf, static_cast<size_t>(n));
        std::printf("[probe] echo sent: %s\n", t->send(from, out, static_cast<size_t>(n) + 5) ? "ok" : "failed");
    }
    std::printf("[probe] done: %d datagrams, %d failed reads\n", got, fails);
}
}  // namespace
