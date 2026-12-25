// The real codec, admission guard, bounded transport, page journal and
// decision fence over small synthetic EE images. Run with NDEBUG too.
#include "game/net/membership.hpp"

#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <random>

using namespace rac1::mp::membership;
using namespace rac::net;
namespace {
int cycle;
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "cycle %d line %d: %s\n", cycle, __LINE__, #x); std::abort(); } } while (0)
std::mt19937 rng(0x5eed1234);
struct Image {
    Bytes bytes = Bytes(64 * kStatePage);
    StateSource source() {
        return {64, [this](uint32_t p) { return bytes.data() + kStatePage * p; }, {}, {}};
    }
};
enum Fault { None, ChangedRoster, Left, BadChunk, DuplicatePage, Truncated, Lost, BadDigest, LostLeader, Corrupt, Faults };
int commits = 0, aborts = 0;
uint64_t cursor = 0;

void attempt(uint64_t id, uint32_t rev, Image& host, Image& guest, Fault fault, bool join) {
    const auto tick = static_cast<uint32_t>(rng() % 80);
    Offer offer{id + 10, id, 100, 1, rev, 1};
    REQUIRE(!offer.accepts(id - 1, 90, 1, rev));
    REQUIRE(!offer.accepts(id, 101, 1, rev));
    REQUIRE(!offer.accepts(id, 90, 1, rev + 1));
    REQUIRE(!offer.accepts(id, 90, 2, rev));
    REQUIRE(offer.accepts(id, 90, 1, rev));
    const auto before = guest.bytes;
    auto src = host.source(), dst = guest.source();
    Bytes hashes;
    state_page_hashes(dst, hashes);
    auto diff = state_pages_differing(src, hashes.data() + 4, dst.pages);
    REQUIRE(!diff.empty());
    std::shuffle(diff.begin(), diff.end(), rng);
    Manifest m;
    m.tick = tick;
    m.binding = rev;
    m.level = offer.level;
    m.cursor = cursor;
    m.count = static_cast<uint32_t>(diff.size());
    m.hash = state_hash(src);
    m.card = {1, 2, 3};
    m.sound = {4};
    m.parts = {static_cast<uint8_t>(join)};
    const bool pack = rng() & 1;
    for (size_t i = 0; i < diff.size(); i += 13)
        m.pages.push_back(pack ? state_pages_block_packed(src, diff, i, 13) : state_pages_block(src, diff, i, 13));
    if (fault == DuplicatePage) {
        m.pages.push_back(state_pages_block(src, diff, 0, 1));
        ++m.count;
    }
    if (fault == Truncated) m.pages.back().pop_back();
    TransferWindow w;
    w.bytes = m.encode();
    const auto sum = digest(w.bytes);
    Barrier barrier;
    barrier.id = id;
    barrier.tick = tick;
    barrier.expected = {{1, sum}, {2, id}};
    barrier.ready(1, id - 1, tick, sum);
    barrier.ready(1, id, tick + 1, sum);
    barrier.ready(3, id, tick, sum);
    REQUIRE(barrier.expected.size() == 2);
    TransferBuffer buf;
    REQUIRE(!buf.append(TransferWindow::limit + 1, 0, w.bytes.data(), 1));
    REQUIRE(!w.acknowledge(w.bytes.size()));
    if (fault == Corrupt) w.bytes[rng() % w.bytes.size()] ^= 1;
    while (!buf.complete()) {
        const auto start = w.sent;
        if (!w.pump([&](size_t off, const uint8_t* data, size_t n) {
                return buf.append(w.bytes.size(), off + (fault == BadChunk), data, n);
            })) {
            barrier.cancel("chunk offset");
            break;
        }
        REQUIRE(w.sent > start && w.sent - w.acked <= TransferWindow::window);
        if (fault == Lost) break;
        REQUIRE(w.acknowledge(w.sent) && w.acknowledge(w.sent));
    }
    Manifest staged;
    StateJournal journal;
    bool installed = false;
    if (buf.complete() && fault != Lost) {
        if (digest(buf.bytes) != sum || !staged.decode(buf.bytes) ||
            !journal.stage(dst.pages, staged.pages, staged.count)) barrier.cancel("baseline rejected");
        else {
            REQUIRE(staged.tick == tick && staged.cursor == cursor && staged.binding == rev);
            REQUIRE(guest.bytes == before);
            journal.swap(dst);
            installed = true;
            REQUIRE(state_hash(dst) == staged.hash && guest.bytes == host.bytes);
            if (rng() & 1) barrier.ready(2, id, tick, id);
            barrier.ready(1, id, tick, sum ^ (fault == BadDigest));
            if (fault == Left) barrier.cancel("departure");
            if (fault == LostLeader) barrier.cancel("leader lost");
            barrier.ready(2, id, tick, id);
        }
    }
    if (fault == ChangedRoster) barrier.cancel("participant binding changed");
    const auto decision = barrier.decide(fault == Lost);
    REQUIRE(decision != Decision::pending);
    REQUIRE((decision == Decision::commit) == (fault == None));
    if (decision == Decision::abort) {
        REQUIRE(!barrier.reason.empty());
        if (installed) journal.swap(dst);
        REQUIRE(guest.bytes == before);
        ++aborts;
    } else {
        REQUIRE(installed && guest.bytes == host.bytes);
        ++commits;
    }
    barrier.ready(1, id, tick, sum);
    barrier.cancel("late");
    REQUIRE(barrier.decide(true) == decision);
}
}  // namespace

int main() {
    uint64_t id = 100;
    for (cycle = 0; cycle < 1000; ++cycle) {
        Image host, guest;
        for (auto& b : host.bytes) b = static_cast<uint8_t>(rng());
        const auto rev = static_cast<uint32_t>(cycle * 2 + 1);
        for (bool join : {true, false}) {
            if (!join) guest.bytes[rng() % guest.bytes.size()] ^= 1;
            const auto fault = static_cast<Fault>(rng() % Faults);
            attempt(++id, rev, host, guest, fault, join);
            if (fault != None) attempt(++id, rev, host, guest, None, join);
            // Snapshot includes precisely cursor. Deliver the remaining
            // actions out of order, with duplicates and one delayed gap.
            const uint64_t n = 1 + rng() % 24;
            std::vector<uint64_t> events(n);
            std::iota(events.begin(), events.end(), cursor + 1);
            std::shuffle(events.begin(), events.end(), rng);
            std::map<uint64_t, uint64_t> pending;
            uint64_t end = 0;
            REQUIRE(target(cursor, sequence(cursor + n), end) && end == cursor + n);
            for (auto seq : events) {
                pending.emplace(seq, seq);
                pending.emplace(seq, seq);
            }
            const auto delayed = events.back();
            pending.erase(delayed);
            REQUIRE(!actions_ready(pending, cursor, sequence(cursor + n), end));
            pending.emplace(delayed, delayed);
            REQUIRE(actions_ready(pending, cursor, sequence(cursor + n), end));
            while (cursor < end) {
                ++cursor;
                REQUIRE(pending.at(cursor) == cursor && pending.erase(cursor) == 1);
            }
            REQUIRE(pending.empty());
        }
    }
    for (int32_t level = 0; level < 19; ++level) REQUIRE(level_exists(level));
    for (int32_t level : {-1, 19, 20, 0x7fffffff, INT32_MIN}) REQUIRE(!level_exists(level));
    std::printf("1000 cycles, %d committed, %d reasoned aborts, %llu actions\n", commits, aborts,
                static_cast<unsigned long long>(cursor));
}
