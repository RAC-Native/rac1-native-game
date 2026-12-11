// src/_devtools/dev_net_play.cpp - rac1 over the network (dev_net_play.h). Host code, no game function.
#include "dev_net_play.h"
#include "dev_multi_hero.h"

#include <runtime/iop/snd989_iop.h>

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <cstdio>
#include <ctime>
#include <vector>

#include <game/enhance/advanced.h>
#include <game/ovl/ovl.h>  // (g_host_pad_packet)
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/frame_stages.h>
#include <game/lib/libcdvd.h>
#include <game/lib/libmc.h>
#include <host/sim_state.h>
#include <rac/net/lockstep.h>
#include <runtime/kernel/ee_memory.h>

#include "dev_menu.h"
#include "dev_net_lobby.h"

namespace rac1::devtools {

namespace {

using namespace rac::net;

constexpr size_t kRecord = 15;  // online-n0.md: the 6-byte packet, a flags byte, four int16
constexpr size_t kPage = 4096;
constexpr uint32_t kGamePages = 8192;  // the game's 32 MB (what the desync hash covers, as RAC1_RAMHASH)
constexpr uint32_t kSprPages = 4;
constexpr uint32_t kPagesPerBlock = 4000;  // (16 MiB a block at most)
constexpr uint32_t kLevelWord = 0x0015ed84u;
constexpr int kMaxRetries = 120;  // (a guest on another level asked again at most this often, every half second)

enum : uint32_t {
    kMsgHashes = kFirstGameMessageType,  // guest -> host (a block): u32 level, u32 page count, u64 per page (RAM, then the scratchpad)
    kMsgPages,                           // host -> guest (a block): u32 n, n x (u32 page, 4096 bytes)
    kMsgDone,                            // host -> guest: u32 pages sent, u64 the state's hash after them, then the host's
                                         // sound table (snd989_iop_net_table; older guests read the first 12 bytes only)
    kMsgRefuse,                          // host -> guest: u32 the host's level (not the guest's)
    kMsgRetry,                           // host -> guest: u32 the host's level: not the guest's yet, ask again later
    kMsgClock,                           // host -> guest, before kMsgDone: u64 the console clock at tick 0 (Unix seconds;
                                         // docs/multi-hero.md 40). An older guest ignores it, an older host sends none
    kMsgCard,                            // host -> guest (a block), before kMsgDone: the host's memory card (mc_net_image;
                                         // docs/multi-hero.md 41), held in memory by the guest while playing
    kMsgParts,                           // host -> guest (a block), before kMsgDone, heroes only: the guests' player parts,
                                         // u8 count, then per part u8 player, u32 size, the part (docs/multi-hero-n.md 10).
                                         // Every machine starts each extra player from the same part. An older guest ignores it
};

constexpr int kMaxHeroes = 4;  // (the heroes' players: the host's and up to three guests', docs/multi-hero-n.md)

enum class Phase { kOff, kHostWait, kGuestSend, kGuestWait, kGuestApply, kPlaying, kFailed, kEnded };

uint64_t now_us() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

uint32_t ram_pages() { return ee_ram_size() / kPage; }
uint8_t* page_ptr(uint32_t p) {  // RAM pages, then the scratchpad's four
    const uint32_t n = ram_pages();
    return p < n ? ee_get_ram_base() + static_cast<size_t>(p) * kPage : ee_get_scratchpad_base() + static_cast<size_t>(p - n) * kPage;
}

uint64_t hash_page(const uint8_t* p) {  // (the rollback probe's, RAC1_RAMHASH's)
    uint64_t a = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < kPage; i += 8) {
        uint64_t w;
        std::memcpy(&w, p + i, 8);
        a = (a ^ w) * 0x100000001b3ull;
        a ^= a >> 29;
    }
    return a;
}

// the game's 32 MB and the scratchpad, after the modules' flush: the desync check's hash
uint64_t state_hash() {
    sim_state::flush();
    uint64_t h = 1469598103934665603ull;
    for (uint32_t p = 0; p < kGamePages; ++p) h = (h ^ hash_page(ee_get_ram_base() + static_cast<size_t>(p) * kPage)) * 1099511628211ull;
    for (uint32_t p = 0; p < kSprPages; ++p) h = (h ^ hash_page(ee_get_scratchpad_base() + static_cast<size_t>(p) * kPage)) * 1099511628211ull;
    return h;
}

int16_t quantise(float rad) { return static_cast<int16_t>(std::clamp(std::lround(rad * 4096.0f), -32768L, 32767L)); }
float unquantise(int16_t q) { return static_cast<float>(q) / 4096.0f; }

void put16(uint8_t* p, int16_t v) {
    const uint16_t u = static_cast<uint16_t>(v);
    p[0] = static_cast<uint8_t>(u);
    p[1] = static_cast<uint8_t>(u >> 8);
}
int16_t get16(const uint8_t* p) { return static_cast<int16_t>(static_cast<uint16_t>(p[0] | (p[1] << 8))); }

// this machine's record: the packet as the game would read it now, the PC actions and the mouse
void make_record(uint8_t* r, bool heroes) {
    std::memset(r, 0, kRecord);
    r[0] = static_cast<uint8_t>(~g_host_pad_packet[0]);  // (pressed bits: an idle pad is zero)
    r[1] = static_cast<uint8_t>(~g_host_pad_packet[1]);
    for (int i = 0; i < 4; ++i) r[2 + i] = static_cast<uint8_t>(g_host_pad_packet[2 + i] ^ 0x7f);  // (the centre is zero)
    const AdvancedHostInput in = advanced_host_input_now();
    r[6] = static_cast<uint8_t>((in.next_item ? 1 : 0) | (in.prev_item ? 2 : 0));
    // (heroes: the presence bit. A machine that left gets the host's zeros from the tick it chose: its hero leaves at
    // that tick on every machine, docs/multi-hero-n.md 11. Other drivers read bits 0 and 1 only)
    if (heroes) r[6] |= 0x80;
    put16(r + 7, quantise(in.look_x));
    put16(r + 9, quantise(in.look_y));
    put16(r + 11, quantise(in.aim_x));
    put16(r + 13, quantise(in.aim_y));
}

// a local player's record from its packet (heroes): its buttons and sticks, the presence bit; no PC actions, look or aim
void make_record_of_packet(uint8_t* r, const uint8_t pk[6]) {
    std::memset(r, 0, kRecord);
    r[0] = static_cast<uint8_t>(~pk[0]);
    r[1] = static_cast<uint8_t>(~pk[1]);
    for (int i = 0; i < 4; ++i) r[2 + i] = static_cast<uint8_t>(pk[2 + i] ^ 0x7f);
    r[6] = 0x80;
}

// the record the game plays: slot 0's, or every slot's together (co-pilot); with heroes slot 0's for player 1 and slot
// s's for player s + 1, up to player 4 (its buttons and sticks: the PC actions, look and aim, are player 1's only for now)
void apply_records(const std::vector<uint8_t>& all, size_t slots, NetDriver driver) {
    uint8_t r[kRecord] = {};
    const size_t n = driver == NetDriver::kCopilot ? slots : std::min<size_t>(slots, 1);
    if (driver == NetDriver::kHeroes) {
        for (int player = 2; player <= std::max<int>(2, std::min<int>(static_cast<int>(slots), kMaxHeroes)); ++player) {
            uint8_t pk[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
            if (static_cast<size_t>(player) <= slots) {
                const uint8_t* x = all.data() + static_cast<size_t>(player - 1) * kRecord;
                pk[0] = static_cast<uint8_t>(~x[0]);
                pk[1] = static_cast<uint8_t>(~x[1]);
                for (int i = 0; i < 4; ++i) pk[2 + i] = static_cast<uint8_t>(x[2 + i] ^ 0x7f);
                dev_multi_hero_net_present(player, (x[6] & 0x80) != 0);
            }
            dev_multi_hero_net_packet(player, pk);
        }
    }
    int32_t look[4] = {};
    for (size_t s = 0; s < n; ++s) {
        const uint8_t* x = all.data() + s * kRecord;
        r[0] |= x[0];
        r[1] |= x[1];
        r[6] |= x[6];
        for (int i = 0; i < 4; ++i) {  // each stick axis: the one pushed furthest (a record's stick is its signed distance from 0x7f)
            if (std::abs(static_cast<int8_t>(x[2 + i])) > std::abs(static_cast<int8_t>(r[2 + i]))) r[2 + i] = x[2 + i];
            look[i] += get16(x + 7 + 2 * i);
        }
    }
    g_host_pad_packet[0] = static_cast<uint8_t>(~r[0]);
    g_host_pad_packet[1] = static_cast<uint8_t>(~r[1]);
    for (int i = 0; i < 4; ++i) g_host_pad_packet[2 + i] = static_cast<uint8_t>(r[2 + i] ^ 0x7f);
    AdvancedHostInput in;
    in.next_item = (r[6] & 1) != 0;
    in.prev_item = (r[6] & 2) != 0;
    auto clamp16 = [](int32_t v) { return static_cast<int16_t>(std::clamp<int32_t>(v, -32768, 32767)); };
    in.look_x = unquantise(clamp16(look[0]));
    in.look_y = unquantise(clamp16(look[1]));
    in.aim_x = unquantise(clamp16(look[2]));
    in.aim_y = unquantise(clamp16(look[3]));
    advanced_host_input(in);
}

struct Play {
    std::mutex mutex;
    Phase phase = Phase::kOff;
    Session* session = nullptr;
    std::unique_ptr<Lockstep> lockstep;
    NetDriver driver = NetDriver::kHost;
    std::string message;
    // the host: the guests' page hashes, by member
    std::map<uint8_t, std::vector<uint8_t>> requests;
    size_t guests = 0;
    // the guest: the pages received, applied at a frame boundary
    std::deque<std::vector<uint8_t>> blocks;
    uint32_t expect_pages = 0;
    uint64_t expect_hash = 0;
    std::vector<uint8_t> sound_table;  // the host's sound table (kMsgDone's tail: snd989_iop_net_reset)
    bool waited_quiet = false;         // the host played on, waiting for a quiet frame to send the state
    unsigned long long game_frame = 0;  // this machine's game frame now (dev_net_game_frame's)
    unsigned long long send_after = 0;  // the guest: no hashes sent before this game frame (after a retry)
    std::map<uint32_t, int> retries;    // the host: each guest's asks to try again
    uint64_t pages_moved = 0;
    // play
    int64_t last_tick = -1;        // the last tick played
    int64_t hashed_tick = -1;      // its checksum reported
    uint64_t stalls = 0, frames = 0, desyncs = 0;
    std::string last_desync;
    uint64_t last_pump_us = 0;     // the game's last pump (pump_locked)
    uint64_t kept_alive = 0;       // the keepalive thread's pumps since (keepalive_loop)
    // the console clock (cd_read_clock: the save's date, read at a level change) the same on every machine while playing:
    // the host's clock at tick 0, plus the ticks / 60 (docs/multi-hero.md 40); 0 none (an older host). The fixed clock
    // this machine had before (a headless run's, RAC1_CLOCK), put back at the end
    uint64_t clock_base = 0;
    std::vector<uint8_t> card;   // the guest: the host's card, mounted at the apply (kMsgCard)
    bool card_mounted = false;
    std::time_t clock_before = 0;
    bool clock_taken = false;
};
Play g;

void reset_locked() {
    g.phase = Phase::kOff;
    g.session = nullptr;
    g.lockstep.reset();
    g.message.clear();
    g.requests.clear();
    g.guests = 0;
    g.blocks.clear();
    g.expect_pages = 0;
    g.expect_hash = 0;
    g.sound_table.clear();
    g.waited_quiet = false;
    g.send_after = 0;
    g.retries.clear();
    g.pages_moved = 0;
    g.last_tick = g.hashed_tick = -1;
    g.stalls = g.frames = g.desyncs = 0;
    g.last_desync.clear();
    g.last_pump_us = 0;
    g.kept_alive = 0;
    if (g.clock_taken) g_host_clock_fixed = g.clock_before, g_host_clock_utc = false;
    g.clock_taken = false;
    g.clock_base = 0;
    g_level_load_clear_spawn_pvars = false;
    g.card.clear();
    if (g.card_mounted) mc_net_unmount();  // (the guest's own card back)
    g.card_mounted = false;
}

void fail(const std::string& why) {
    g.phase = Phase::kFailed;
    g.message = why;
}

const char* phase_name(Phase p);

void on_event(const SessionEvent& e) {
    switch (e.kind) {
        case SessionEvent::Kind::kMessage:
            if (e.type == kMsgHashes && g.session->is_host()) {
                g.requests[e.member] = e.data;
                std::printf("[net] game frame %llu: member %u's state hashes received (%zu bytes)\n", g.game_frame,
                            static_cast<unsigned>(e.member), e.data.size());
                std::fflush(stdout);
            } else if (e.type == kMsgPages && !g.session->is_host()) {
                g.blocks.push_back(e.data);
            } else if (e.type == kMsgDone && !g.session->is_host() && e.data.size() >= 12) {
                std::memcpy(&g.expect_pages, e.data.data(), 4);
                std::memcpy(&g.expect_hash, e.data.data() + 4, 8);
                g.sound_table.assign(e.data.begin() + 12, e.data.end());
                g.phase = Phase::kGuestApply;
            } else if (e.type == kMsgCard && !g.session->is_host()) {
                g.card = e.data;
            } else if (e.type == kMsgParts && !g.session->is_host() && !e.data.empty()) {
                // (the guests' parts: each extra player starts from the same bytes on every machine)
                size_t at = 1;
                for (uint8_t k = 0; k < e.data[0] && at + 5 <= e.data.size(); ++k) {
                    const int player = e.data[at];
                    uint32_t size = 0;
                    std::memcpy(&size, e.data.data() + at + 1, 4);
                    at += 5;
                    if (at + size > e.data.size()) break;
                    dev_multi_hero_set_part(player, std::vector<uint8_t>(e.data.begin() + static_cast<std::ptrdiff_t>(at),
                                                                         e.data.begin() + static_cast<std::ptrdiff_t>(at + size)));
                    at += size;
                }
            } else if (e.type == kMsgClock && !g.session->is_host() && e.data.size() >= 8) {
                std::memcpy(&g.clock_base, e.data.data(), 8);
            } else if (e.type == kMsgRetry && !g.session->is_host() && e.data.size() >= 4) {
                uint32_t level = 0;
                std::memcpy(&level, e.data.data(), 4);
                g.message = "the host is on level " + std::to_string(level) + ": asking again once this machine is there";
                g.phase = Phase::kGuestSend;
                g.send_after = g.game_frame + 30;  // (half a second of play alone before the next ask)
            } else if (e.type == kMsgRefuse && !g.session->is_host() && e.data.size() >= 4) {
                uint32_t level = 0;
                std::memcpy(&level, e.data.data(), 4);
                fail("the host is on level " + std::to_string(level) + ": go there first (Levels tab), then start again");
            }
            break;
        case SessionEvent::Kind::kMemberLeft:
            g.message = "member " + std::to_string(e.member) + " left (its players now idle)";
            std::printf("[net] game frame %llu: member %u left (%s%s%s)\n", g.game_frame, static_cast<unsigned>(e.member),
                        reason_name(e.reason), e.detail.empty() ? "" : ": ", e.detail.c_str());
            std::fflush(stdout);
            if (g.session->is_host() && g.phase == Phase::kHostWait && g.guests > 0) --g.guests;
            break;
        case SessionEvent::Kind::kEnded:
            g.message = (g.phase == Phase::kGuestSend || g.phase == Phase::kGuestWait) && e.reason == Reason::kKicked
                            ? std::string("the host removed this machine at the start: every machine must be on the host's level")
                            : std::string("the session ended: ") + reason_name(e.reason) + "; the game goes on offline";
            std::printf("[net] game frame %llu: the session ended for this machine (%s%s%s) in phase '%s'\n", g.game_frame,
                        reason_name(e.reason), e.detail.empty() ? "" : ": ", e.detail.c_str(), phase_name(g.phase));
            std::fflush(stdout);
            g.phase = Phase::kEnded;
            break;
        default: break;
    }
}

void pump_locked() {
    if (!g.lockstep || g.phase == Phase::kOff || g.phase == Phase::kEnded) return;
    // (diagnostics for the windowed join that timed out, docs/multi-hero.md 24: a machine that does not pump the network
    // for 5 s is dropped by its peers; a gap over 1 s is logged with the phase it fell in)
    const uint64_t t = now_us();
    if (g.last_pump_us != 0 && t - g.last_pump_us > 1'000'000) {
        std::printf("[net] game frame %llu: the game did not pump the network for %llu ms (phase '%s'; the keepalive thread "
                    "pumped %llu times meanwhile)\n", g.game_frame, static_cast<unsigned long long>((t - g.last_pump_us) / 1000),
                    phase_name(g.phase), static_cast<unsigned long long>(g.kept_alive));
        std::fflush(stdout);
    }
    g.last_pump_us = t;
    g.kept_alive = 0;
    g.lockstep->update(t);
    SessionEvent e;
    while (g.lockstep->poll(e)) on_event(e);
    uint32_t tick = 0;
    uint8_t member = 0;
    while (g.lockstep->poll_desync(tick, member)) {
        ++g.desyncs;
        g.last_desync = "tick " + std::to_string(tick) + ", member " + std::to_string(member);
        std::printf("[net] out of sync: %s\n", g.last_desync.c_str());
        if (g.driver == NetDriver::kHeroes) dev_multi_hero_log_parts("out of sync", tick);
        std::fflush(stdout);
    }
}

// the guest, at a frame boundary: its pages' hashes to the host
// this machine's player with heroes: its first slot + 1 (the host's slot 0: player 1)
int my_player() {
    const std::vector<uint8_t>& mine = g.lockstep->local_slots();
    return mine.empty() ? 1 : mine[0] + 1;
}
// a member's player (its first local player's slot + 1), 0 when it has none
int member_player(uint32_t member) {
    for (const SessionPlayer& p : g.session->roster().players)
        if (p.member == member && p.local_index == 0) return p.slot + 1;
    return 0;
}

void guest_send_hashes() {
    sim_state::flush();
    const uint32_t n = ram_pages() + kSprPages;
    std::vector<uint8_t> body(8 + static_cast<size_t>(n) * 8);
    const uint32_t level = ee_read<uint32_t>(kLevelWord);
    std::memcpy(body.data(), &level, 4);
    std::memcpy(body.data() + 4, &n, 4);
    for (uint32_t p = 0; p < n; ++p) {
        const uint64_t h = hash_page(page_ptr(p));
        std::memcpy(body.data() + 8 + static_cast<size_t>(p) * 8, &h, 8);
    }
    if (g.driver == NetDriver::kHeroes) {
        // (M3: the guest brings its own player part, its game's weapons, ammo, bolts and health, after the hashes; the
        // host and the guest both give it to player 2, who is placed after the transfer: docs/multi-hero.md 14)
        const std::vector<uint8_t> part = dev_multi_hero_own_part();
        dev_multi_hero_set_part(my_player(), part);
        body.insert(body.end(), part.begin(), part.end());
    }
    if (!g.session->send_block(kHostMember, kMsgHashes, body.data(), body.size())) fail("could not send the state's hashes");
    else {
        g.phase = Phase::kGuestWait;
        std::printf("[net] game frame %llu: the state's hashes sent to the host (%zu bytes)\n", g.game_frame, body.size());
        std::fflush(stdout);
    }
}

// a frame the state may go over at (the sound driver's reset then stops nothing the game waits for): in play (game mode
// 0), the dialog stream idle (gemlik_qwark.cpp's test: 0x151720 0, 0x1516ec -1; its state 0x15172a not playing)
// testing: RAC1_NET_DUMP_TICKS=<tick>[,<tick>...]:<prefix> writes EE RAM and the scratchpad as they are after each of
// those ticks to <prefix><tick>.bin (the same moment on every machine, whatever its game frame numbers: compare a host's
// file with a guest's with cmp -l)
void dump_at_tick(uint32_t tick) {
    static bool read = false;
    static std::vector<uint32_t> ticks;
    static std::string prefix;
    if (!read) {
        read = true;
        if (const char* e = std::getenv("RAC1_NET_DUMP_TICKS"); e != nullptr && std::strchr(e, ':') != nullptr) {
            const std::string v = e;
            const size_t c = v.find(':');
            prefix = v.substr(c + 1);
            for (size_t at = 0; at < c;) {
                ticks.push_back(static_cast<uint32_t>(std::strtoul(v.c_str() + at, nullptr, 10)));
                const size_t comma = v.find(',', at);
                if (comma == std::string::npos || comma > c) break;
                at = comma + 1;
            }
        }
    }
    if (std::find(ticks.begin(), ticks.end(), tick) == ticks.end()) return;
    sim_state::flush();
    const std::string path = prefix + std::to_string(tick) + ".bin";
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(ee_get_ram_base(), 1, ee_ram_size(), f);
        std::fwrite(ee_get_scratchpad_base(), 1, static_cast<size_t>(kSprPages) * kPage, f);
        std::fclose(f);
        std::printf("[net] after tick %u (game frame %llu): EE memory written to %s\n", tick, g.game_frame, path.c_str());
    }
}

// testing: RAC1_NET_WATCH=<addr>:<size> prints the hash of those EE bytes after each tick they changed in (and every 600
// ticks), with the game mode and the moby layout, the same moment on every machine: the tick a range first parts shows
// in the two logs side by side (no dumps; at most 400 lines)
void watch_at_tick(uint32_t tick) {
    static bool read = false;
    static uint32_t at = 0, size = 0, lines = 0;
    static uint64_t last = 0;
    if (!read) {
        read = true;
        if (const char* e = std::getenv("RAC1_NET_WATCH"); e != nullptr && std::strchr(e, ':') != nullptr) {
            at = static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) & 0x01ffffffu;
            size = static_cast<uint32_t>(std::strtoul(std::strchr(e, ':') + 1, nullptr, 0));
            if (at + size > ee_ram_size()) size = 0;
        }
    }
    if (size == 0 || lines >= 400) return;
    sim_state::flush();
    const uint8_t* b = ee_get_ram_base() + at;
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i = 0; i < size; ++i) h = (h ^ b[i]) * 1099511628211ull;
    if (h == last && tick % 600 != 0) return;
    last = h;
    ++lines;
    const auto rd = [](uint32_t a) { return ee_read<uint32_t>(ovl_xlate_data(a)); };
    std::printf("[net] watch %06x+%x tick %u (game frame %llu): hash %016llx, mode %d, mobys %06x..%06x spawned %06x, pvars %06x\n",
                at, size, tick, g.game_frame, static_cast<unsigned long long>(h), static_cast<int32_t>(rd(0x0015f5c4u)),
                rd(0x0015ffd8u), rd(0x0015ffe0u), rd(0x0015ffdcu), rd(0x0015ffe8u));
}

// testing: RAC1_NET_PARTS=<from>-<to> logs the two heroes' sim hash by part (dev_multi_hero_log_parts) at each checksum
// tick in that window, at the tick itself on every machine (the "out of sync" parts line comes when the other's hash
// arrives, a different tick on each machine): the part that differs, side by side, including the parts no RAM dump
// shows (player 2's context, kept outside EE memory while player 1 runs)
bool parts_due(uint32_t tick) {
    static bool read = false;
    static uint32_t from = 1, to = 0;
    if (!read) {
        read = true;
        if (const char* e = std::getenv("RAC1_NET_PARTS"); e != nullptr && std::strchr(e, '-') != nullptr) {
            from = static_cast<uint32_t>(std::strtoul(e, nullptr, 10));
            to = static_cast<uint32_t>(std::strtoul(std::strchr(e, '-') + 1, nullptr, 10));
        }
    }
    return tick >= from && tick <= to;
}

bool transfer_quiet() {
    return ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) == 0 && ee_read<int32_t>(0x00151720u) == 0 && ee_read<int32_t>(0x001516ecu) == -1;
}

// every machine, at the frame boundary the game starts together (the transfer done): tick 0 is the next frame here.
// Two heroes turn player 2 on now, not at the start: the host may play on alone before the transfer (waiting for its
// guests or a quiet frame), and player 2's context is not in the transferred state, so both machines place it at the
// same tick from the same memory
void enter_playing() {
    g.phase = Phase::kPlaying;
    // (a level load while playing clears the spawned mobys' pvars: what was there before differs between machines that
    // drew different views, docs/multi-hero.md 48)
    g_level_load_clear_spawn_pvars = true;
    std::printf("[net] tick 0 is this machine's game frame %llu\n", g.game_frame + 1);
    std::fflush(stdout);
    if (g.driver == NetDriver::kHeroes) {
        dev_multi_hero_net(my_player(), std::min<int>(static_cast<int>(g.lockstep->slot_count()), kMaxHeroes));
        std::vector<int> mine;  // (this machine's local players, N6: two or more in split screen)
        for (uint8_t slot : g.lockstep->local_slots())
            if (slot + 1 <= kMaxHeroes) mine.push_back(slot + 1);
        dev_multi_hero_net_split(mine);
    }
}

// the host, at a frame boundary, once every guest asked: the pages each lacks
void host_serve() {
    sim_state::flush();
    const uint32_t level = ee_read<uint32_t>(kLevelWord);
    const uint32_t n = ram_pages() + kSprPages;
    const uint64_t hash = state_hash();
    // (the game's IOP's banks: every machine's IOP reset to the same state at this frame, after the transfer below; the
    // IOP's history is not in EE memory, and a guest that came here by another path would read other answers from it)
    const std::vector<uint8_t> sound = snd989_iop_net_table();
    // (the console clock at tick 0: this machine's, or its fixed one in a headless run)
    g.clock_base = static_cast<uint64_t>(g_host_clock_fixed != 0 ? g_host_clock_fixed : std::time(nullptr));
    // (the memory card: its contents answer the game's card calls, whose results are the simulation's)
    const std::vector<uint8_t> card = mc_net_image();
    // (heroes: each guest's player part, from its request's tail, given to its player here and sent to every guest, so that
    // every machine starts each extra player from the same bytes: docs/multi-hero-n.md 10)
    std::vector<uint8_t> parts(1, 0);
    if (g.driver == NetDriver::kHeroes) {
        const size_t hashes_end = 8 + static_cast<size_t>(n) * 8;
        for (const auto& [member, req] : g.requests) {
            const int player = member_player(member);
            if (req.size() <= hashes_end || player < 2 || player > kMaxHeroes) continue;
            const std::vector<uint8_t> part(req.begin() + static_cast<std::ptrdiff_t>(hashes_end), req.end());
            dev_multi_hero_set_part(player, part);
            const uint32_t size = static_cast<uint32_t>(part.size());
            parts.push_back(static_cast<uint8_t>(player));
            parts.insert(parts.end(), reinterpret_cast<const uint8_t*>(&size), reinterpret_cast<const uint8_t*>(&size) + 4);
            parts.insert(parts.end(), part.begin(), part.end());
            ++parts[0];
        }
    }
    std::vector<uint32_t> retry;  // (the guests asked to ask again: their requests dropped, the host waits for them)
    for (const auto& [member, req] : g.requests) {
        uint32_t their_level = 0, their_n = 0;
        if (req.size() >= 8) {
            std::memcpy(&their_level, req.data(), 4);
            std::memcpy(&their_n, req.data() + 4, 4);
        }
        // (not the same level, or the transfer could not be sent: that guest is removed, and told why when it can be: the
        // kick closes the connection at once, so the refusal may not arrive; its tab then says it was removed)
        auto refuse = [&, m = member, tl = their_level] {
            uint8_t body[4];
            std::memcpy(body, &level, 4);
            g.session->send(m, Channel::kReliable, kMsgRefuse, body, sizeof body);
            g.session->kick(m);
            g.message = "member " + std::to_string(m) + " removed: on level " + std::to_string(tl) + ", this game on " +
                        std::to_string(level) + " (or its transfer failed)";
            if (g.guests > 0) --g.guests;
        };
        const size_t hashes_end = 8 + static_cast<size_t>(n) * 8;
        const bool tail_ok = g.driver == NetDriver::kHeroes ? req.size() >= hashes_end : req.size() == hashes_end;
        if (their_level != level && g.retries[member] < kMaxRetries) {
            // (another level: the guest may still be on its way here, a load or a GOTO behind; it asks again later,
            // playing on alone, up to kMaxRetries times (about a minute) before it is refused)
            ++g.retries[member];
            uint8_t body[4];
            std::memcpy(body, &level, 4);
            g.session->send(member, Channel::kReliable, kMsgRetry, body, sizeof body);
            retry.push_back(member);
            continue;
        }
        if (their_level != level || their_n != n || !tail_ok) {
            refuse();
            continue;
        }
        std::vector<uint32_t> differ;
        for (uint32_t p = 0; p < n; ++p) {
            uint64_t h;
            std::memcpy(&h, req.data() + 8 + static_cast<size_t>(p) * 8, 8);
            if (h != hash_page(page_ptr(p))) differ.push_back(p);
        }
        bool ok = true;
        for (size_t at = 0; at < differ.size() && ok; at += kPagesPerBlock) {
            const uint32_t k = static_cast<uint32_t>(std::min<size_t>(kPagesPerBlock, differ.size() - at));
            std::vector<uint8_t> body(4 + static_cast<size_t>(k) * (4 + kPage));
            std::memcpy(body.data(), &k, 4);
            uint8_t* w = body.data() + 4;
            for (uint32_t i = 0; i < k; ++i, w += 4 + kPage) {
                std::memcpy(w, &differ[at + i], 4);
                std::memcpy(w + 4, page_ptr(differ[at + i]), kPage);
            }
            ok = g.session->send_block(member, kMsgPages, body.data(), body.size());
        }
        if (!ok) {
            refuse();
            continue;
        }
        if (!g.session->send_block(member, kMsgCard, card.data(), card.size()) ||
            (g.driver == NetDriver::kHeroes && !g.session->send_block(member, kMsgParts, parts.data(), parts.size()))) {
            refuse();
            continue;
        }
        {
            uint8_t clock[8];
            std::memcpy(clock, &g.clock_base, 8);
            g.session->send(member, Channel::kReliable, kMsgClock, clock, sizeof clock);
        }
        std::vector<uint8_t> done(12);
        const uint32_t sent = static_cast<uint32_t>(differ.size());
        std::memcpy(done.data(), &sent, 4);
        std::memcpy(done.data() + 4, &hash, 8);
        done.insert(done.end(), sound.begin(), sound.end());
        g.session->send(member, Channel::kReliable, kMsgDone, done.data(), done.size());
        g.pages_moved += sent;
    }
    if (!retry.empty()) {  // (not now: every guest's state goes over at the same frame; the others' requests kept)
        for (uint32_t m : retry) g.requests.erase(m);
        return;
    }
    const bool served = g.guests > 0;  // (each guest refused lowered the count: none left, nothing went over)
    g.requests.clear();
    if (served) {  // (no guest: this machine's sound stays as it is)
        if (const std::string why = snd989_iop_net_reset(sound); !why.empty()) return fail("the sound's reset: " + why);
    }
    enter_playing();
}

// the guest, at a frame boundary: the host's pages written, the modules' state taken from them, checked
void guest_apply() {
    uint32_t applied = 0;
    const uint32_t n = ram_pages() + kSprPages;
    for (const std::vector<uint8_t>& b : g.blocks) {
        if (b.size() < 4) continue;
        uint32_t k = 0;
        std::memcpy(&k, b.data(), 4);
        const uint8_t* r = b.data() + 4;
        for (uint32_t i = 0; i < k && r + 4 + kPage <= b.data() + b.size(); ++i, r += 4 + kPage) {
            uint32_t p = 0;
            std::memcpy(&p, r, 4);
            if (p < n) std::memcpy(page_ptr(p), r + 4, kPage);
            ++applied;
        }
    }
    g.blocks.clear();
    sim_state::import();
    g.pages_moved = applied;
    if (applied != g.expect_pages) return fail("the state transfer is incomplete");
    if (state_hash() != g.expect_hash) return fail("the state after the transfer is not the host's (a module's state missing?)");
    if (!g.card.empty()) {  // (an older host sends none: this machine's card stays, and may answer otherwise)
        if (!mc_net_mount(g.card)) return fail("the host's memory card could not be read");
        g.card_mounted = true;
        std::printf("[net] the host's memory card held here while playing (%zu bytes)\n", g.card.size());
        g.card.clear();
    }
    if (!g.sound_table.empty()) {  // (an older host sends none: the IOPs then stay as they were)
        if (const std::string why = snd989_iop_net_reset(g.sound_table); !why.empty()) return fail("the sound's reset: " + why);
    }
    enter_playing();
}

const char* phase_name(Phase p);

// a `[net]` line when the phase changes (the scripted runs' log, dev_net_lobby.h RAC1_NET_AUTO)
Phase g_logged = Phase::kOff;
void log_phase(unsigned long long game_frame) {
    if (g.phase == g_logged) return;
    g_logged = g.phase;
    std::printf("[net] game frame %llu: %s%s%s (pages moved %llu)\n", game_frame, phase_name(g.phase), g.message.empty() ? "" : ": ",
                g.message.c_str(), static_cast<unsigned long long>(g.pages_moved));
    std::fflush(stdout);
}

const char* phase_name(Phase p) {
    switch (p) {
        case Phase::kOff: return "off";
        case Phase::kHostWait: return "waiting for the guests' state";
        case Phase::kGuestSend: return "sending the state's hashes";
        case Phase::kGuestWait: return "receiving the host's state";
        case Phase::kGuestApply: return "applying the host's state";
        case Phase::kPlaying: return "playing";
        case Phase::kFailed: return "failed";
        case Phase::kEnded: return "ended";
    }
    return "?";
}

}  // namespace

// The keepalive thread (docs/multi-hero.md 29): a window whose present blocks (an occluded window on some compositors),
// a long first-time stall (shaders), or a frame held by the game leaves the network unpumped; after 5 s the peers drop
// each other ("timeout"). While the game has not pumped for 100 ms, this thread updates the Lockstep (the session's
// sends, acks and keepalives; its game events stay queued for the game's own pump), under the same lock.
std::thread g_keepalive;
std::atomic<bool> g_keepalive_stop{false};
// (docs/multi-hero.md 30: the windowed join that timed out with nothing logged on the host. The keepalive thread also
// reports, on stderr and without waiting for the game: the network lock held by the game for over a second; the game not
// pumping for over a second; and, once a second while a join is under way, each peer's link (round trip, reliable
// messages pending and resent, packets sent / received / lost, how long since it was heard))
void join_link_report(uint64_t t) {
    Endpoint& ep = g.session->endpoint();
    for (PeerId id : ep.peers()) {
        const PeerStats* st = ep.stats(id);
        if (st == nullptr) continue;
        std::fprintf(stderr, "[net] game frame %llu, phase '%s': peer %u: rtt %llu us, reliable pending %zu, resent %llu, "
                             "packets sent %llu received %llu acked %llu lost %llu duplicate %llu, unknown messages %llu\n",
                     g.game_frame, phase_name(g.phase), static_cast<unsigned>(id), static_cast<unsigned long long>(st->rtt_us),
                     st->reliable_pending, static_cast<unsigned long long>(st->messages_resent),
                     static_cast<unsigned long long>(st->packets_sent), static_cast<unsigned long long>(st->packets_received),
                     static_cast<unsigned long long>(st->packets_acked), static_cast<unsigned long long>(st->packets_lost),
                     static_cast<unsigned long long>(st->packets_duplicate), static_cast<unsigned long long>(st->messages_unknown));
    }
    (void)t;
}
void keepalive_loop() {
    uint64_t lock_wait_from = 0, lock_logged = 0, pump_logged = 0, link_logged = 0;
    while (!g_keepalive_stop.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::unique_lock<std::mutex> lock(g.mutex, std::try_to_lock);
        uint64_t t = now_us();
        if (!lock.owns_lock()) {
            if (lock_wait_from == 0) lock_wait_from = t;
            if (t - lock_wait_from > 1'000'000 && t - lock_logged > 1'000'000) {
                std::fprintf(stderr, "[net] the network lock has been held by the game for %llu ms (game frame %llu)\n",
                             static_cast<unsigned long long>((t - lock_wait_from) / 1000), g.game_frame);
                lock_logged = t;
            }
            continue;
        }
        lock_wait_from = 0;
        if (!g.lockstep || g.phase == Phase::kOff || g.phase == Phase::kEnded || g.phase == Phase::kFailed) continue;
        const bool joining = g.phase != Phase::kPlaying;
        if (joining && g.session != nullptr && t - link_logged > 1'000'000) {
            join_link_report(t);
            link_logged = t;
        }
        if (g.last_pump_us == 0 || t - g.last_pump_us < 100'000) continue;
        g.lockstep->update(t);
        ++g.kept_alive;
        t = now_us();
        if (t - g.last_pump_us > 1'000'000 && t - pump_logged > 1'000'000) {
            std::fprintf(stderr, "[net] the game has not pumped the network for %llu ms (game frame %llu, phase '%s'; kept "
                                 "alive %llu times)\n", static_cast<unsigned long long>((t - g.last_pump_us) / 1000),
                         g.game_frame, phase_name(g.phase), static_cast<unsigned long long>(g.kept_alive));
            pump_logged = t;
        }
    }
}
void keepalive_start() {
    if (g_keepalive.joinable()) return;
    g_keepalive_stop.store(false);
    g_keepalive = std::thread(keepalive_loop);
    std::atexit([] {
        g_keepalive_stop.store(true);
        if (g_keepalive.joinable()) g_keepalive.join();
        // (whether a machine left the session by ending its run: the scripted runs' host may exit before a slow guest joins)
        std::unique_lock<std::mutex> lock(g.mutex, std::try_to_lock);
        std::fprintf(stderr, "[net] the process exits at game frame %llu in phase '%s'%s\n", g.game_frame, phase_name(g.phase),
                     lock.owns_lock() ? "" : " (the network lock held)");
    });
}

void net_play_start(Session& session, NetDriver driver) {
    keepalive_start();
    std::lock_guard<std::mutex> lock(g.mutex);
    reset_locked();
    g.session = &session;
    g.driver = driver;
    LockstepConfig c;
    c.input_size = kRecord;
    c.delay = 3;
    c.checksum_interval = 60;
    g.lockstep = std::make_unique<Lockstep>(session, c);
    if (!g.lockstep->valid()) return fail("lockstep: " + g.lockstep->error());
    size_t guests = 0;
    for (const SessionPlayer& p : session.roster().players)
        if (p.member != kHostMember && p.local_index == 0) ++guests;
    g.guests = guests;
    g.phase = session.is_host() ? Phase::kHostWait : Phase::kGuestSend;
    if (session.is_host() && guests == 0) enter_playing();  // (alone: no transfer)
    dev_settings().game_thread = false;  // (the game frames on the main thread while online: dev_net_play.h)
    dev_settings().speed = 1.0f;
}

void net_play_stop() {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (g.driver == NetDriver::kHeroes && g.phase != Phase::kOff) dev_multi_hero_save_part();  // (what the guest takes home)
    reset_locked();
}

bool net_play_active() { return g.phase != Phase::kOff; }

void net_play_pump() {
    std::lock_guard<std::mutex> lock(g.mutex);
    pump_locked();
}

bool dev_net_game_frame(unsigned long long game_frame) {
    dev_multi_hero_frame_begin();  // (testing: RAC1_MULTIHERO_DRAW_APART=check, docs/multi-hero.md 25)
    if (!dev_net_auto_frame(game_frame)) return false;  // (testing: RAC1_NET_AUTO's lobby, not started yet)
    std::lock_guard<std::mutex> lock(g.mutex);
    if (g.phase == Phase::kOff || g.phase == Phase::kEnded || g.phase == Phase::kFailed) {
        log_phase(game_frame);
        return true;  // (offline)
    }
    pump_locked();
    log_phase(game_frame);
    g.game_frame = game_frame;
    switch (g.phase) {
        case Phase::kGuestSend:
            // (the guest too sends its pages' hashes only at a quiet frame, in play: a guest still loading the level, or
            // in a cutscene, plays on alone until then; the host compares levels at that point)
            if (!transfer_quiet() || game_frame < g.send_after) {
                if (!g.waited_quiet) g.message = "waiting for a quiet frame (in play, no dialog stream) to send the hashes";
                g.waited_quiet = true;
                return true;
            }
            guest_send_hashes();
            return false;
        case Phase::kGuestApply: guest_apply(); return false;
        case Phase::kHostWait:
            if (g.requests.size() >= g.guests) {
                // (the state goes over only at a quiet frame: in play, no dialog stream started or playing. The sound
                // driver's reset at the transfer stops every stream; a cutscene waiting for its dialog stream, 0x15172a
                // == 3 in cutscene_start, would then wait for ever. Until then the host plays on alone: the guests'
                // hashes are compared with the pages as they are when it serves)
                if (!transfer_quiet()) {
                    if (!g.waited_quiet) g.message = "waiting for a quiet frame (in play, no dialog stream) to send the state";
                    g.waited_quiet = true;
                    return true;
                }
                host_serve();
            } else {
                return true;  // (the guests not all asked yet: the host plays on alone; it serves the pages as they are then)
            }
            if (g.phase != Phase::kPlaying) return false;
            break;
        case Phase::kPlaying: break;
        default: return false;
    }
    Lockstep& ls = *g.lockstep;
    // the frame before's checksum, once (the state after tick last_tick)
    if (g.last_tick >= 0 && g.hashed_tick != g.last_tick) {
        g.hashed_tick = g.last_tick;
        dump_at_tick(static_cast<uint32_t>(g.last_tick));  // (testing: RAC1_NET_DUMP_TICKS)
        watch_at_tick(static_cast<uint32_t>(g.last_tick));  // (testing: RAC1_NET_WATCH)
        // testing: RAC1_NET_LEAVE_AT=<tick> has a guest leave the session after that tick and end its run (the others
        // play on: their hero for it leaves, docs/multi-hero-n.md 11)
        if (static const char* leave = std::getenv("RAC1_NET_LEAVE_AT");
            leave != nullptr && !g.session->is_host() && static_cast<uint32_t>(g.last_tick) == std::strtoul(leave, nullptr, 10)) {
            std::printf("[net] after tick %lld: this guest leaves the session (RAC1_NET_LEAVE_AT)\n", static_cast<long long>(g.last_tick));
            std::fflush(stdout);
            g.session->leave(now_us());
            std::fflush(stderr);
            std::_Exit(0);  // (at once: the session's goodbye sent, nothing of this machine's game matters to the others)
        }
        if (ls.checksum_due(static_cast<uint32_t>(g.last_tick))) {  // (two heroes: the simulation's hash, each machine draws its own view)
            if (g.driver == NetDriver::kHeroes && parts_due(static_cast<uint32_t>(g.last_tick)))  // (testing: RAC1_NET_PARTS)
                dev_multi_hero_log_parts("tick", static_cast<unsigned long long>(g.last_tick));
            ls.report_checksum(static_cast<uint32_t>(g.last_tick),
                               g.driver == NetDriver::kHeroes ? dev_multi_hero_sim_hash() : state_hash());
        }
    }
    if (ls.needs_input()) {
        std::vector<uint8_t> mine(ls.local_count() * kRecord, 0);
        if (!mine.empty()) make_record(mine.data(), g.driver == NetDriver::kHeroes);
        // (heroes: this machine's other local players, each from its own source, docs/multi-hero-n.md 13; other drivers:
        // one pad here, the others idle)
        for (size_t i = 1; i < mine.size() / kRecord && g.driver == NetDriver::kHeroes; ++i) {
            uint8_t pk[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
            dev_multi_hero_local_packet(static_cast<int>(i), pk);
            make_record_of_packet(mine.data() + i * kRecord, pk);
        }
        ls.submit(mine.data());
    }
    std::vector<uint8_t> all;
    const uint32_t tick = ls.tick();
    if (!ls.advance(all)) {
        ++g.stalls;
        std::this_thread::sleep_for(std::chrono::microseconds(500));  // (a headless run waits here for the others' records)
        return false;
    }
    apply_records(all, ls.slot_count(), g.driver);
    if (g.clock_base != 0) {  // (the clock the game reads this tick: the same on every machine)
        if (!g.clock_taken) g.clock_before = g_host_clock_fixed, g.clock_taken = true, g_host_clock_utc = true;
        g_host_clock_fixed = static_cast<std::time_t>(g.clock_base + tick / 60);
    }
    g.last_tick = tick;
    ++g.frames;
    if (g.frames % 600 == 0) {
        std::printf("[net] game frame %llu: tick %u, frames %llu, held %llu, desyncs %llu%s%s\n", game_frame, tick,
                    static_cast<unsigned long long>(g.frames), static_cast<unsigned long long>(g.stalls),
                    static_cast<unsigned long long>(g.desyncs), g.desyncs ? ", last " : "", g.last_desync.c_str());
        std::fflush(stdout);
    }
    return true;
}

void net_play_draw() {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (g.phase == Phase::kOff) return;
    ImGui::Separator();
    ImGui::Text("Online play: %s", phase_name(g.phase));
    if (!g.message.empty()) ImGui::TextWrapped("%s", g.message.c_str());
    ImGui::Text("Driver: %s", g.driver == NetDriver::kHost      ? "the host's pad"
                              : g.driver == NetDriver::kCopilot ? "co-pilot (every pad)"
                                                                : "two heroes (the host player 1, the guest player 2)");
    ImGui::Text("State transfer: %llu pages", static_cast<unsigned long long>(g.pages_moved));
    if (g.lockstep) {
        ImGui::Text("Tick %u, frames %llu, held %llu", g.lockstep->tick(), static_cast<unsigned long long>(g.frames),
                    static_cast<unsigned long long>(g.stalls));
    }
    if (g.desyncs) ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "Out of sync %llu times, last: %s", static_cast<unsigned long long>(g.desyncs), g.last_desync.c_str());
}

}  // namespace rac1::devtools
