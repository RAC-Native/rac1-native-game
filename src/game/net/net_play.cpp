// src/game/net/net_play.cpp - rac1 over the network (net_play.h). Host code, no game function.
#include <game/net/net_play.h>
#include "players.h"
#include "clank_look.h"
#include "duel.h"
#include "race.h"
#include "profile.h"
#include "rac1_sim_id.h"
#include <rac1_version.h>
#include <game/enhance/session_fix.h>
#include <game/save/save_system.h>

#include <runtime/gs/gs_memory.h>
#include <runtime/iop/snd989_iop.h>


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
#include <runtime/level/host_layout.h>
#include <thread>
#include <utility>
#include <cstdio>
#include <ctime>
#include <vector>

#include <game/enhance/advanced.h>
#include <host/quick_rings.h>
#include <game/ovl/ovl.h>  // (g_host_pad_packet)
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/frame_stages.h>
#include <game/enhance/mod_state.h>
#include <host/level_slots.h>  // (a level mod's level: level_slots_current_key)
#include <game/boot/front_end.h>  // (boot_active, boot_skip_to: a guest on the title goes to the host's level)
#include <game/lib/libcdvd.h>
#include <game/ovl/cutscene.h>      // (level_exit_to)
#include <game/ovl/credits_tr.h>    // (credits_start_tr: F8, the end of the game for everyone)
#include <game/ovl/pause_menu.h>    // (menu_open: F8 part 2, the end menu)
#include <game/ovl/level_change.h>  // (level_change_request)
#include <game/lib/libmc.h>
#include <game/level/level_registry.h>
#include <host/sim_state.h>
#include <game/sound/sound_state.h>
#include <rac/net/chat.h>
#include "membership.hpp"
#if __has_include(<rac/net/chat_archive.h>)
#include <rac/net/chat_archive.h>  // (the chat's copy on the server: engine 0.1.6 on; before it the option is not offered)
#define RAC1_CHAT_ARCHIVE 1
#endif
#include <rac/net/coop.h>
#include <rac/net/consent.h>
#include <bit>
#include <rac/net/lockstep.h>
#include <rac/net/pad_record.h>
#include <rac/net/presence.h>
#include <rac/net/progress.h>
#include <rac/net/state_sync.h>
#include <game/hero/hero.h>
#include <game/render/mrp_scene.h>
#include <game/render/mrp_world_scene.h>
#include <game/render/render_view.h>  // (render_view_projection_undo)
#include <game/net/progress_map.h>
#include <game/render/skins.h>
#include <game/net/free_vendor.h>
#include <game/net/room_menu.h>
#if defined(__WIIU__)
#include <game/net/room_menu_zones.h>
#endif
#include <game/net/mp_screens.h>  // (ScreensNow)
#include <game/net/chat_commands.h>  // (the chat's commands: run at a tick, below)
#include <game/net/mp_texts.h>
#include <platform/platform.h>  // (data_dir: the chat's file)
#include <filesystem>
#include <runtime/kernel/ee_memory.h>
#include <runtime/ee/ee_thread.h>
#include <runtime/ee/ee_timer.h>
#include "wire_le.h"  // (the messages' numbers little-endian on every machine)
#if defined(__WIIU__)
#include <platform/pinned_thread.h>
#include <ports/wiiu/game/wiiu_net_thread.h>  // (rac1_wiiu_net_counts, rac1_wiiu_nap)
#endif
#include <game/enhance/voice_language.h>  // (voice_session_own: the session's language)
#include <mutex>
#include <unordered_map>
namespace rac1 {
extern uint32_t (*g_text_shown_hook)(uint32_t s);  // (game/ovl/ovl_common.h: the texts a drawing shows)
extern void (*g_texts_loaded_hook)(uint32_t header, uint32_t table, int32_t count);  // (and the level's load)
}
#if defined(__linux__) && defined(__GLIBC__)
#include <csignal>
#include <execinfo.h>
#include <dirent.h>
#include <sys/syscall.h>
#include <pthread.h>
#include <unistd.h>
#define RAC1_STALL_STACK 1
#endif


#if defined(__WIIU__)
void rac1_wiiu_threads_low(bool on);  // wiiu_threads.cpp
#endif
namespace rac1 {
uint64_t host_vsyncs();  // (orig_main.cpp)
#if defined(__WIIU__)
bool wiiu_join_pages(uint32_t level);  // (ports/wiiu/game/wiiu_join_pages.cpp)
#endif
}  // namespace rac1

namespace rac1::mp {

void room_end(const char* why);  // (F4b, below: outside the unnamed namespace)
void room_send_pending(uint8_t member);  // (F4d, below)
void room_end_now(unsigned long long game_frame);  // (F4b, below)
#if defined(__WIIU__)
// (players.cpp's, declared here) the simulation's hash made beside the game (27 ms there): its bytes taken now, as they are after `tick`; the hash
// when _take says so (`wait`: at once), or dropped. _later: whether to (testing: RAC1_WIIU_ROOM_CUTS)
bool players_sim_hash_later();
void players_sim_hash_begin(uint32_t tick);
bool players_sim_hash_take(bool wait, uint32_t& tick, uint64_t& hash, std::vector<uint64_t>& parts);
void players_sim_hash_drop();
#endif

AutoFrameHook g_auto_frame = nullptr;

namespace {
void screens_update_locked();                   // (the players' screens, below)
#if defined(__WIIU__)
bool screens_take_low(const rac::net::SessionEvent& e);
#endif
void chat_archive_update_locked(uint64_t now);  // (the chat's copy on the server, below)

using namespace rac::net;

int member_player(uint32_t member);  // (below)

constexpr size_t kRecord = kPadRecordSize;  // online-n0.md: the 6-byte packet, a flags byte, four int16 (the engine's, 9.23)
static_assert(kRecord == 15);
constexpr size_t kPage = kStatePage;
constexpr uint32_t kGamePages = 8192;  // the game's 32 MB (what the desync hash covers, as RAC1_RAMHASH)
constexpr uint32_t kSprPages = 4;
constexpr uint32_t kPagesPerBlock = kStatePagesPerBlock;  // (16 MiB a block at most)
constexpr uint32_t kLevelWord = 0x0015ed84u;
constexpr int kMaxRetries = 120;  // (a guest on another level asked again at most this often, every half second)
constexpr uint64_t kRefusedGraceUs = 3'000'000;  // (a newcomer refused for its level leaves by itself; kicked after this)
constexpr uint32_t kTravelQuietFrames = 60;      // (a guest gone to the host's level: quiet this long there before it asks)
// (the longest a trip to the host's level may take: from the title to Veldin the story's cards and movies come first,
// about 95 s with the loading; it was 90 s for the lobby's hold and 60 s for the join's phase, and a guest that joined
// from the title gave up during the movies, in 0.9.2 too)
constexpr uint64_t kTravelLimitUs = 180'000'000;
constexpr uint32_t kTitleLevel = 0xffffffffu;    // (the level a guest on the title screen names: in no game yet)

enum : uint32_t {
    kMsgHashes = kFirstGameMessageType,  // guest -> host (a block): u32 tick, level, page count, u64 per page (RAM, then the scratchpad)
    kMsgRefuse,                          // host -> guest: u32 the host's level (not the guest's)
    kMsgRetry,                           // host -> guest: u32 the host's level: not the guest's yet, ask again later
    kMsgApply,                           // a room's host -> its members (free mode, F4d): u64 seq, u16 kind, u32 id, u64 value: a
                                         // progress event from elsewhere, applied at the tick whose room-host record first
                                         // carries seq (record byte 6 bits 2..6; docs/multiplayer-modes.md 14.6). Kind
                                         // 0x100 and up: a player's action (F5b, kVendorAction), not a progress byte
    kMsgAction,                          // a room's member -> its host (free mode, F5b): u16 kind, u32 id, u64 value: an action
                                         // to number as the events (kMsgApply) and run at its tick on every machine
    kMsgMode,                            // host -> every guest (G4b): u8 1 free mode, 0 together: the host closes this session
                                         // to open its game again in that mode; the guests join again (mp_page)
    kMsgEnding,                          // free mode (F8, docs/multiplayer-modes.md 7b): u8 the member whose game ended (the
                                         // finale's credits): a guest's to the host, the host's to every guest; each machine
                                         // not in that finale starts the credits (alone at its next frame in play, in a room
                                         // at a tick: kEndingAction)
    kMsgEndChoice,                       // free mode (F8 part 2, docs/multiplayer-modes.md 15.8): u8 the member who answered,
                                         // u8 the answer (1 Challenge Mode, 2 Timewarp): the end menu's answer, a guest's to the
                                         // host, the host's (the first it hears) to every guest
    kMsgResyncOff,                       // host -> its guests, at a resync's tick (docs/multi-hero-n.md 25): u32 the tick: not
                                         // now (a scene began meanwhile), everyone plays on as they are
    kMsgRoomGone,                        // a room's guest -> its host (free mode): it stopped waiting for the room's state and
                                         // plays alone: let go of, as a member that left (docs/multiplayer-modes.md 15.24)
    kMsgPartsReply,                     // component comparison reply, never echoed
    kMsgParts2,                          // to the member whose checksum differed: u32 the tick, u64 per part of the sim hash at
                                         // that tick: its log names the parts that differ (docs/multi-hero-n.md 14.8)
    kMsgProfile,  // owner -> lead, changed profile for its first local slot
    kMsgRules,
    kMsgProbe, kMsgOffer, kMsgSlice, kMsgAck, kMsgReady, kMsgCommit, kMsgWithdraw, kMsgConfirm, kMsgConfirmed, kMsgAbort, kMsgClosing, kMsgLease, kMsgGrant,
    // the session's rules (session_fix.h; after 0.9.0's types, which never send or read them):
    kMsgFixOffer,  // guest -> host, as its play starts: u32 the session fixes this build has (bit i: kSessionFixes[i])
    kMsgFixes,     // the play's lead -> each member that offered: u32 the tick, u32 the fixes the play runs from that tick on
    kMsgFixTable,  // free mode, the session's host -> each guest: u8 a member, u32 its offer (the host's own too)
    // the level mod's level a machine is on (after 0.9.2's types; kMsgProbe's and kMsgRetry's readers take no longer
    // message, so it goes in one of its own):
    kMsgLevelMod,  // before a guest's kMsgProbe, and before the lead's kMsgRetry or kMsgRefuse: u32 level_slots_current_key()
    kMsgModWait,   // lead -> a newcomer whose request it holds (mod_state_hold), every 2 s: the state comes later, wait on
    kMsgClankLook, // optional, reliable, outside the room and simulation (clank_look.h)
};
constexpr uint16_t kProfileAction = 0x105, kRulesAction = 0x106;
struct RoomEvent : ProgressEvent {
    RoomEvent(ProgressEvent event = {}) : ProgressEvent(event) {}
    std::array<uint8_t, online::kBytes> profile{};
};
constexpr uint64_t kRoomAnswerUs = 20'000'000;  // (a room's guest waiting for its state, nothing heard from the host: alone again)
constexpr uint64_t kRoomGoneUs = 10'000'000;    // (an entry of a room that ended, not trusted this long unless it changes)
constexpr uint16_t kEndingAction = 0x101;  // (a room's action, F8: the credits started at the tick; id the member who finished)
static_assert(kMenuAction != 0x101 && kMenuAction != 0x102 && kMenuAction != kVendorAction);
constexpr uint16_t kEndChoiceAction = 0x102;  // (a room's action, F8 part 2: the answer followed at the tick; id the answer)
constexpr uint16_t kCommandAction = 0x104;    // (a room's action, a chat command: id = the asking hero << 16 | the command's code, chat_commands.h)
static_assert(kCommandAction != kMenuAction && kCommandAction != kVendorAction && kCommandAction != kEndingAction && kCommandAction != kEndChoiceAction);

constexpr int kMaxHeroes = 4;  // (the heroes' players: the host's and up to three guests', docs/multi-hero-n.md)

// Heroes and slots (docs/multiplayer-modes.md 14, F4a): hero 1 (the game's own Ratchet, its pad 1, the original's player)
// is the lead slot's player: the session's host (slot 0) in a session-wide game; in a room (free mode, F4) the room
// host's. The lead slot and slot 0 trade places; every other slot s is hero s + 1. The same on every machine of a play.
// (the table is the engine's co-op model, rac::net::CoopSlots: online.md 9.23)
uint8_t g_lead_slot = 0;
int hero_of_slot(uint8_t slot) { return CoopSlots{g_lead_slot}.player_of(slot); }
uint8_t slot_of_hero(int hero) { return CoopSlots{g_lead_slot}.slot_of(hero); }

enum class Phase { kOff, kHostWait, kGuestSend, kGuestWait, kGuestApply, kPlaying, kFailed, kEnded, kFree };

uint64_t now_us() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

// testing: RAC1_NET_DUMP_ON_DESYNC=<prefix>: the moby records at each of the last 4 checksum ticks kept; a tick named out of
// sync writes them to <prefix><tick>.mobys (u32 the first record's EE address, then the records; multi-hero-n.md 14.9)
const char* dump_on_desync() {
    static const char* v = std::getenv("RAC1_NET_DUMP_ON_DESYNC");
    return v != nullptr && *v != 0 ? v : nullptr;
}

uint32_t ram_pages() { return ee_ram_size() / kPage; }
// the engine's page state (online.md 9.23) over this game's pages: the transfer's (every RAM page, then the scratchpad's
// four) and the desync hash's (the game's 32 MB, then the scratchpad: as RAC1_RAMHASH), both with the modules' flush and
// import (sim_state)
StateSource state_source(bool for_hash) {
    StateSource s;
    const uint32_t ram = for_hash ? kGamePages : ram_pages();
    s.pages = ram + kSprPages;
#if defined(__WIIU__)
    static uint8_t nowhere[kPage];  // (what a room's own menu keeps above the game's memory is this machine's: neither given nor taken)
    s.page = [ram](uint32_t p) {
        if (p < ram) return room_zones_own(p * kPage) ? nowhere : ee_get_ram_base() + static_cast<size_t>(p) * kPage;
        return ee_get_scratchpad_base() + static_cast<size_t>(p - ram) * kPage;
    };
#else
    s.page = [ram](uint32_t p) {
        return p < ram ? ee_get_ram_base() + static_cast<size_t>(p) * kPage : ee_get_scratchpad_base() + static_cast<size_t>(p - ram) * kPage;
    };
#endif
    s.flush = [] { sim_state::flush(); };
    s.import = [] { sim_state::import(); };
    return s;
}

// the game's 32 MB and the scratchpad, after the modules' flush: the desync check's hash
uint64_t state_hash() { return rac::net::state_hash(state_source(true)); }

// this machine's record: the packet as the game would read it now, the PC actions and the mouse
// (the record is the engine's, rac::net::PadRecord: online.md 9.23)
// the inputs on a network that delays and loses packets (the engine's docs/online.md 9.31): sent in the frame they are made in,
// and a guest's given up to 6 ticks ahead (100 ms) instead of 3 while the others keep waiting for them
// (RAC1_NET_PACE=0: as before, to compare; what is played is the same)
void pace(LockstepConfig& c) {
    static const char* off = std::getenv("RAC1_NET_PACE");
    if (off != nullptr && off[0] == '0') return;
    c.send_at_once = true;
    c.max_lead = 6;
}

void make_record(uint8_t* r, bool heroes) {
    PadRecord rec;
    pad_record_from_packet(rec, g_host_pad_packet);  // (pressed bits, the centre zero: an idle pad is zero)
    const AdvancedHostInput in = advanced_host_input_now();
    rec.flags = static_cast<uint8_t>((in.next_item ? kPadRecordNext : 0) | (in.prev_item ? kPadRecordPrev : 0));
    // (heroes: the presence bit. A machine that left gets the host's zeros from the tick it chose: its hero leaves at
    // that tick on every machine, docs/multi-hero-n.md 11. Other drivers read bits 0 and 1 only)
    if (heroes) rec.flags |= kPadRecordPresent;
    rec.look[0] = pad_record_quantise(in.look_x);
    rec.look[1] = pad_record_quantise(in.look_y);
    rec.look[2] = pad_record_quantise(in.aim_x);
    rec.look[3] = pad_record_quantise(in.aim_y);
    pad_record_encode(rec, r);
}

// a local player's record from its packet (heroes): its buttons and sticks, the presence bit; no PC actions, look or aim
void make_record_of_packet(uint8_t* r, const uint8_t pk[6]) {
    PadRecord rec;
    pad_record_from_packet(rec, pk);
    rec.flags = kPadRecordPresent;
    pad_record_encode(rec, r);
}

// the record the game plays: slot 0's, or every slot's together (co-pilot); with heroes each hero's slot's
// (slot_of_hero: slot 0's for player 1 and slot s's for player s + 1 unless a room's lead slot trades places), up to
// player 4. Each hero receives the controls of the player who sent this pad.
AdvancedHostInput extra_input(const PadRecord& rec) {
    return {pad_record_unquantise(rec.look[0]), pad_record_unquantise(rec.look[1]),
            pad_record_unquantise(rec.look[2]), pad_record_unquantise(rec.look[3]),
            (rec.flags & kPadRecordNext) != 0, (rec.flags & kPadRecordPrev) != 0};
}
void apply_records(const std::vector<uint8_t>& all, size_t slots, NetDriver driver) {
    const size_t n = driver == NetDriver::kCopilot ? slots : std::min<size_t>(slots, 1);
    if (driver == NetDriver::kHeroes) {
        for (int hero = 1; hero <= std::min<int>(slots, kMaxHeroes); ++hero) {
            const uint8_t* r = all.data() + slot_of_hero(hero) * kRecord;
            if (pad_record_present(r)) profile::input(hero, extra_input(pad_record_decode(r)));
        }
        for (int player = 2; player <= std::max<int>(2, std::min<int>(static_cast<int>(slots), kMaxHeroes)); ++player) {
            uint8_t pk[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
            if (slot_of_hero(player) < slots) {
                const uint8_t* x = all.data() + static_cast<size_t>(slot_of_hero(player)) * kRecord;
                pad_record_to_packet(pad_record_decode(x), pk);
                players_net_present(player, pad_record_present(x));
            }
            players_net_packet(player, pk);
        }
    }
    // (hero 1's record: the lead slot's, F4a; the others drive pad 1 only together, co-pilot: buttons OR'd, each stick
    // axis the one pushed furthest, look and aim summed, PadRecordMerge)
    PadRecordMerge merge;
    for (size_t s = 0; s < n; ++s) merge.add(all.data() + (driver == NetDriver::kHeroes ? slot_of_hero(1) : s) * kRecord);
    uint8_t r[kRecord];
    merge.finish(r);
    const PadRecord rec = pad_record_decode(r);
    pad_record_to_packet(rec, g_host_pad_packet);
    advanced_host_input(extra_input(rec));
}

// Cosmetic state belongs to this play, outside the snapshots, tick stream and hashes.
struct ClankLooks {
    clank_look::Looks looks;
    std::array<uint8_t, 4> owners{kNoMember, kNoMember, kNoMember, kNoMember};
    uint32_t choices = 0;
    bool dirty = true;

    void sync_roster(const std::vector<SessionPlayer>& players) {
        auto next = owners;
        next.fill(kNoMember);
        for (const auto& p : players)
            if (p.slot < next.size()) next[p.slot] = p.member;
        if (next == owners) return;
        for (size_t i = 0; i < next.size(); ++i)
            if (next[i] != owners[i]) looks[i].clear();
        owners = next;
        dirty = true;
    }
};

struct Play {
    ClankLooks clank;
    std::mutex mutex;
    Phase phase = Phase::kOff;
    Phase waited = Phase::kOff;
    uint64_t wait_since = 0;
    int64_t wait_tick = -1;
    Session* session = nullptr;
    std::unique_ptr<Lockstep> lockstep;
    std::unique_ptr<Progress> progress;  // free (NetDriver::kFree): the campaign's progress, no lockstep
    std::unique_ptr<Chat> chat;          // the players' messages, as long as the session (the lobby's: it outlives the play)
    Session* chat_session = nullptr;     // the session the chat was made for
    std::unique_ptr<rac::net::ScreenShare> screens;  // the players' screens: made and dropped with the chat (screens_with_chat_locked)
    const void* chat_owner = nullptr;    // the lobby's model when the chat is the lobby's (net_play_chat_session); null: the play's own
    Session* (*chat_probe)() = nullptr;  // the lobby's session as it is now (a lobby's chat is checked against it before it is used)
    std::unique_ptr<Presence> presence;  // free: where everyone is (multiplayer-modes.md 12.5)
    // free mode's rooms (docs/multiplayer-modes.md 14, F4b): two or more machines on one planet play it together as the
    // heroes do (driver kHeroes while in the room), with a Lockstep over the room's members. 0: alone
    uint8_t announced = 0, queued = 0;
    bool free_mode = false;              // the session is free mode (Progress and Presence stay while in a room)
    bool independent = false;            // free mode's independent form (16): no Progress, no rooms, the directory only
    bool ending_seen = false;            // F8: the end of the game already told here (once a session)
    bool ending_pending = false;         // F8, alone: the credits to start at the next frame in play
    uint8_t ending_by = 0;               // F8: the member whose game ended
    unsigned long long credits_from = 0; // F8: the game frame this machine's credits started (0 none): their end logged
    bool credits_remote = false;         // F8: those credits are another machine's end (the end menu follows them here)
    int end_choice = 0;                  // F8 part 2: the session's answer heard or made here (1 Challenge, 2 Timewarp), 0 none
    uint8_t end_choice_by = 0;           //   its member
    bool end_made_here = false;          //   this machine's own end menu made it
    int end_forced = 0;                  //   the answer the end menu here follows (alone at once, in a room at the tick)
    bool end_menu_ours = false;          //   the end menu here was opened for another player's answer (it waits)
    bool end_following = false;          //   the end menu here acts on another player's answer (not sent again)
    bool ending_test = false;            //   RAC1_FREE_ENDING_AT fired here: its own end menu after its credits (testing)
    uint32_t end_deferred = 0;           //   an answer met in a room: the room ended first, acted on alone (f8h)
    unsigned long long end_waiting_at = 0;  //   the last game frame that menu waited ("NAME is choosing...")
    bool progress_hold = false;          //   Challenge: Progress begun again; the new game's own bytes not recorded until
    bool progress_hold_load = false;     //   a load seen and the game in play again
    uint8_t room = 0;                    // the room's id (its level + 1), 0 none
    int mode_notice = 0;                 // a guest: the host's kMsgMode came (1 together, 2 free), 0 none
    uint8_t room_host = kNoMember;       // its host (the first on the planet): hero 1, the transfers' and the ticks' lead
    std::vector<uint8_t> room_members;   // the room host's: its members (itself first)
    // The full action cursor is compressed only in the input record.
    std::map<uint64_t, RoomEvent> room_events;  // by seq: known, not applied yet
    uint64_t seq_given = 0;               // the room host's: the last number given to an event (its records carry it)
    uint64_t seq_applied = 0;             // every machine's: the last number applied
    std::vector<uint8_t> held_all;       // the records of a tick held for an event not arrived yet
    std::vector<RoomEvent> actions;  // F5b, the room's host: the members' actions to number (before the progress events)
    uint32_t held_tick = 0;
    int32_t room_level = -1;             // the level the arrival rule looked at last, and since when it is there quiet
    unsigned long long room_level_since = 0;
    bool arriving = false;               // (alone, its room on this planet about to be made or joined: room_step)
    unsigned long long merge_since = 0;  // (this machine alone in its room, another's room on the planet seen since: room_merge)
    // whether this machine's hero keeps its place when it joins a room (guest_send_hashes): it came to this planet in this
    // session, or was in a room here. The level loads at the session's start and at the last room's end
    uint64_t loads_at_start = ~0ull, loads_at_room_end = ~0ull;
    std::string room_end_why;            // a room's end asked (in an event): done at the next frame boundary (room_end_now)
    uint8_t gone_host = kNoMember;       // the host of the room this machine left last, its directory entry as it was then (the
    int32_t gone_level = -1;             // room's level) and until when that entry is taken for an old one (room_stale)
    uint64_t gone_until = 0;
    uint64_t room_heard = 0;             // a room's guest waiting for its state: the last word from the host (us)
    std::map<uint32_t, std::vector<uint64_t>> parts_kept;  // the sim hash's parts at the last checksums (kMsgParts2)
    // the chat's commands (chat_commands.h)
    std::deque<uint8_t> cmd_out;         // Co-op: commands asked here, one in each tick's record (flags bits 2..6, nothing else uses them there)
    std::deque<uint8_t> cmd_alone;       // alone (free mode outside a room): commands asked here, run at the next frame boundary
    Consent trip;
    uint8_t held_votes[kMaxHeroes + 1]{};
    int destination = 0;  // Co-op proposal under consideration
    uint32_t destination_mod = 0;  // ... the level mod's level on it (level_slots_current_key), 0 the game's own
    int departing = 0;    // the level + 1, 0 none: shared by all peers after consent, local only in a Shared room
    uint32_t departing_mod = 0;
    uint32_t flight_origin = 0;  // reject a stale choice if a story exit intervened
    bool reload_pending = false;         // a /reload applied at a tick: the level change is made at the next frame boundary (reload_step)
    uint32_t presence_logged = 0;        // (the directory's version last logged)
    bool advanced_taken = false;         // a guest: the host's Advanced settings taken (advanced_net_begin) until the end
    NetDriver driver = NetDriver::kHost;
    std::string message;
    NetWord word = NetWord::kNone;  // (the message for the page: NetWord)
    int32_t word_arg = 0;
    // the host: the guests' page hashes, by member
    std::map<uint8_t, std::vector<uint8_t>> requests;
    size_t guests = 0;
    bool waited_quiet = false;         // the host played on, waiting for a quiet frame to send the state
    unsigned long long game_frame = 0;  // this machine's game frame now (net_game_frame's)
    unsigned long long send_after = 0;  // the guest: no hashes sent before this game frame (after a retry)
    std::map<uint8_t, uint64_t> refused_at;  // the host: newcomers refused for their level, left to go by themselves (kicked
                                             // after kRefusedGraceUs if still there)
    bool leave_now = false;             // a guest refused for its level: it leaves the session at the next frame (U2)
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
    bool card_mounted = false;
    std::time_t clock_before = 0;
    bool clock_taken = false;
    // drop-in (docs/multi-hero-n.md 14): a machine may join the running game. Each join (the engine's slot event) is
    // done at its tick T on every machine before T is played: the host serves the newcomer its state as it is at T and
    // tells the others (join notice); every machine then resets its sound driver to the host's table and turns the
    // newcomer's players on
    bool drop_in = false;
    struct Join {
        uint32_t tick = 0;
        uint8_t member = 0;
        std::vector<uint8_t> slots;
        bool done = false;     // this machine did the join's work (or the newcomer left first)
        bool left = false;     // the host: the newcomer left before it was served
        bool waited = false;   // (its wait logged once)
    };
    std::deque<Join> joins;
    std::map<std::pair<uint32_t, uint32_t>, std::vector<uint8_t>> join_bodies;  // a guest: the host's join notice, by (tick, member)
    std::vector<uint8_t> heroes_state;                       // a newcomer: hero snapshot, taken at enter_playing
    std::vector<uint8_t> controls_state;                     // the first start: control snapshot, taken at enter_playing
    std::map<uint32_t, uint64_t> reported;                   // the hashes reported, by tick (the last 64)
    struct Kept {
        uint32_t first = 0;
        std::vector<uint8_t> bytes;
        std::vector<uint8_t> sound;  // (the sound block 0x13e550, 0xd90 bytes: multi-hero-n.md 14.19)
        std::string iop;             // (the game's IOP as text: 14.20)
    };
    // out of sync (docs/multi-hero-n.md 25): the host stops the stream at a tick and gives every guest its state again
    bool resync_want = false;          // the host: a mismatch was found (or a debug tool asked), not answered yet
    int64_t resync_tick = -1;          // the tick the stream is held at for it (-1 none)
    uint64_t resync_since = 0;         // the host: since when it waits there for the guests' hashes
    uint64_t resync_next = 0, resync_last = 0;  // the host: not before; the last one done
    uint32_t resync_close = 0;         // how many came close together (each waits longer)
    uint32_t resyncs = 0;              // done here
    std::vector<std::function<void()>> at_resync;  // the host: changes of its world to make there (the debug menu's)
    bool joined_play = false;  // a guest whose game has the host's progress (its play started): asked whether to keep it
    std::map<uint32_t, Kept> kept;  // testing, RAC1_NET_DUMP_ON_DESYNC: the moby records at the last checksum ticks
};
Play g;
std::atomic<bool> g_guest_over{false};  // (net_play_left)
std::atomic<int> g_end_reason{-1};        // (net_play_end_reason)

// docs/multiplayer-menus.md U2: a guest whose host is on another level goes there by itself. The host's answer names its
// level: kMsgRetry at the start (the guest asks again once there), kMsgRefuse for a drop-in newcomer (the running game
// is not held for a load: the guest leaves, goes there, and the lobby joins again, dev_net_lobby.cpp). Kept apart from
// Play: the session that was refused is gone by the time the guest is there. RAC1_NET_TRAVEL=0: off (told to go first)
struct Travel {
    int32_t level = -1;                 // the level to go to; -1 none
    uint32_t mod = 0;                   // ... a level mod's on that base level (level_slots_current_key), 0 the game's own
    bool asked = false;                 // its change asked (the boot's skip or the game's level change): the load under way
    uint32_t quiet = 0;                 // game frames in a row on that level, in play and quiet
    bool rejoin = false;                // a drop-in refusal: the lobby joins again once there (net_play_travel_done)
    unsigned long long frame = 0;       // (the game frame of the last step: the log's)
};
Travel g_travel;
bool travel_on() {
    const char* v = std::getenv("RAC1_NET_TRAVEL");
    return v == nullptr || std::strcmp(v, "0") != 0;
}
bool travel_to(int32_t level, uint32_t mod = 0);  // (below, with transfer_quiet)
std::map<uint8_t, uint32_t> g_level_mods;  // (each member's last kMsgLevelMod; none: a build before it)

void chat_hist_take_locked();  // (the chat's history, below)
void screens_with_chat_locked();
// ---- the session's language (Daino 22/12: machines of different languages play together) ----
// The language word 0x15ed88 decides what the levels load (their text block, copied into EE memory before the rest of the
// level's data: another language, another memory) and what the game's code reads by it. So a game over the network runs
// in its host's language on every machine: a guest takes the host's word (free: from the host's directory entry, before
// its levels load; Co-op: with the host's state), and its own language goes on for its voices (voice_session_own: the
// Voice row's "same as the text" is this machine's own). At the session's end its own word comes back. The texts are the
// host's in the simulation, and this machine's own on its screen (own_text)
int32_t g_lang_own = -1;  // this machine's own language while a session runs (-1: none)
// The texts a drawing shows: the level's text table (0x15f660, 0x17943c records of 16 bytes: +0 the string, +4 the id) is
// the session's language, copied at the level's load from its header (each language's block: a count, a size, then its
// records, their strings' offsets from the block). The header is gone after the load (the level's data on it), so the
// load gives this machine's own block of the same level (own_texts_loaded: kept here, by id; and at the session's start
// the table in place, still this machine's own). A string of the table drawn shows the own one of the same id, written
// at each drawing into a ring above the game's 32 MB (host_layout::OWN_TEXTS: no desync hash, a state received
// overwrites it only between drawings). No own string, or another level's: the session's, as the original
struct OwnTexts {
    int32_t count = -1;                                // the table they are from (its records)
    uint32_t level = ~0u;                              // the level they are for (another language: another count)
    std::unordered_map<int32_t, std::string> by_id;    // this machine's own strings
    uint32_t sig_base = 0, sig_first = 0, sig_last = 0;  // the table in place when `ids` was made
    int32_t sig_count = -1;
    std::unordered_map<uint32_t, int32_t> ids;         // the table in place: a string -> its id
    uint32_t ring = 0;                                 // where the next string goes in OWN_TEXTS
};
OwnTexts g_own_texts;
std::mutex g_own_texts_lock;  // (the drawing may run beside the game's thread)
std::string ee_string(uint32_t a) {
    std::string t;
    const uint32_t ram = ee_ram_size();
    while (a < ram && t.size() < 0x800) {
        const uint8_t c = static_cast<uint8_t>(lbu(a++));
        if (c == 0) break;
        t.push_back(static_cast<char>(c));
    }
    return t;
}
void own_texts_note(int32_t count, std::unordered_map<int32_t, std::string>&& by_id, const char* from) {
    const std::lock_guard<std::mutex> hold(g_own_texts_lock);
    g_own_texts.count = count;
    g_own_texts.level = ee_read<uint32_t>(kLevelWord);
    g_own_texts.by_id = std::move(by_id);
    g_own_texts.sig_count = -1;
    std::printf("[net] the texts shown in this machine's own language %d: %zu strings (%s, the table's %d records, level %u)\n", g_lang_own,
                g_own_texts.by_id.size(), from, count, g_own_texts.level);
    std::fflush(stdout);
}
// the level's load (level_load.cpp, after the table's copy): this machine's own block from the header
void own_texts_loaded(uint32_t header, uint32_t table, int32_t count) {
    (void)table;
    const int32_t own = g_lang_own;
    const uint32_t ram = ee_ram_size();
    if (own < 0 || own > 5 || header == 0 || header + 0x30 >= ram) return;
    std::unordered_map<int32_t, std::string> by_id;
    const uint32_t b = header + lwu(header + 0x10 + static_cast<uint32_t>(own) * 4);
    const int32_t n = b + 8 < ram ? lw(b) : 0;
    for (int32_t j = 0; j < n && j < 0x4000; ++j) {
        const uint32_t r = b + 8 + static_cast<uint32_t>(j) * 16;
        if (r + 16 > ram) break;
        by_id[lw(r + 4)] = ee_string(b + lwu(r));
    }
    own_texts_note(count, std::move(by_id), "the level's load");
}
// the session's start: the table in place is this machine's own language
void own_texts_from_table() {
    const uint32_t base = lwu(ovl_xlate_data(0x0015f660u));
    const int32_t count = lw(ovl_xlate_data(0x0017943cu));
    if (count <= 0 || count >= 0x4000 || base == 0 || base + static_cast<uint32_t>(count) * 16 > ee_ram_size()) return;
    std::unordered_map<int32_t, std::string> by_id;
    for (int32_t i = 0; i < count; ++i) by_id[lw(base + static_cast<uint32_t>(i) * 16 + 4)] = ee_string(lwu(base + static_cast<uint32_t>(i) * 16));
    own_texts_note(count, std::move(by_id), "the table in place");
}
uint32_t own_text(uint32_t s) {
    const int32_t own = g_lang_own, session = lw(0x0015ed88);
    if (own < 0 || own == session) return s;
    const std::lock_guard<std::mutex> hold(g_own_texts_lock);
    OwnTexts& o = g_own_texts;
    const uint32_t base = lwu(ovl_xlate_data(0x0015f660u));
    const int32_t count = lw(ovl_xlate_data(0x0017943cu));
    if (ee_read<uint32_t>(kLevelWord) != o.level || count <= 0 || count >= 0x4000 || o.by_id.empty()) return s;
    const uint32_t first = lwu(base), last = lwu(base + static_cast<uint32_t>(count - 1) * 16);
    if (base != o.sig_base || count != o.sig_count || first != o.sig_first || last != o.sig_last) {
        o.sig_base = base, o.sig_count = count, o.sig_first = first, o.sig_last = last;
        o.ids.clear();
        for (int32_t i = 0; i < count; ++i) o.ids.emplace(lwu(base + static_cast<uint32_t>(i) * 16), lw(base + static_cast<uint32_t>(i) * 16 + 4));
    }
    const auto i = o.ids.find(s);
    if (i == o.ids.end()) return s;
    const auto t = o.by_id.find(i->second);
    if (t == o.by_id.end() || t->second.empty()) return s;
    const uint32_t need = static_cast<uint32_t>(t->second.size()) + 1;
    if (o.ring + need > host_layout::OWN_TEXTS_SIZE) o.ring = 0;
    const uint32_t at = host_layout::OWN_TEXTS + o.ring;
    for (uint32_t k = 0; k + 1 < need; ++k) sb(at + k, static_cast<uint8_t>(t->second[k]));
    sb(at + need - 1, 0);
    o.ring = (o.ring + need + 15) & ~15u;
    static int s_told = 0;
    if (s_told < 4) {
        ++s_told;
        std::printf("[net] a text shown in this machine's own language: id %d \"%.40s\" for \"%.40s\"\n", i->second, t->second.c_str(),
                    ee_string(s).c_str());
        std::fflush(stdout);
    }
    return at;
}

// (testing: RAC1_TEST_OWN_LANGUAGE=N, alone too: the texts drawn in language N, the game's own staying)
struct OwnTextsTest {
    OwnTextsTest() {
        if (const char* v = std::getenv("RAC1_TEST_OWN_LANGUAGE"); v != nullptr && *v != 0) {
            g_lang_own = std::atoi(v);
            pages_language_own(g_lang_own);
            g_text_shown_hook = own_text;
            g_texts_loaded_hook = own_texts_loaded;
        }
    }
} g_own_texts_test;

// (the texts of our own pages are written in the game's 32 MB at each lookup: this machine's own words where the desync
// hash is the simulation's alone; with one hero for everybody it covers all of the memory, and they stay the session's)
void lang_start(NetDriver driver) {
    if (g_lang_own >= 0) return;
    g_lang_own = lw(0x0015ed88);
    voice_session_own(g_lang_own);
    pages_language_own(driver == NetDriver::kHeroes || driver == NetDriver::kFree ? g_lang_own : -1);
    own_texts_from_table();
    g_text_shown_hook = own_text;
    g_texts_loaded_hook = own_texts_loaded;
}
void lang_take(int32_t host) {
    if (host < 0 || host > 5 || g_lang_own < 0 || lw(0x0015ed88) == host) return;
    std::printf("[net] the session's language: the host's %d here (this machine's own %d for its voices, back at the end)\n",
                static_cast<int>(host), static_cast<int>(g_lang_own));
    std::fflush(stdout);
    sw(0x0015ed88, static_cast<uint32_t>(host));
}
void lang_end() {
    if (g_lang_own < 0) return;
    if (lw(0x0015ed88) != g_lang_own) {
        std::printf("[net] the session's language: this machine's own %d again\n", static_cast<int>(g_lang_own));
        std::fflush(stdout);
        sw(0x0015ed88, static_cast<uint32_t>(g_lang_own));
    }
    voice_session_own(-1);
    pages_language_own(-1);
    g_text_shown_hook = nullptr;
    g_texts_loaded_hook = nullptr;
    {
        const std::lock_guard<std::mutex> hold(g_own_texts_lock);
        g_own_texts = OwnTexts{};
    }
    g_lang_own = -1;
}

using membership::Bytes;
struct Transfer {
    membership::Barrier barrier;
    struct Pin { uint64_t generation, progress; uint32_t slots; };
    std::map<uint8_t, Pin> pins;
    uint8_t newcomer = kNoMember;
    bool confirming = false;
    Bytes join_parts, join_sound;
    std::map<uint8_t, TransferWindow> out;
    TransferBuffer incoming;
    membership::Manifest stage;
    StateJournal journal;
    Bytes prior_players, prior_sound, prior_card, prior_mods;
    bool prior_mods_shared = false;
    uint64_t prior_clock = 0, prior_cursor = 0, prior_hash = 0;
    bool prior_joined = false;
    uint64_t checksum = 0, since = 0, progress = 0, retry = 0;
    bool installed = false, journal_live = false, start = false, mods_put = false;
};
Transfer tx;
struct Links {
    std::map<uint8_t, membership::Offer> offered;
    std::map<uint8_t, uint64_t> last_nonce;
    std::map<uint8_t, uint64_t> active;
    Bytes request;
    uint64_t nonce = 0, last = 0, probe_expiry = 0;
    uint64_t lease = 0, lease_request = 0;
    uint32_t issued = 0;
    int64_t cancelled_repair = -1;
    std::map<uint8_t, uint32_t> withdrawn;
    struct Result { uint64_t id; uint32_t tick; };
    std::map<uint8_t, Result> decision;
    std::map<uint8_t, membership::Offer> accepted;
};
Links links;
uint64_t serial() {
    static uint64_t last = 0;
    return last = std::max(last + 1, now_us());
}
// Only the session host allocates stream epochs. A new endpoint session
// already has its own transport identity. Inside it, allocate 16 bits per
// epoch for fresh bindings and refuse to wrap either counter.
uint64_t next_lease() {
    static uint64_t epoch = 0;
    return epoch == (UINT64_MAX >> 16) ? 0 : (++epoch << 16);
}
void discard_transfer();

void reset_locked() {
    discard_transfer();
    const bool continuing = g.joined_play || (g.session && g.session->is_host() && (g.free_mode || g.last_tick >= 0));
    // (the session over while in a room of a free game: the room's end first, this machine's own hero as player 1 and the
    // room's other heroes retired. Without it they stayed on: a second Clank placed at the next level's load, offline, and
    // the camera on the player who no longer plays, Orxon 22/12)
    if (g.free_mode && g.room != 0) {
        if (g.room_end_why.empty()) g.room_end_why = "the session ended";
        room_end_now(g.game_frame);
    } else if (g.free_mode) {
        room_menu_drop("session ended outside a room");
    } else if (online::coupled) {
        room_menu_drop("session ended");
        if (g.last_tick >= 0 || g.phase == Phase::kPlaying) players_go_alone(online::local_hero);
        players_scene_play(false);
        players_synced_rules(false, "session ended");
    }
    links = {};
    lang_end();
    if (g.chat_owner == nullptr) chat_hist_take_locked();
    g.phase = Phase::kOff;
    g.wait_since = 0;
    g.session = nullptr;
    g.clank = {};
    g.lockstep.reset();
    g.progress.reset();
    g.presence.reset();
    if (g.chat_owner == nullptr) g.chat.reset(), g.chat_session = nullptr, screens_with_chat_locked();  // (the lobby's chat stays: its session does, net_play_chat_session)
    g.presence_logged = 0;
    if (g.free_mode && !g.independent) {
        progress_map_counting(false, 0);
        players_items_shared(false, "the Shared game ended");
    }
    g.free_mode = false;
    g.independent = false;
    g.ending_seen = g.ending_pending = false;
    g.ending_by = 0;
    g.credits_from = 0;
    g.credits_remote = false;
    g.end_choice = g.end_forced = 0;
    g.end_choice_by = 0;
    g.end_made_here = g.end_menu_ours = g.end_following = g.ending_test = false;
    g.end_deferred = 0;
    g.end_waiting_at = 0;
    g.progress_hold = g.progress_hold_load = false;
    g_finale_credits_hook = nullptr;
    g_end_choice_hook = nullptr;
    g_end_chosen_hook = nullptr;
    g.room = 0;
    g.room_host = kNoMember;
    g.room_members.clear();
    g.trip = {};
    g.departing = 0;
    g.room_events.clear();
    g.seq_given = g.seq_applied = 0;
    g.held_all.clear();
    g.actions.clear();
    g.room_level = -1;
    g.room_level_since = 0;
    g.room_end_why.clear();
    g.gone_host = kNoMember;
    g.gone_until = 0;
    g.cmd_out.clear();
    g.cmd_alone.clear();
    g.reload_pending = false;
    g_lead_slot = 0;
    if (g.advanced_taken) advanced_net_end();
    profile::end();
    if (online::session) {
        online::write_rules(online::host ? online::desired : online::original);
        online::session = online::host = false;
    }
    g.advanced_taken = false;
    advanced_world_pause_off(false);  // (F5: free mode's rule off)
    g.message.clear();
    g.word = NetWord::kNone;
    g.requests.clear();
    g.guests = 0;
    g.waited_quiet = false;
    g.send_after = 0;
    g.refused_at.clear();
    g.leave_now = false;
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
    if (g.card_mounted) save_system::online_end(continuing);
    if (g.joined_play) g_guest_over = true;  // (a guest's play is over: its game goes on alone, net_game_frame)
    g.joined_play = false;
    g.card_mounted = false;
    g.drop_in = false;
    g.resync_want = false;
    g.resync_tick = -1;
    g.resync_since = g.resync_next = g.resync_last = 0;
    g.resync_close = g.resyncs = 0;
    g_mod_state_shared = false;
    g.at_resync.clear();
    g.joins.clear();
    g.join_bodies.clear();
    g.heroes_state.clear();
    g.controls_state.clear();
    g.reported.clear();
    g.kept.clear();
    g.parts_kept.clear();
#if defined(__WIIU__)
    players_sim_hash_drop();
#endif
}

// the page's word for the message (NetWord)
void say(NetWord w, int32_t arg = 0) {
    g.word = w;
    g.word_arg = arg;
}

bool sent(bool ok, uint8_t to, uint32_t type, size_t bytes) {
    if (!ok) std::fprintf(stderr, "[net] enqueue failed to=%u type=%u bytes=%zu room=%u tick=%lld\n",
                          to, type, bytes, g.room, static_cast<long long>(g.last_tick));
    return ok;
}
bool clank_peer(Session& session, uint8_t member) {
    const auto address = session.address_of(member);
    auto& endpoint = session.endpoint();
    for (const auto peer : endpoint.peers()) {
        if (endpoint.address(peer) != address) continue;
        const auto* agreed = endpoint.negotiation(peer);
        return agreed && agreed->version_of(clank_look::capability) == 1;
    }
    return false;
}

// Probe and offer precede allocation. A link is scoped to the current
// session and survives repair but never a departure or room recreation.
bool scoped(uint32_t type) {
    return type == kMsgApply || type == kMsgProfile || type == kMsgAction ||
           type == kMsgClosing || type == kMsgRoomGone || type == kMsgResyncOff || type == kMsgRefuse ||
           type == kMsgSlice || type == kMsgAck || type == kMsgReady ||
           type == kMsgCommit || type == kMsgWithdraw || type == kMsgConfirm || type == kMsgConfirmed || type == kMsgAbort || type == kMsgHashes;
}
bool tagged(uint8_t to, uint32_t type, const void* data, size_t bytes, bool bulk) {
    Bytes body;
    if (scoped(type)) {
        const auto id = g.lockstep ? g.lockstep->generation(to) : 0;
        if (!id) return false;
        Writer w(body);
        w.u64(id);
        if (bytes) w.bytes(data, bytes);
        data = body.data();
        bytes = body.size();
    }
    const bool ok = bulk ? g.session->send_block(to, type, data, bytes)
                         : g.session->send(to, Channel::kReliable, type, data, bytes);
    return sent(ok, to, type, bytes);
}
bool reliable(uint8_t to, uint32_t type, const void* data, size_t bytes) {
    return tagged(to, type, data, bytes, false);
}
bool announce_rules() {
    bool ok = true;
    for (const auto& p : g.session->roster().players)
        if (!p.local_index && p.member != kHostMember && !reliable(p.member, kMsgRules, &online::desired, 1)) ok = false;
    return ok;
}
bool block(uint8_t to, uint32_t type, const void* data, size_t bytes) {
    return tagged(to, type, data, bytes, true);
}

void fail(const std::string& why) {
    // (said in the log: a resync's apply failed in silence on Batalia, 21/12, and only "the game joined is over" showed)
    std::printf("[net] game frame %llu: failed: %s\n", g.game_frame, why.c_str());
    std::fflush(stdout);
    g.phase = Phase::kFailed;
    g.message = why;
    say(NetWord::kFailed);
}

const char* phase_name(Phase p);

// the play's lead: the session's host, or in a room its host (F4b). The guests' messages go to it; it serves the state
bool lead() { return g.room != 0 ? g.session->member() == g.room_host : g.session->is_host(); }
// The session's rules (session_fix.h): which fixes a Co-op play runs, the ones every machine in it has. A guest offers its
// own as its play starts (kMsgFixOffer); the host, at the start and at each join, gives every guest that offered the set
// for that tick (kMsgFixes, before the state, on the same reliable channel: here before the tick's join is), and every
// machine takes it at that tick. A guest that offered nothing (0.9.0) counts as none: from its join on, the released
// behaviour on every machine. Free mode (Shared): a room's host serves its room, a guest perhaps, so the session's host
// passes every offer on to every guest (kMsgFixTable) and a room's host gives its room's set at each join as the session's
// host does; alone (no room) a machine runs its own; a newcomer to a room runs none until the room's host gives it some
std::map<uint8_t, uint32_t> g_fix_offers;  // (the host: each guest's offer)
struct FixesAt {
    bool set = false;
    uint32_t tick = 0, mask = 0;
} g_fixes_at;
uint32_t fixes_mine() { return kSessionFixesAll; }
void fixes_say(uint32_t tick, uint32_t mask) {
    for (const SessionFixInfo& f : kSessionFixes) {
        const int i = static_cast<int>(&f - kSessionFixes);
        std::printf("[net] tick %u: session rules: %s %s\n", tick, f.id, (mask >> i & 1u) != 0 ? "agreed" : "not agreed");
    }
    std::fflush(stdout);
}
// the host: the set for a play of the members in `members` (and the host), given to those that offered, from `tick` on
void fixes_give(uint32_t tick, const std::vector<uint8_t>& members, uint32_t cap = ~0u) {
    uint32_t mask = fixes_mine() & cap;
    for (uint8_t m : members) {
        const auto it = g_fix_offers.find(m);
        mask &= it != g_fix_offers.end() ? it->second : 0u;
    }
    uint8_t body[8];
    put_le(body, tick);
    put_le(body + 4, mask);
    for (uint8_t m : members)
        if (g_fix_offers.count(m) != 0) (void)g.session->send(m, Channel::kReliable, kMsgFixes, body, sizeof body);
    g_fixes_at = {true, tick, mask};
}
// free mode, the session's host: a guest's offer passed on to the other guests, and the others' (its own too) to it
void fixes_table_send(uint8_t from) {
    auto entry = [](uint8_t m, uint32_t mask) {
        Bytes b;
        b.push_back(m);
        append_le(b, mask);
        return b;
    };
    const Bytes theirs = entry(from, g_fix_offers[from]);
    for (const SessionPlayer& p : g.session->roster().players)
        if (p.local_index == 0 && p.member != kHostMember && p.member != from)
            (void)g.session->send(p.member, Channel::kReliable, kMsgFixTable, theirs.data(), theirs.size());
    Bytes own = entry(kHostMember, fixes_mine());
    (void)g.session->send(from, Channel::kReliable, kMsgFixTable, own.data(), own.size());
    for (const auto& [m, mask] : g_fix_offers)
        if (m != from) {
            const Bytes b = entry(m, mask);
            (void)g.session->send(from, Channel::kReliable, kMsgFixTable, b.data(), b.size());
        }
}
// every machine, at the start of each tick: the set given for this tick taken
void fixes_at(uint32_t tick) {
    if (!g_fixes_at.set || tick < g_fixes_at.tick) return;
    g_fixes_at.set = false;
    // (said on every machine, the host's too, whether or not the set changes: a support log shows each machine's rules)
    g_session_fixes = g_fixes_at.mask;
    fixes_say(tick, g_session_fixes);
    if (!duel::known()) duel::close();
}
// the rules of tick `tick`, those given for it counted before fixes_at takes them
uint32_t fixes_of(uint32_t tick) { return g_fixes_at.set && g_fixes_at.tick <= tick ? g_fixes_at.mask : g_session_fixes; }
// the same rules at a join, before the newcomer's state is taken and before the tick's inputs are read: a duel that they no
// longer allow ends here, as a machine that does not know duels cannot read a state with one in it; and what of the players'
// contexts such a machine does not have leaves them (players_region_ranges)
void fixes_end_duel(uint32_t tick) {
    if (g_fixes_at.set && g_fixes_at.tick <= tick && (g_fixes_at.mask >> static_cast<int>(SessionFix::kDuel) & 1u) == 0) duel::close();
    if (g.driver == NetDriver::kHeroes) players_region_ranges(session_fix_in(SessionFix::kRegionRanges, fixes_of(tick)));
}
// Co-op over the network (Daino, 18/12): each player's pause menu and Vendor are its own and the world goes on, as in a free
// room; what they change reaches every machine as a room's events do, the session's host numbering them (lead) and its
// records carrying the number. The session is the room: every member, one world
bool coop_events() {
    return g.room == 0 && !g.free_mode && !g.independent && g.driver == NetDriver::kHeroes && g.session != nullptr && g.lockstep != nullptr;
}
bool events_on() { return g.room != 0 || coop_events(); }
uint8_t lead_member() { return g.room != 0 ? g.room_host : kHostMember; }
// a message a guest takes from the lead only (in a room, a member of another room or a free machine says nothing to it)
bool from_lead(const SessionEvent& e) { return e.member == lead_member(); }

bool valid_parts(const Bytes& d, const std::vector<uint8_t>* admitted = nullptr) {
    if (d.empty() || d.front() >= kMaxHeroes) return false;
    if (admitted && d.front() != admitted->size()) return false;
    Reader r(d.data() + 1, d.size() - 1);
    bool seen[kMaxHeroes + 1]{};
    for (unsigned i = 0; i < d.front(); ++i) {
        const auto player = r.u8();
        const auto* data = r.take(online::kBytes);
        online::Hero decoded;
        if (!r.ok() || player < 2 || player > kMaxHeroes || seen[player] || !profile::decode(data, decoded)) return false;
        seen[player] = true;
        // The departed member may already be absent from the live roster
        // while the leader's withdrawal is still in flight. Validate the
        // incumbent's staged body against the slot event for this fence.
        if (admitted) {
            if (std::none_of(admitted->begin(), admitted->end(), [&](auto slot) { return hero_of_slot(slot) == player; })) return false;
        } else {
            const auto& roster = g.session->roster().players;
            if (std::none_of(roster.begin(), roster.end(), [&](const auto& p) { return hero_of_slot(p.slot) == player; })) return false;
        }
        const auto n = r.u32();
        if (n > r.left()) return false;
        r.take(n);
    }
    return r.ok() && !r.left();
}

// A parts body: u8 count, then per part u8 player, profile, u32 size, the part; each given to its player here
void take_parts_body(const std::vector<uint8_t>& d) {
    if (d.empty()) return;
    size_t at = 1;
    for (unsigned k = 0; k < d[0]; ++k) {
        if (at + online::kBytes + 5 > d.size()) return fail("truncated joining profile");
        const int player = d[at++];
        if (player < 2 || !profile::apply(player, d.data() + at)) return fail("invalid joining profile");
        at += online::kBytes;
        uint32_t size = 0;
        get_le_into(size, d.data() + at);
        at += 4;
        if (size > d.size() - at) return fail("truncated joining inventory");
        if (size) players_set_part(player, std::vector<uint8_t>(d.begin() + at, d.begin() + at + size));
        at += size;
    }
}

// F8 (docs/multiplayer-modes.md 7b): the end of the game told here, once a session. A machine in a room hands it to
// the room's tick (its host numbers it as an action; the others wait for that); alone, the credits at the next frame in
// play (net_game_frame). The machines of the finale's own room are in their credits already (their world's)
void ending_take(uint8_t by) {
    if (g.ending_seen) return;
    g.ending_seen = true;
    g.ending_by = by;
    std::printf("[free] game frame %llu: member %u's game ended (the finale's credits)%s\n", g.game_frame, static_cast<unsigned>(by),
                g.room != 0 ? (lead() ? ": to the room's tick" : ": the room's host gives the tick") : "");
    std::fflush(stdout);
    if (g.room != 0) {
        if (lead()) g.actions.push_back(ProgressEvent{kEndingAction, by, 0});
        return;
    }
    g.ending_pending = by != g.session->member();
}
// the finale's credits about to start on this machine (g_finale_credits_hook, on the game's thread in its frame): every
// other machine told (a guest through the host). Each machine of the finale's room calls it: the first one counts
void finale_credits_locked() {
    if (!g.free_mode || g.independent || g.session == nullptr || g.ending_seen) return;
    const uint8_t me = g.session->member();
    g.ending_seen = true;
    g.ending_by = me;
    std::printf("[free] game frame %llu: this machine's game ended (the finale's credits): every other machine told\n", g.game_frame);
    std::fflush(stdout);
    if (g.session->is_host()) reliable(kAllMembers, kMsgEnding, &me, 1);
    else reliable(kHostMember, kMsgEnding, &me, 1);
}
void finale_credits() {
    std::lock_guard<std::mutex> lock(g.mutex);
    finale_credits_locked();
}

// F8 part 2 (docs/multiplayer-modes.md 15.8): Challenge Mode begins the campaign again for everyone, so the session's
// progress begins again too: a new Progress (empty; a guest's asks the host's again), the map's shadow cleared, and
// nothing recorded until this machine has loaded its new game and is in play (its old bytes are not the new campaign's)
void progress_restart_locked() {
    if (!g.progress || g.session == nullptr) return;
    g.progress = std::make_unique<Progress>(*g.session, ProgressConfig{progress_kinds()});
    progress_map_reset();
    progress_map_set_replace(false);
    if (!g.progress_hold) {  // (the machine that answered holds from its answer: its load may be under way already)
        g.progress_hold = true;
        g.progress_hold_load = false;
    }
    std::printf("[free] game frame %llu: the session's progress begins again (Challenge Mode): held until the new game is in play\n",
                g.game_frame);
    std::fflush(stdout);
}
const char* end_choice_name(int c) { return c == 1 ? "Challenge Mode" : c == 2 ? "Timewarp" : "none"; }
// the session's answer known here (the host: the first it hears; a guest: the host's). A machine that did not make it
// follows it: alone at once, in a room at the tick (its host adds kEndChoiceAction)
void end_choice_take(uint8_t by, int choice) {
    if (g.end_choice != 0 && !(g.end_made_here && by == g.session->member())) return;
    const bool first = g.end_choice == 0;
    g.end_choice = choice;
    g.end_choice_by = by;
    std::printf("[free] game frame %llu: member %u answered the end menu: %s%s\n", g.game_frame, static_cast<unsigned>(by),
                end_choice_name(choice), g.end_made_here ? " (this machine's answer)" : "");
    std::fflush(stdout);
    if (choice == 1) progress_restart_locked();
    if (g.end_made_here || !first) return;
    if (g.room != 0) {
        if (lead()) g.actions.push_back(ProgressEvent{kEndChoiceAction, static_cast<uint32_t>(choice), by});
        return;
    }
    g.end_forced = choice;
}
// this machine's end menu acted on an answer (g_end_chosen_hook, the game's thread): told to the host, which tells
// everyone. A machine following another's answer acts through the same code: nothing sent again
void end_chosen(int choice) {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (!g.free_mode || g.independent || g.session == nullptr || g.end_choice != 0 || g.end_forced != 0 || g.end_following) return;
    const uint8_t me = g.session->member();
    g.end_made_here = true;
    std::printf("[free] game frame %llu: this machine's end menu answered %s: every other machine told\n", g.game_frame,
                end_choice_name(choice));
    std::fflush(stdout);
    const uint8_t b[2] = {me, static_cast<uint8_t>(choice)};
    if (choice == 1 && g.progress && !g.progress_hold) {  // (its new game's load starts now: held from here)
        g.progress_hold = true;
        g.progress_hold_load = false;
    }
    if (g.session->is_host()) {
        end_choice_take(me, choice);
        reliable(kAllMembers, kMsgEndChoice, b, 2);
    } else {
        reliable(kHostMember, kMsgEndChoice, b, 2);  // (taken here when the host's word comes back)
    }
}
// the end menu's pad word (g_end_choice_hook): a machine's own end menu as the original, until another's answer is
// here; a menu opened for another's answer waits (no buttons) until then. Timewarp is that player's own save read
// again: a machine following it leaves the menu and plays on (15.8)
uint32_t end_choice_pad_locked(uint32_t pressed);
uint32_t end_choice_pad(uint32_t pressed) {
    std::lock_guard<std::mutex> lock(g.mutex);
    // (f8h: Challenge Mode acted on inside a room crashed after the new game's load: the room's extra heroes and its
    // lockstep went on over the new game. An answer met in a room (the room's pad, or another's answer at its tick: the
    // same frame on every machine of the room) ends the room at the next frame boundary; each machine then acts on it
    // alone, as a machine outside a room does)
    if (g.end_deferred != 0 && g.room == 0) {
        const uint32_t p = g.end_deferred;
        g.end_deferred = 0;
        std::printf("[free] game frame %llu: alone now: the end menu acts on the answer met in the room\n", g.game_frame);
        std::fflush(stdout);
        return p;
    }
    if (g.end_deferred != 0) return 0;
    const uint32_t p = end_choice_pad_locked(pressed);
    if (g.room != 0 && p != kEndMenuClose && (p & 0x60u) != 0) {
        g.end_deferred = p;
        if (g.room_end_why.empty()) g.room_end_why = "the end menu answered: each machine acts on it alone";
        std::printf("[free] game frame %llu: the end menu answered in room %u: the room ends first\n", g.game_frame,
                    static_cast<unsigned>(g.room));
        std::fflush(stdout);
        return 0;
    }
    return p;
}
uint32_t end_choice_pad_locked(uint32_t pressed) {
    if (g.end_forced != 0) {
        const int c = g.end_forced;
        g.end_forced = 0;
        g.end_menu_ours = false;
        g.end_following = true;
        std::printf("[free] game frame %llu: the end menu here follows member %u's answer: %s\n", g.game_frame,
                    static_cast<unsigned>(g.end_choice_by), end_choice_name(c));
        std::fflush(stdout);
        return c == 1 ? 0x20u : kEndMenuClose;
    }
    if (g.end_menu_ours) {
        g.end_waiting_at = g.game_frame;
        return 0;
    }
    // (testing: RAC1_FREE_END_CHOICE=challenge|timewarp: this machine's own end menu answers so at its first frame)
    static const int test_choice = [] {
        const char* v = std::getenv("RAC1_FREE_END_CHOICE");
        if (v == nullptr) return 0;
        return std::strcmp(v, "challenge") == 0 ? 1 : std::strcmp(v, "timewarp") == 0 ? 2 : 0;
    }();
    if (test_choice != 0 && !g.end_made_here && g.end_choice == 0) {
        std::printf("[free] game frame %llu: RAC1_FREE_END_CHOICE: the end menu here answers %s\n", g.game_frame,
                    end_choice_name(test_choice));
        std::fflush(stdout);
        return test_choice == 1 ? 0x20u : 0x40u;
    }
    return pressed;
}

// A roster revision also changes when an unrelated machine connects.
// Pin only the two endpoints' slot ownership and their stream generation.
// Each nibble names the local pad on that slot, one-based, or zero.
uint32_t binding(uint8_t member) {
    uint32_t mask = 0;
    for (const auto& p : g.session->roster().players) {
        if (p.slot >= kMaxHeroes) continue;
        if (p.member == member) mask |= (1u + p.local_index) << (4 * p.slot);
        if (p.member == lead_member()) mask |= (1u + p.local_index) << (16 + 4 * p.slot);
    }
    return mask;
}

bool reply(uint8_t to, uint32_t type, uint64_t id, uint32_t at, uint64_t digest = 0);
void withdraw(uint8_t member, uint32_t tick, uint64_t id) {
    for (const auto& [peer, generation] : links.active)
        if (peer != member && !reply(peer, kMsgWithdraw, id, tick, member))
            std::fprintf(stderr, "[net] withdrawal to %u failed at %u\n", peer, tick);
}

// Only the stream leader decides which slot is withdrawn. On an incumbent
// the roster can arrive before either the slot event or the final decision.
void room_let_go(uint8_t member) {
    if (g.lockstep && lead()) {
        if (member == tx.newcomer) tx.barrier.cancel("newcomer departed");
        tx.out.erase(member);
        tx.pins.erase(member);
        tx.barrier.expected.erase(member);
        for (auto& j : g.joins) {
            if (j.member != member || j.done || j.left) continue;
            if (member != tx.newcomer) withdraw(member, j.tick, serial());
            j.left = true;
        }
        g.lockstep->dismiss(member);
        std::erase(g.room_members, member);
    }
    links.active.erase(member);
    links.decision.erase(member);
    links.offered.erase(member);
    links.accepted.erase(member);
    if (g.lockstep) g.lockstep->bind_generation(member, 0);
    g.requests.erase(member);
}

void drop_peer(uint8_t member, const char* why) {
    std::printf("[net] dropping member %u at tick %u (%s)\n", member, g.lockstep->tick(), why);
    if (g.room) {
        if (g.lockstep->generation(member)) reliable(member, kMsgClosing, nullptr, 0);
    } else if (g.session->is_host() && g.lockstep->generation(member)) g.session->kick(member);
    room_let_go(member);
}

// The host: a newcomer whose request was accepted before this machine's level loaded again (the hero lost and the level
// started over, another planet). The request is out of date but the newcomer did nothing wrong, so it is not removed: it is
// told this level, as one refused for its level is (serve_member). It leaves, goes there if it is elsewhere, and its lobby
// joins again by itself, 0.9.2's too; removed only if it is still here after kRefusedGraceUs. A room's newcomer asks again
// by meeting the room again: let go as before
uint32_t planet();
bool send_level_mod(uint8_t to);
bool level_loaded_since(const membership::Offer& o) { return o.level != planet() || o.load != lvd::registry_loads(); }
void turn_back(uint8_t member) {
    if (g.room || !g.session->is_host() || boot_active()) return drop_peer(member, "level loaded again");
    std::printf("[net] member %u sent back to join again at tick %u (this level loaded again meanwhile: level %u)\n", member,
                g.lockstep->tick(), planet());
    std::fflush(stdout);
    uint8_t body[4];
    put_le(body, planet());
    send_level_mod(member);
    reliable(member, kMsgRefuse, body, sizeof body);
    g.refused_at[member] = now_us();
    room_let_go(member);
}

// another member's parts at a tick whose checksums differed: the ones that differ from this machine's, in the log
void parts_compare(uint8_t member, const std::vector<uint8_t>& d, bool reply) {
    uint32_t tick = 0;
    get_le_into(tick, d.data());
    const auto mine = g.parts_kept.find(tick);
    std::string out;
    if (mine == g.parts_kept.end() || (d.size() - 4) / 8 != mine->second.size()) {
        out = " not comparable";
    } else {
        if (reply) {
            std::vector<uint8_t> body(d.size());
            put_le(body.data(), tick);
            for (size_t i = 0; i < mine->second.size(); ++i) put_le(body.data() + 4 + i * 8, mine->second[i]);
            if (!block(member, kMsgPartsReply, body.data(), body.size()))
                std::fprintf(stderr, "[net] diagnostic reply failed tick=%u to=%u\n", tick, member);
        }
        const std::vector<std::string> names = players_sim_part_names();
        for (size_t i = 0; i < mine->second.size(); ++i) {
            uint64_t h = 0;
            get_le_into(h, d.data() + 4 + i * 8);
            if (h != mine->second[i]) out += " " + (i < names.size() ? names[i] : std::to_string(i));
        }
    }
    std::printf("[net] out of sync at tick %u with member %u, the parts that differ:%s\n", tick, static_cast<unsigned>(member),
                out.empty() ? " none" : out.c_str());
    std::fflush(stdout);
}

void enter_playing();
uint32_t planet() { return boot_active() ? kTitleLevel : ee_read<uint32_t>(kLevelWord); }
// a directory entry's level mod's level (info[2..5]; 0: the game's own, or a build before it)
uint32_t presence_mod(const PresenceEntry& x) {
    uint32_t key = 0;
    if (x.info.size() >= 6) get_le_into(key, x.info.data() + 2);
    return key;
}
// (info[6] bit 0: on a level mod's level, and its state cannot be given or taken now: no room with it yet, room_step)
bool presence_mod_busy(const PresenceEntry& x) { return x.info.size() >= 7 && (x.info[6] & 1u) != 0; }
// the level mod's level this machine is on (0: the game's own, or the title)
uint32_t planet_mod() { return boot_active() ? 0 : level_slots_current_key(); }
bool send_level_mod(uint8_t to) {
    const uint32_t key = planet_mod();
    uint8_t body[4];
    put_le(body, key);
    return reliable(to, kMsgLevelMod, body, sizeof body);
}
// the level mod's level member `m` said it is on; 0 when it said none (the game's own level, or a build before kMsgLevelMod)
uint32_t level_mod_of(uint8_t m) {
    const auto it = g_level_mods.find(m);
    return it != g_level_mods.end() ? it->second : 0;
}
// the lead on a level mod's level names one this machine does not have on: said, and the play ends here
bool level_mod_missing(uint32_t mod) {
    if (mod == 0 || !level_slots_id_of_key(mod).empty()) return false;
    fail("the host is on a level mod's level that is not on here");
    return true;
}

// a level mod's running state (mod_state.h) goes with the state being served: the rule as it stands from the transfer's tick on
bool mod_state_given() {
    const uint32_t mask = g_fixes_at.set ? g_fixes_at.mask : g_session_fixes;
    return mod_state_active() && ((mask >> static_cast<int>(SessionFix::kModState) & 1u) != 0 || session_fix(SessionFix::kModState));
}
constexpr uint32_t kModStateBit = 1u << static_cast<int>(SessionFix::kModState);
// member `m` offered the rule. A build before it, a member behind a session's host before it (no table), did not: on a level
// whose mod runs code it cannot stay in the play, its copy of the mod would go its own way
bool mod_state_knows(uint8_t m) {
    const auto it = g_fix_offers.find(m);
    return it != g_fix_offers.end() && (it->second & kModStateBit) != 0;
}
// what a member that comes in waits for before its state can go over, "" nothing (said once a reason)
bool mod_state_hold(const char* who) {
    static std::string said;
    const char* why = mod_state_wait(true);
    // (the others flew here with this machine and have not its state yet, mod_state_members: them first)
    if (why[0] == 0 && mod_state_active() && !g_mod_state_shared && !links.active.empty()) why = "the players that flew here";
    if (why[0] != 0 && said != why) std::printf("[net] game frame %llu: %s waits for the level mod: %s\n", g.game_frame, who, why), std::fflush(stdout);
    said = why;
    return why[0] != 0;
}
// the same for members whose request is in already: each held frozen, so told that the wait goes on (its own watchdog is 60 s,
// a wave can be longer)
bool mod_state_hold_requests(const char* who) {
    if (!mod_state_hold(who)) return false;
    static uint64_t next = 0;
    if (const uint64_t t = now_us(); t >= next) {
        next = t + 2'000'000;
        for (const auto& [m, request] : g.requests)
            if (!links.active.count(static_cast<uint8_t>(m)) && mod_state_knows(static_cast<uint8_t>(m)))
                (void)reliable(static_cast<uint8_t>(m), kMsgModWait, nullptr, 0);
    }
    return true;
}

void begin_transfer(uint32_t tick) {
    tx = {};
    tx.barrier.id = serial();
    tx.barrier.tick = tick;
    tx.progress = tx.since = now_us();
}
void backup_install() {
    tx.prior_hash = state_hash();
    tx.prior_joined = g.joined_play;
    tx.prior_cursor = g.seq_applied;
    tx.prior_clock = g.clock_base;
    tx.prior_card = mc_net_image();
    tx.prior_sound = snd989_iop_net_table();
    if (g.driver == NetDriver::kHeroes) tx.prior_players = players_net_state();
    tx.prior_mods = mod_state_take();
    tx.prior_mods_shared = g_mod_state_shared;
    tx.installed = true;
}
#if defined(__WIIU__)
bool g_state_taken = false;  // (net_play_state_taken)
#endif
void discard_transfer() {
    if (tx.installed && tx.barrier.decision != membership::Decision::commit) {
        std::printf("[net] reverting transfer before tick %u (%s)\n", tx.barrier.tick, tx.barrier.reason.c_str());
        g_mod_state_shared = tx.prior_mods_shared;
        // Joining profiles and sound on continuing peers are staged
        // until commit, so withdrawing a slot needs no destructive reset.
        if (tx.newcomer != kNoMember) {
            std::printf("[net] prior RAM and virtual card restored=%d\n",
                        int(state_hash() == tx.prior_hash && mc_net_image() == tx.prior_card));
            tx = {};
            return;
        }
        rac1::gs::memory_join();
        if (tx.journal_live) {
            if (g.last_tick < 0 && g.driver == NetDriver::kHeroes) {
                players_go_alone(1);
                if (g.phase == Phase::kPlaying) g.phase = Phase::kGuestWait;
            }
            tx.journal.swap(state_source(false));
            mrpw::scene_begin_update();
            mrp_scene_begin_frame();  // (as in guest_apply)
#if defined(__WIIU__)
            g_state_taken = false;
#endif
        }
        if (!tx.prior_card.empty() && !mc_net_mount(tx.prior_card)) fail("cannot restore the previous virtual card");
        if (!tx.prior_players.empty() && !players_set_net_state(tx.prior_players)) fail("cannot restore the previous players");
        if (!tx.prior_sound.empty() && !snd989_iop_net_reset(tx.prior_sound).empty()) fail("cannot restore the previous sound table");
        if (tx.mods_put)
            if (const auto why = mod_state_put(tx.prior_mods); !why.empty()) fail("cannot restore the level mod's state: " + why);
        g.joined_play = tx.prior_joined;
        const bool restored = state_hash() == tx.prior_hash && mc_net_image() == tx.prior_card;
        std::printf("[net] prior RAM and virtual card restored=%d\n", int(restored));
        if (!restored) fail("cannot restore confirmed baseline");
        g.seq_applied = tx.prior_cursor;
        g.clock_base = tx.prior_clock;
    }
    tx = {};
}
bool send_window(uint8_t to, TransferWindow& window) {
    return window.pump([&](size_t offset, const uint8_t* src, size_t n) {
        Bytes b;
        Writer w(b);
        w.u64(tx.barrier.id);
        w.u64(tx.barrier.expected.at(to));
        w.u32(static_cast<uint32_t>(window.bytes.size()));
        w.u32(static_cast<uint32_t>(offset));
        w.bytes(src, n);
        return block(to, kMsgSlice, b.data(), b.size());
    });
}
bool prepare(uint8_t to, membership::Manifest& m) {
    m.tick = tx.barrier.tick;
    m.binding = binding(to);
    tx.pins[to] = {g.lockstep->generation(to), now_us(), m.binding};
    m.level = planet();
    m.cursor = g.seq_applied;
    auto& window = tx.out[to];
    window.bytes = m.encode();
    tx.barrier.expected[to] = membership::digest(window.bytes);
    return send_window(to, window);
}
bool reply(uint8_t to, uint32_t type, uint64_t id, uint32_t at, uint64_t digest) {
    Bytes b;
    Writer w(b);
    w.u64(id);
    w.u32(at);
    w.u64(digest);
    return reliable(to, type, b.data(), b.size());
}
// Process regression gate. Only a headless fixture with an explicit
// stage waits. External tests kill the real process or release it early.
void test_gate(const char* stage) {
    static const char* gate = std::getenv("RAC1_HEADLESS") ? std::getenv("RAC1_NET_TEST_GATE") : nullptr;
    if (!gate || std::strcmp(stage, gate)) return;
    gate = nullptr;
    std::printf("[net-test] gate %s tick=%u\n", stage, g.lockstep->tick());
    std::fflush(stdout);
    const auto until = now_us() + 4'000'000;
    while (now_us() < until) {
        if (auto* f = std::fopen("release.gate", "rb")) {
            std::fclose(f);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

void guest_ready() {
    tx.retry = now_us() + 500'000;
    if (!reply(lead_member(), kMsgReady, tx.barrier.id, tx.barrier.tick, tx.checksum))
        tx.barrier.cancel("ready enqueue failed");
}

// A fresh snapshot is still the pre-join image. Apply only the new
// bindings, identically on the receiving machine and continuing machines.
void install_join(const Bytes& parts) {
    if (g.driver != NetDriver::kHeroes) return;
    Reader r(parts.data(), parts.size());
    const auto count = r.u8();  // valid_parts checked the whole body
    for (unsigned i = 0; i < count; ++i) {
        players_net_rejoin(r.u8());
        r.take(online::kBytes);
        r.take(r.u32());
    }
    take_parts_body(parts);
}

// Runs at the game fence. Neither the keepalive thread nor the transport
// installs bytes. A leader never releases T on an incomplete participant set.
bool decision_step() {
    using membership::Decision;
    auto& b = tx.barrier;
    if (!b.id) return true;
    const auto now = now_us();
    if (g.phase == Phase::kFailed || g.phase == Phase::kEnded || !g.room_end_why.empty()) b.cancel("stream closing");
    size_t bytes = tx.incoming.total;
    for (const auto& peer : tx.out) bytes += peer.second.bytes.size();
    const uint64_t budget = 15'000'000 + (bytes >> 20) * 1'000'000ull;
    if (lead()) {
        std::vector<uint8_t> lost;
        for (const auto& [peer, pin] : tx.pins) {
            const bool waiting = b.expected.count(peer);
            if (pin.generation != g.lockstep->generation(peer) || pin.slots != binding(peer) ||
                (waiting && (now - tx.since > budget || now - pin.progress > 10'000'000)))
                lost.push_back(peer);
        }
        for (auto peer : lost) drop_peer(peer, "participant changed or timed out");
        // A final round trip covers a departure after Ready while other
        // machines were installing. Silence only evicts the missing peer.
        if (b.decision == Decision::pending && b.expected.empty() && !tx.confirming) {
            tx.confirming = true;
            lost.clear();
            for (auto& [peer, pin] : tx.pins) {
                pin.progress = now;
                b.expected[peer] = pin.generation;
                if (!reply(peer, kMsgConfirm, b.id, b.tick)) lost.push_back(peer);
            }
            for (auto peer : lost) drop_peer(peer, "confirmation enqueue failed");
        }
        b.decide(false);
        if (b.decision == Decision::abort && tx.newcomer != kNoMember) {
            const auto member = tx.newcomer;
            withdraw(member, b.tick, b.id);
            if (links.active.count(member)) drop_peer(member, b.reason.c_str());
            for (auto& j : g.joins)
                if (j.tick == b.tick && j.member == member) j.done = true;
            std::printf("[net] withdrew member %u before tick %u (%s)\n", member, b.tick, b.reason.c_str());
            discard_transfer();
            g.wait_since = 0;
            g.lockstep->release();
            return false;
        }
        if (b.decision != Decision::pending) {
            for (const auto& [to, window] : tx.out) {
                if (b.decision == Decision::commit) links.decision[to] = {b.id, b.tick};
                if (!reply(to, b.decision == Decision::commit ? kMsgCommit : kMsgAbort, b.id, b.tick))
                    std::fprintf(stderr, "[net] decision pending retry for %u\n", to);
            }
        }
    } else if (now - tx.since > budget + 10'000'000 || now - tx.progress > 20'000'000) {
        b.cancel("leader deadline");
    } else if (b.decision == Decision::pending) {
        if (!tx.installed) return true;  // receive or advance incumbent to T
        if (now >= tx.retry) guest_ready();
    }
    if (b.decision == Decision::pending) return false;
    if (b.decision == Decision::abort) {
        const auto why = b.reason;
        if (!lead()) reply(lead_member(), kMsgAbort, b.id, b.tick);
        discard_transfer();
        if (g.room) {
            room_end(why.c_str());
            room_end_now(g.game_frame);
        } else fail(why);
        return false;
    }
    if (tx.newcomer != kNoMember) {
        install_join(tx.join_parts);
        if (const auto why = snd989_iop_net_reset(tx.join_sound); !why.empty()) fail(why);
    }
    const bool start = tx.start;
    g.wait_since = 0;
    // A transfer can replace the person behind a reused player number.
    // All participants pass this commit fence before the next record.
    g.trip = {};
    links.last = b.id;
    std::printf("[net] committed transfer %llu before tick %u\n", static_cast<unsigned long long>(b.id), b.tick);
    tx = {};
    if (lead()) {
        if (start) enter_playing();
        else if (g.lockstep->holding()) g.lockstep->release();
    }
    return true;
}

bool transfer_message(const SessionEvent& e) {
    const auto from = e.member;
    Reader r(e.data.data(), e.data.size());
    if (e.type == kMsgLease || e.type == kMsgGrant) {
        const auto nonce = r.u64();
        const auto room = r.u32();
        const auto lease = r.u64();
        if (!g.free_mode || !r.ok() || r.left() || !nonce) return true;
        if (e.type == kMsgLease && g.session->is_host() && room == unsigned(from) + 1 &&
            !g.session->roster().of_member(from).empty())
            reply(from, kMsgGrant, nonce, room, next_lease());
        if (e.type == kMsgGrant && from == kHostMember && room == g.room && nonce == links.lease_request) {
            links.lease_request = 0;
            links.lease = lease;
        }
        return true;
    }
    if (e.type == kMsgProbe) {
        const auto nonce = r.u64();
        const auto level = r.u32();
        if (!nonce || !r.ok() || r.left() || g.session->roster().of_member(from).empty()) return true;
        const bool no_relay = g.room && !g.session->is_host() && from != kHostMember && !g.session->can_relay_block();
        // (a build that names no level mod would be sent to the base level, the game's own, and ask from there for ever)
        // (nor one that does not send a mod's running state: its offer went before this, on the same channel)
        if (((planet_mod() != 0 && g_level_mods.count(from) == 0) || (mod_state_active() && !mod_state_knows(from))) &&
            g.session->is_host() && !g.room) {
            std::printf("[net] member %u removed: this game is on a level mod's level, its version cannot go there\n", static_cast<unsigned>(from));
            std::fflush(stdout);
            g.session->kick(from);
            say(NetWord::kRemovedVersion);
            return true;
        }
        if (!g.lockstep || !lead() || !links.lease || links.issued == 65535 || no_relay ||
            level != planet() || level_mod_of(from) != planet_mod() ||
            (mod_state_active() && !mod_state_knows(from)) || !g.room_end_why.empty() ||
            // (not now, for a wave's own enemies or a section: it plays on alone and asks again, instead of waiting frozen)
            mod_state_hold("a member that asks to join")) {
            send_level_mod(from);
            reply(from, kMsgRetry, nonce, planet());
            return true;
        }
        if (links.active.count(from) || links.accepted.count(from) || nonce <= links.last_nonce[from]) return true;
        links.last_nonce[from] = nonce;
        const membership::Offer offer{nonce, links.lease | ++links.issued, now_us() + 10'000'000, level, binding(from), lvd::registry_loads()};
        links.offered[from] = offer;
        if (!reply(from, kMsgOffer, nonce, offer.binding, offer.generation)) links.offered.erase(from);
        return true;
    }
    if (e.type == kMsgOffer || e.type == kMsgRetry) {
        const auto nonce = r.u64();
        const auto value = r.u32();
        const auto generation = r.u64();
        if (!g.lockstep || lead() || !from_lead(e) || nonce != links.nonce || !nonce || !r.ok() || r.left()) return true;
        links.nonce = 0;
        if (e.type == kMsgRetry || value != binding(g.session->member()) || !generation || now_us() > links.probe_expiry) {
            if (g.room) room_end("room offer expired");
            else {
                uint64_t again = 30;  // (the host on a level mod's level it cannot give now: each ask holds a frame or more, so less often)
                if (e.type == kMsgRetry) {
                    const uint32_t mod = level_mod_of(from);
                    if (level_mod_missing(mod)) return true;
                    // (a lead before kMsgLevelMod says none: only the number counts, as it did)
                    if (value != planet() || (g_level_mods.count(from) != 0 && mod != planet_mod())) travel_to(static_cast<int32_t>(value), mod);
                    else if (mod_state_active()) again = 120, g.waited_quiet = true, say(NetWord::kWaitingQuiet);
                }
                g.phase = Phase::kGuestSend;
                g.send_after = g.game_frame + again;
            }
            return true;
        }
        g.lockstep->bind_generation(from, generation);
        if (!block(from, kMsgHashes, links.request.data(), links.request.size())) fail("hash acceptance failed");
        links.request.clear();
        return true;
    }
    if (e.type < kMsgSlice || e.type > kMsgAbort) return false;
    const uint64_t id = r.u64();
    if (!id || !r.ok()) return true;
    auto& b = tx.barrier;
    if (e.type == kMsgSlice && !lead() && from_lead(e)) {
        if (id <= links.last || (b.id && b.id != id) || tx.installed) return true;
        const auto checksum = r.u64();
        const auto total = r.u32(), offset = r.u32();
        if (!b.id) {
            b.id = id;
            tx.since = now_us();
            tx.checksum = checksum;
        }
        if (!offset && g.phase == Phase::kGuestWait) test_gate(g.last_tick < 0 ? "during" : "repair");
        const auto n = r.left();
        if (!r.ok() || tx.checksum != checksum || !tx.incoming.append(total, offset, r.take(n), n)) {
            b.cancel("invalid transfer chunk");
            return true;
        }
        tx.progress = g.room_heard = now_us();
        if (!reply(from, kMsgAck, id, static_cast<uint32_t>(tx.incoming.bytes.size()))) b.cancel("chunk acknowledgement failed");
        if (!tx.incoming.complete()) return true;
        auto& m = tx.stage;
        if (membership::digest(tx.incoming.bytes) != checksum || !m.decode(tx.incoming.bytes) ||
            m.level != planet() || m.binding != binding(g.session->member()) || m.tick < g.lockstep->tick()) {
            b.cancel("invalid transfer manifest");
            return true;
        }
        tx.incoming.bytes = {};
        b.tick = m.tick;
        if (m.incumbent.empty()) {
            if (g.phase != Phase::kGuestWait || m.tick != g.lockstep->tick()) b.cancel("unexpected baseline");
            else g.phase = Phase::kGuestApply;
        } else {
            Reader join(m.incumbent.data(), m.incumbent.size());
            const auto tick = join.u32(), member = join.u32();
            if (tick != m.tick || member >= kNoMember || g.phase != Phase::kPlaying) b.cancel("unexpected join notice");
            else g.join_bodies[{tick, member}] = std::move(m.incumbent);
        }
        return true;
    }
    const auto at = r.u32();
    const auto digest = r.u64();
    if (!r.ok() || r.left()) return true;
    if (e.type == kMsgWithdraw && !lead() && from_lead(e)) {
        if (id <= links.last || digest >= kNoMember || (b.id && b.id != id)) return true;
        const auto member = static_cast<uint8_t>(digest);
        for (auto& j : g.joins)
            if (j.member == member && j.tick == at) j.done = true;
        links.withdrawn[member] = at;
        g.join_bodies.erase({at, member});
        links.last = id;
        // A staged incumbent has made no live changes. Do not exit the
        // session or acknowledge this as a failed local installation.
        if (b.id == id) tx = {};
        g.wait_since = 0;
        std::printf("[net] withdrew member %u before tick %u (leader decision)\n", member, at);
        return true;
    }
    if (lead() && (e.type == kMsgReady || e.type == kMsgConfirmed) && links.decision.count(from) &&
        links.decision.at(from).id == id && links.decision.at(from).tick == at) {
        reply(from, kMsgCommit, id, at);
        return true;
    }
    if (id != b.id) return true;
    if (lead() && tx.out.count(from)) {
        auto& window = tx.out.at(from);
        if (e.type == kMsgAck && !tx.confirming && b.expected.count(from)) {
            if (at > window.acked) tx.pins.at(from).progress = now_us();
            if (!window.acknowledge(at) || !send_window(from, window)) drop_peer(from, "invalid transfer acknowledgement");
        } else if (e.type == kMsgReady && !tx.confirming && window.acked == window.bytes.size()) {
            const auto it = b.expected.find(from);
            if (it != b.expected.end() && it->second != digest) drop_peer(from, "participant digest mismatch");
            else b.ready(from, id, at, digest);
        } else if (e.type == kMsgConfirmed && tx.confirming) {
            b.ready(from, id, at, g.lockstep->generation(from));
        } else if (e.type == kMsgAbort) drop_peer(from, "participant aborted");
    } else if (!lead() && from_lead(e)) {
        if (e.type == kMsgConfirm && tx.installed && b.tick == at && b.decision == membership::Decision::pending) {
            tx.progress = now_us();
            test_gate("ready");
            if (!reply(from, kMsgConfirmed, id, at)) b.cancel("confirmation failed");
        }
        if (e.type == kMsgCommit && tx.installed && b.tick == at && b.decision == membership::Decision::pending)
            b.decision = membership::Decision::commit;
        if (e.type == kMsgAbort) b.cancel("leader aborted");
    }
    return true;
}

void on_event(SessionEvent e) {
    // (free mode in a room: the session's progress and presence messages come through the room's Lockstep too)
    if (g.free_mode && g.progress && g.progress->on_event(e)) return;
    if (g.free_mode && g.presence && g.presence->on_event(e)) return;
    if (g.chat && g.chat->on_event(e)) return;
#if defined(__WIIU__)
    if (g.screens && screens_take_low(e)) return;
#else
    if (g.screens && g.screens->on_event(e)) return;
#endif
    switch (e.kind) {
        case SessionEvent::Kind::kMessage:
            if (e.type == kMsgClankLook) {
                g.clank.sync_roster(g.session->roster().players);
                if (e.channel == Channel::kReliable && clank_peer(*g.session, e.member) &&
                    clank_look::receive(g.clank.looks, e.data, g.session->roster(), g.session->member(), e.member) &&
                    g.session->is_host()) g.clank.dirty = true;
                break;
            }
            if (scoped(e.type)) {
                if (!g.lockstep || e.data.size() < 8) break;
                Reader r(e.data.data(), e.data.size());
                const uint64_t id = r.u64();
                if (!id) break;
                if (e.type == kMsgHashes && lead() && !links.active.count(e.member)) {
                    const auto it = links.offered.find(e.member);
                    if (it == links.offered.end() || !it->second.accepts(id, now_us(), it->second.level, binding(e.member)) ||
                        g.session->roster().of_member(e.member).empty()) break;
                    if (level_loaded_since(it->second)) {  // (between the offer and its answer)
                        g.lockstep->bind_generation(e.member, id);
                        turn_back(e.member);
                        break;
                    }
                    links.accepted[e.member] = it->second;
                    links.offered.erase(it);
                    g.lockstep->bind_generation(e.member, id);
                }
                if (g.lockstep->generation(e.member) != id) break;
                e.data.erase(e.data.begin(), e.data.begin() + 8);
            }
            if (e.type == kMsgLevelMod) {
                if (e.data.size() >= 4) g_level_mods[e.member] = Reader(e.data.data(), e.data.size()).u32();
                break;
            }
            if (e.type == kMsgModWait) {
                if (from_lead(e) && !lead() && g.phase == Phase::kGuestWait && !tx.barrier.id) {
                    g.wait_since = g.room_heard = now_us();
                    say(NetWord::kWaitingQuiet);
                }
                break;
            }
            if (transfer_message(e)) break;
            if (g.room != 0 && from_lead(e)) g.room_heard = now_us();
            if (e.type == kMsgRules && online::session && g.free_mode && !online::host &&
                e.member == kHostMember && e.data.size() == 1 && e.data[0] < 16) {
                online::desired = e.data[0];
            } else if (e.type == kMsgFixOffer && g.session->is_host() && e.data.size() >= 4) {
                g_fix_offers[e.member] = Reader(e.data.data(), e.data.size()).u32() & kSessionFixesAll;
                std::printf("[net] member %u offers the session fixes %x\n", static_cast<unsigned>(e.member), g_fix_offers[e.member]);
                if (g.free_mode) fixes_table_send(e.member);
            } else if (e.type == kMsgFixTable && g.free_mode && e.member == kHostMember && e.data.size() >= 5) {
                Reader r(e.data.data(), e.data.size());
                const uint8_t m = r.u8();
                g_fix_offers[m] = r.u32() & kSessionFixesAll;
            } else if (e.type == kMsgFixes && !lead() && from_lead(e) && e.data.size() >= 8) {
                Reader r(e.data.data(), e.data.size());
                const uint32_t at = r.u32(), mask = r.u32();
                g_fixes_at = {true, at, mask & fixes_mine()};
            } else if (e.type == kMsgClosing && g.room && from_lead(e)) {
                room_end("room closed by leader");
            } else if (e.type == kMsgRoomGone && g.free_mode) {
                if (g.room != 0 && lead()) room_let_go(e.member);
            } else if ((e.type == kMsgParts2 || e.type == kMsgPartsReply) && e.data.size() >= 4) {
                parts_compare(e.member, e.data, e.type == kMsgParts2);
            } else if (e.type == kMsgHashes && lead()) {
                if (!g.lockstep || !g.room_end_why.empty()) break;
                Reader request(e.data.data(), e.data.size());
                const auto tick = request.u32();
                const auto level = request.u32();
                const auto pages = request.u32();
                if (!request.ok() || level != planet() || pages != ram_pages() + kSprPages ||
                    request.left() < pages * 8ull || (!links.active.count(e.member) && tick != UINT32_MAX)) {
                    if (!links.active.count(e.member) || (tick == g.resync_tick && !tx.barrier.id))
                        drop_peer(e.member, "invalid state request");
                    break;
                }
                if (links.active.count(e.member)) {
                    if (tick != g.resync_tick || tx.barrier.id) break;
                } else {
                    if (tick != UINT32_MAX) break;
                    if (g.phase == Phase::kHostWait) links.active[e.member] = g.lockstep->generation(e.member);
                }
                e.data.erase(e.data.begin(), e.data.begin() + 4);
                g.requests.emplace(e.member, std::move(e.data));
            } else if (e.type == kMsgEnding && g.free_mode && !e.data.empty()) {
                // (the host: a guest's end passed on to every guest, once; every machine: its own credits, F8)
                if (g.session->is_host() && !g.ending_seen) {
                    const uint8_t by = e.data[0];
                    reliable(kAllMembers, kMsgEnding, &by, 1);
                }
                ending_take(e.data[0]);
                if (!g.session->is_host() && e.member == kHostMember) g.ending_by = e.data[0];  // (the host's word: the one who chooses)
            } else if (e.type == kMsgEndChoice && g.free_mode && e.data.size() >= 2 && (e.data[1] == 1 || e.data[1] == 2)) {
                // (F8 part 2: the host takes the first answer it hears and tells every guest; a guest takes the host's)
                if (g.session->is_host()) {
                    if (g.end_choice == 0) {
                        end_choice_take(e.data[0], e.data[1]);
                        reliable(kAllMembers, kMsgEndChoice, e.data.data(), 2);
                    }
                } else if (e.member == kHostMember) {
                    end_choice_take(e.data[0], e.data[1]);
                }
            } else if (e.type == kMsgMode && !g.session->is_host() && !e.data.empty()) {
                g.mode_notice = e.data[0] != 0 ? 2 : 1;
                std::printf("[net] game frame %llu: the host opens its game again in %s mode: this machine joins again\n", g.game_frame,
                            e.data[0] != 0 ? "free" : "together");
                std::fflush(stdout);
            } else if (e.type == kMsgApply && events_on() && !lead() && from_lead(e)) {
                Reader action(e.data.data(), e.data.size());
                const auto seq = action.u64();
                RoomEvent ev;
                ev.kind = action.u16();
                ev.id = action.u32();
                ev.value = action.u64();
                if (!action.ok() || !seq) return fail("truncated room action");
                if (seq <= g.seq_applied || g.room_events.count(seq)) break;
                if (g.room_events.size() >= 48) return fail("room action queue overflow");
                if (ev.kind == kProfileAction) {
                    online::Hero decoded;
                    const auto* data = action.take(online::kBytes);
                    if (!action.ok() || ev.id < 1 || ev.id > kMaxHeroes ||
                        !profile::decode(data, decoded)) return fail("invalid profile action");
                    std::copy_n(data, online::kBytes, ev.profile.begin());
                }
                if (action.left()) return fail("unexpected room action payload");
                g.room_events.emplace(seq, ev);
            } else if (e.type == kMsgProfile && events_on() && lead() && e.data.size() == online::kBytes &&
                       (!g.room || std::find(g.room_members.begin(), g.room_members.end(), e.member) != g.room_members.end())) {
                const int hero = member_player(e.member);
                online::Hero decoded;
                if (hero < 2 || hero > kMaxHeroes || !profile::decode(e.data.data(), decoded)) break;
                RoomEvent ev(ProgressEvent{kProfileAction, static_cast<uint32_t>(hero), 0});
                std::copy_n(e.data.data(), online::kBytes, ev.profile.begin());
                g.actions.push_back(ev);
            } else if (e.type == kMsgAction && events_on() && lead() && e.data.size() >= 14 &&
                       (g.room == 0 || std::find(g.room_members.begin(), g.room_members.end(), e.member) != g.room_members.end())) {
                ProgressEvent ev;
                get_le_into(ev.kind, e.data.data());
                get_le_into(ev.id, e.data.data() + 2);
                get_le_into(ev.value, e.data.data() + 6);
                const int own = member_player(e.member);
                const int of = static_cast<int>(ev.kind == kMenuAction ? ev.value >> 32 : ev.id >> 16);
                if (coop_events() && (ev.kind == kTripOffer || ev.kind == kTripLevelOffer || ev.kind == kTripVote)) {
                    // A remote machine may speak for any of its local pads, never another member.
                    if (of >= 1 && of <= kMaxHeroes && links.active.count(e.member) &&
                        (binding(e.member) & (15u << (4 * slot_of_hero(of))))) g.actions.push_back(ev);
                } else if (ev.kind >= 0x100 && ev.kind <= kCommandAction && of == own) g.actions.push_back(ev);  // (its own player's only)
            } else if (e.type == kMsgResyncOff && !lead() && from_lead(e)) {
                if (e.data.size() != 4 || tx.barrier.id || !g.lockstep) break;
                Reader cancel(e.data.data(), e.data.size());
                const auto at = cancel.u32();
                if (at < g.lockstep->tick()) break;
                links.cancelled_repair = at;
                if (g.phase == Phase::kGuestWait && g.last_tick >= 0 && at == g.lockstep->tick()) g.phase = Phase::kPlaying;
                if (g.resync_tick == at) g.resync_tick = -1;
            } else if (e.type == kMsgRefuse && !lead() && from_lead(e) && e.data.size() >= 4) {
                uint32_t level = 0;
                get_le_into(level, e.data.data());
                if (g.room != 0) {
                    room_end("refused by the room's host");
                    break;
                }
                const uint32_t mod = level_mod_of(e.member);
                if (level_mod_missing(mod)) break;
                if (travel_to(static_cast<int32_t>(level), mod)) {  // (U2: this session left, the lobby joins again once there)
                    g_travel.rejoin = true;
                    g_scene_skip_hook = net_play_travelling;
                    g.leave_now = true;
                    g.message = "the host's game is on level " + std::to_string(level) + ": going there, then joining again";
                    say(NetWord::kGoingToHost, static_cast<int32_t>(level));
                    std::printf("[net] game frame %llu: refused, the host on level %u: going there, then joining again\n", g.game_frame, level);
                    std::fflush(stdout);
                } else {
                    fail("the host is on level " + std::to_string(level) + ": go there first (Levels tab), then start again");
                    say(NetWord::kGoThereFirst, static_cast<int32_t>(level));
                }
            }
            break;
        case SessionEvent::Kind::kMemberJoined:
            g.clank.dirty = true;
            g_fix_offers.erase(e.member);  // (a new machine: only what it offers itself counts)
            g_level_mods.erase(e.member);
            if (tx.barrier.id) {
                std::printf("[net] member %u connected during transfer %llu\n", e.member, static_cast<unsigned long long>(tx.barrier.id));
                std::fflush(stdout);
            }
            if (online::session && online::host && g.free_mode) reliable(e.member, kMsgRules, &online::desired, 1);
            break;
        case SessionEvent::Kind::kMemberLeft:
            for (size_t i = 0; i < g.clank.owners.size(); ++i)
                if (g.clank.owners[i] == e.member) g.clank.looks[i].clear();
            g.clank.dirty = true;
            g_fix_offers.erase(e.member);  // (its number may come back as another machine's, with its own offer or none)
            g_level_mods.erase(e.member);
            g.message = "member " + std::to_string(e.member) + " left (its players now idle)";
            std::printf("[net] game frame %llu: member %u left (%s%s%s)\n", g.game_frame, static_cast<unsigned>(e.member),
                        reason_name(e.reason), e.detail.empty() ? "" : ": ", e.detail.c_str());
            std::fflush(stdout);
            if (g.session->is_host() && g.room == 0 && g.phase == Phase::kHostWait && g.guests > 0) --g.guests;
            if (g.room != 0 && e.member == g.room_host) {  // (F4c re-forms the room; for now this machine goes on alone)
                room_end("the room's host left the session");
                break;
            }
            room_let_go(e.member);
            links.last_nonce.erase(e.member);
            g.refused_at.erase(e.member);
            break;
        case SessionEvent::Kind::kEnded:
            if (g.mode_notice != 0) {  // (the host's change of mode, G4b: this machine joins its game again)
                g.message = std::string("the host switched to ") + (g.mode_notice == 2 ? "free" : "together") + " mode; joining again";
                say(NetWord::kModeChanged);
                g.word_arg = g.mode_notice;
                std::printf("[net] game frame %llu: the session ended for this machine (the host's change of mode)\n", g.game_frame);
                std::fflush(stdout);
                g.phase = Phase::kEnded;
                break;
            }
            g_end_reason = static_cast<int>(e.reason);
            g.message = (g.phase == Phase::kGuestSend || g.phase == Phase::kGuestWait) && e.reason == Reason::kKicked
                            ? std::string("the host removed this machine at the start: every machine must be on the host's level")
                            : std::string("the session ended: ") + reason_name(e.reason) + "; the game goes on offline";
            say((g.phase == Phase::kGuestSend || g.phase == Phase::kGuestWait) && e.reason == Reason::kKicked ? NetWord::kRemovedAtStart
                                                                                                         : NetWord::kSessionEnded);
            std::printf("[net] game frame %llu: the session ended for this machine (%s%s%s) in phase '%s'\n", g.game_frame,
                        reason_name(e.reason), e.detail.empty() ? "" : ": ", e.detail.c_str(), phase_name(g.phase));
            std::fflush(stdout);
            g.phase = Phase::kEnded;
            break;
        default: break;
    }
}

// testing: RAC1_NET_RING=[ov:]<addr> keeps one EE word after each tick (the last 4096 ticks, with the game frame and mode);
// a tick named out of sync prints the 120 ticks up to it, on every machine told: two machines' lines side by side give the
// tick the word first differed, whenever the parting comes (multi-hero-n.md 14.11)
struct RingEntry {
    uint32_t tick = 0, value = 0;
    uint32_t start = 0;            // (the word just before the tick's game frame: a change between ticks shows as start != the
    uint32_t start_tick = ~0u;     // last tick's value, multi-hero-n.md 14.13)
    int32_t mode = 0;
    unsigned long long frame = 0;
};
RingEntry g_ring[4096];
bool ring_on(uint32_t& addr) {
    static bool read = false, ov = false, on = false;
    static uint32_t lo = 0;
    if (!read) {
        read = true;
        const char* e = std::getenv("RAC1_NET_RING");
        if (e != nullptr && std::strncmp(e, "ov:", 3) == 0) ov = true, e += 3;
        if (e != nullptr && *e != 0) on = true, lo = static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) & 0x01ffffffu;
    }
    if (!on) return false;
    addr = ov ? ovl_xlate_data(lo) & 0x01ffffffu : lo;
    return addr != 0 && addr + 4 <= ee_ram_size();
}
void ring_at_tick(uint32_t tick) {
    uint32_t a = 0;
    if (!ring_on(a)) return;
    RingEntry& r = g_ring[tick % 4096];
    r.tick = tick;
    std::memcpy(&r.value, ee_get_ram_base() + a, 4);
    r.mode = ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u));
    r.frame = g.game_frame;
}
// just before tick `tick`'s game frame (after its records are applied)
// The game's IOP (989snd: the sounds still playing, the voices free) steps once a vsync, on the game's thread; its replies
// reach the game (a sound's end frees its slot, a play without a free voice gets no handle, a moby's +0x7d). Two
// machines' games stay the same only if each game frame sees the same number of vsyncs: each game frame of a net game
// with another count is logged (the first 20; tick, vsyncs; the count of such frames at the session's end)
uint64_t g_vsyncs_last = 0;
uint32_t g_vsyncs_tick = ~0u;
unsigned long long g_vsyncs_odd = 0;
// testing: RAC1_NET_IOP_TRACE=<from>-<to>: the game's IOP traced (snd989_iop_net_trace), printed at the start of each tick
// in the range: "[net] tick N iop:" and what the IOP was given and did since the start of tick N-1 (its game frame and
// vsync): two machines' lines are the same while their IOPs are (multi-hero-n.md 14.23)
}  // namespace
}  // namespace rac1::mp
namespace rac1 { extern std::string* g_sound_start_trace; }
namespace rac1::mp {
namespace {
void iop_trace_at(uint32_t tick) {
    static int on = -1;
    static uint32_t from = 0, to = 0;
    if (on < 0) {
        const char* e = std::getenv("RAC1_NET_IOP_TRACE");
        on = e != nullptr && std::strchr(e, '-') != nullptr ? 1 : 0;
        if (on != 0) {
            from = static_cast<uint32_t>(std::strtoul(e, nullptr, 10));
            to = static_cast<uint32_t>(std::strtoul(std::strchr(e, '-') + 1, nullptr, 10));
        }
    }
    if (on == 0) return;
    static bool tracing = false;
    static std::string starts;
    if (!tracing && tick + 1 >= from && tick <= to) snd989_iop_net_trace(true), tracing = true, g_sound_start_trace = &starts;
    if (!tracing) return;
    const std::string t = snd989_iop_net_trace_take();
    if (tick >= from + 1 && tick <= to + 1) std::printf("[net] tick %u iop:%s\n", tick - 1, t.c_str());
    if (tick >= from + 1 && tick <= to + 1 && !starts.empty()) std::printf("[net] tick %u starts:%s\n", tick - 1, starts.c_str());
    starts.clear();
    if (tick > to) snd989_iop_net_trace(false), tracing = false, on = 0, g_sound_start_trace = nullptr;
}

void vsyncs_check(uint32_t tick) {
    const uint64_t v = host_vsyncs();
    if (g_vsyncs_tick != ~0u && tick == g_vsyncs_tick + 1 && v - g_vsyncs_last != 1 && ++g_vsyncs_odd <= 20)
        std::printf("[net] tick %u: %llu vsyncs in the game frame before it (%llu)\n", tick - 1,
                    static_cast<unsigned long long>(v - g_vsyncs_last), g_vsyncs_odd);
    g_vsyncs_last = v;
    g_vsyncs_tick = tick;
}

// testing (RAC1_NET_DUMP_ON_DESYNC, multi-hero-n.md 14.19): the sound block at an out-of-sync tick, by field (sound_slots.h's
// SoundState / SoundSlot), so two machines' lines show which field parts: the state words, then each slot not free
// (i:state/flags handle def sound index volume pitch_bend moby emitter ring blocked-sum pos.xyz offset.xyz, words in hex)
void sound_block_print(uint32_t tick, const std::vector<uint8_t>& b) {
    if (b.size() < 0xd90) return;
    auto w = [&](size_t o) {
        uint32_t v;
        std::memcpy(&v, b.data() + o, 4);
        return v;
    };
    std::printf("[net] tick %u: sound block: ring %u busy %u groups", tick, w(0x40), w(0x44));
    for (int i = 0; i < 6; ++i) std::printf(" %d", static_cast<int32_t>(w(0x48 + 4 * i)));
    std::printf(" reverb %08x %08x %08x ignore %08x cams", w(0x60), w(0x64), w(0x68), w(0x6c));
    for (size_t o = 0; o < 0x40; o += 4) std::printf(" %08x", w(o));
    for (int i = 0; i < 30; ++i) {
        const size_t o = 0x70 + static_cast<size_t>(i) * 0x70;
        const uint8_t state = b[o + 4];
        if (state == 0 && w(o) == 0) continue;
        uint32_t sum = 0;
        for (size_t k = 0; k < 0x24; ++k) sum += b[o + 0x44 + k];
        std::printf(" |%d:%u/%02x h%08x d%08x s%04x i%d v%d pb%u m%08x e%08x r%u b%u p%08x,%08x,%08x o%08x,%08x,%08x", i, state,
                    b[o + 5], w(o), w(o + 8), w(o + 0xc) & 0xffff, static_cast<int16_t>(w(o + 0xc) >> 16),
                    static_cast<int32_t>(w(o + 0x10)), w(o + 0x14), w(o + 0x18), w(o + 0x1c), w(o + 0x40), sum, w(o + 0x20),
                    w(o + 0x24), w(o + 0x28), w(o + 0x30), w(o + 0x34), w(o + 0x38));
    }
    std::printf("\n");
}

void ring_at_start(uint32_t tick) {
    uint32_t a = 0;
    if (!ring_on(a)) return;
    RingEntry& r = g_ring[tick % 4096];
    r.start_tick = tick;
    std::memcpy(&r.start, ee_get_ram_base() + a, 4);
}
void ring_print(uint32_t tick) {
    uint32_t a = 0;
    if (!ring_on(a)) return;
    std::printf("[net] ring %06x up to tick %u:", a, tick);
    for (uint32_t t = tick >= 119 ? tick - 119 : 0; t <= tick; ++t) {
        const RingEntry& r = g_ring[t % 4096];
        if (r.tick != t) continue;
        if (r.start_tick == t) std::printf(" %u:%08x>%08x/%llu/%d", t, r.start, r.value, r.frame, r.mode);
        else std::printf(" %u:%08x/%llu/%d", t, r.value, r.frame, r.mode);
    }
    std::printf("\n");
    if (g.driver == NetDriver::kHeroes) players_print_queries(tick >= 79 ? tick - 79 : 0, tick);
}

void pump_locked() {
    if (g.phase == Phase::kFree && !g.lockstep) {  // (free: the session's events, progress's own taken by it)
        g.last_pump_us = now_us();  // (the keepalive thread pumps the session when the game does not: a load, run f4c3)
        g.kept_alive = 0;
        g.session->update(now_us());
        SessionEvent e;
        while (g.session->poll(e))
            if (!(g.progress && g.progress->on_event(e)) && !(g.presence && g.presence->on_event(e))) on_event(e);
        if (g.progress) g.progress->update(now_us());
        if (g.presence) g.presence->update(now_us());
        if (g.chat) g.chat->update(now_us());
        screens_update_locked();
        chat_archive_update_locked(now_us());
        return;
    }
    if (!g.lockstep || g.phase == Phase::kOff || g.phase == Phase::kEnded) return;
    if (g.chat) g.chat->update(now_us());
    screens_update_locked();
    chat_archive_update_locked(now_us());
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
    for (auto r = g.refused_at.begin(); r != g.refused_at.end();) {  // (U2: a newcomer refused for its level, still here)
        if (t - r->second < kRefusedGraceUs) {
            ++r;
            continue;
        }
        g.session->kick(r->first);
        r = g.refused_at.erase(r);
    }
    g.lockstep->update(t);
    SessionEvent e;
    while (g.lockstep && g.lockstep->poll(e)) on_event(e);
    if (g.free_mode) {  // (a room in free mode: the session's progress and presence go on)
        if (g.progress) g.progress->update(t);
        if (g.presence) g.presence->update(t);
    }
    if (!g.lockstep) return;  // (room_end in an event: alone again)
    // A guest leading a Shared room receives the replacement roster,
    // sometimes without a separate member-left event.
    if (g.room && !g.session->ended()) {
        const auto& roster = g.session->roster();
        if (roster.of_member(g.room_host).empty()) room_end("leader missing from roster");
        if (lead()) {
            const auto prior = g.room_members;
            for (auto m : prior)
                if (m != g.room_host && roster.of_member(m).empty()) room_let_go(m);
        }
    }
    if (lead()) {
        // A transport may stay alive without ever returning a valid state
        // request. Reclaim that offer without binding it to a running slot.
        for (auto it = links.offered.begin(); it != links.offered.end();) {
            const auto [member, offer] = *it++;
            if (t <= offer.expiry) continue;
            if (g.session->is_host() && !g.room && binding(member) == offer.binding) g.session->kick(member);
            room_let_go(member);
        }
    }
    // Only one new binding at a time. Queue accepted requests behind a
    // repair or another admission without exposing a second partial roster.
    // (and not in a cutscene or a movie, game modes 2 and 1. A newcomer admitted in a scene got a state whose dialog stream
    // the transfer's sound reset had stopped: its cutscene waited for it, in mode 2 while the others played on, and the room
    // parted at the scene's end, 4 players on the 23/12, ticks 1380 / 1740 / 1920. It waits out the scene; the host's repair
    // stays. Not transfer_quiet's whole wait: a dialog stream in play held a newcomer out until it gave up)
    // The state served is the join tick's, a few ticks behind this frame: a scene that ended here still ran there, so the
    // last scene or movie frame must be 2 s past (the world's frame counter, 0x15f5cc)
    const int32_t game_mode = ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u));
    const uint32_t world_frame = ee_read<uint32_t>(ovl_xlate_data(0x0015f5ccu));
    static uint32_t s_scene_frame = 0;
    if (game_mode == 2 || game_mode == 1) s_scene_frame = world_frame;
    const bool scene_past = world_frame - s_scene_frame > 120u;
    if (lead() && g.phase == Phase::kPlaying && g.drop_in && !tx.barrier.id && scene_past &&
        g.resync_tick < 0 && !g.lockstep->holding() && g.room_end_why.empty() &&
        std::none_of(g.joins.begin(), g.joins.end(), [](const auto& j) { return !j.done; })) {
        for (const auto& [key, request] : g.requests) {
            const auto m = static_cast<uint8_t>(key);
            if (links.active.count(m)) continue;
            const auto offer = links.accepted.find(m);
            if (offer == links.accepted.end() || offer->second.generation != g.lockstep->generation(m) ||
                offer->second.binding != binding(m)) {
                // Expiry was checked on acceptance, before this request
                // could be queued behind a different peer's transfer.
                drop_peer(m, "accepted slot changed");
                break;
            }
            if (level_loaded_since(offer->second)) {
                turn_back(m);
                break;
            }
            // (a level mod's state goes with the game's: a wave's own classes, a section, waited out before it comes in)
            if (mod_state_active() && mod_state_knows(m) && mod_state_hold_requests("a member that joins")) continue;
            links.accepted.erase(m);
            if (!g.lockstep->admit(m)) {
                drop_peer(m, "cannot bind offered slots");
                break;
            }
            links.active[m] = g.lockstep->generation(m);
            if (g.room) g.room_members.push_back(m);
            break;
        }
    }
    SlotEvent se;
    while (g.lockstep->poll_slot_event(se)) {
        // (this machine's own join: its state comes from the host, nothing to do at the tick)
        if (se.member == g.session->member()) continue;
        if (!lead() && links.withdrawn.count(se.member) && links.withdrawn.at(se.member) == se.tick) continue;
        if (lead() && !links.active.count(se.member)) {
            withdraw(se.member, se.tick, serial());
            if (g.lockstep->holding()) g.lockstep->release();
            continue;
        }
        std::printf("[net] game frame %llu: member %u joins the running game at tick %u (%zu players)\n", g.game_frame,
                    static_cast<unsigned>(se.member), se.tick, se.slots.size());
        std::fflush(stdout);
        Play::Join j;
        j.tick = se.tick;
        j.member = se.member;
        j.slots = se.slots;
        g.joins.push_back(std::move(j));
    }
    uint32_t tick = 0;
    uint8_t member = 0;
    while (g.lockstep->poll_desync(tick, member)) {
        ++g.desyncs;
        g.last_desync = "tick " + std::to_string(tick) + ", member " + std::to_string(member);
        if (auto k = g.kept.find(tick); k != g.kept.end() && dump_on_desync() != nullptr && !k->second.bytes.empty()) {
            const std::string path = std::string(dump_on_desync()) + std::to_string(tick) + ".mobys";
            if (FILE* f = std::fopen(path.c_str(), "wb")) {
                std::fwrite(&k->second.first, 4, 1, f);
                std::fwrite(k->second.bytes.data(), 1, k->second.bytes.size(), f);
                std::fclose(f);
                std::printf("[net] tick %u: the moby records (from 0x%08x, %zu bytes) written to %s\n", tick, k->second.first,
                            k->second.bytes.size(), path.c_str());
            }
            k->second.bytes.clear();  // (once)
            if (!k->second.sound.empty()) {
                const std::string sp = std::string(dump_on_desync()) + std::to_string(tick) + ".sound";
                if (FILE* f = std::fopen(sp.c_str(), "wb")) {
                    std::fwrite(k->second.sound.data(), 1, k->second.sound.size(), f);
                    std::fclose(f);
                }
                sound_block_print(tick, k->second.sound);
                std::printf("[net] tick %u: game IOP: %s\n", tick, k->second.iop.c_str());
                k->second.sound.clear();
            }
        }
        ring_print(tick);
        const auto mine = g.reported.find(tick);
        std::printf("[net] out of sync: %s (this machine reported %016llx)\n", g.last_desync.c_str(),
                    mine == g.reported.end() ? 0ull : static_cast<unsigned long long>(mine->second));
        if (g.driver == NetDriver::kHeroes) players_log_parts("out of sync", tick);
        if (const auto k = g.parts_kept.find(tick); k != g.parts_kept.end() && g.session != nullptr) {
            // (both ways: whoever saw it sends its own to the other, and a host's guests' logs name them too)
            std::vector<uint8_t> body(4 + k->second.size() * 8);
            put_le(body.data(), tick);
            for (size_t i = 0; i < k->second.size(); ++i) put_le(body.data() + 4 + i * 8, k->second[i]);
            const uint8_t to = member == g.session->member() ? lead_member() : member;
            if (to != g.session->member() && !block(to, kMsgParts2, body.data(), body.size()))
                std::fprintf(stderr, "[net] diagnostic block failed tick=%u to=%u bytes=%zu\n", tick, to, body.size());
        }
        std::fflush(stdout);
        static const bool off = std::getenv("RAC1_NET_RESYNC") != nullptr && std::strcmp(std::getenv("RAC1_NET_RESYNC"), "0") == 0;
        if (lead() && !off) g.resync_want = true;  // (resync_step: at the next tick it can)
    }
}

// the guest, at a frame boundary: its pages' hashes to the host
// this machine's player with heroes: its first slot's hero (the lead slot's: player 1, F4a)
int my_player() {
    const std::vector<uint8_t>& mine = g.lockstep->local_slots();
    return mine.empty() ? 1 : hero_of_slot(mine[0]);
}
// a member's player (its first local player's slot's hero), 0 when it has none
int member_player(uint32_t member) {
    for (const SessionPlayer& p : g.session->roster().players)
        if (p.member == member && p.local_index == 0) return hero_of_slot(p.slot);
    return 0;
}

// The state goes over before the frame's own render_view_projection_undo (orig_main.cpp): until it, this machine's drawing
// has the projection widened for its window in EE memory. A host served its widened one, and a guest whose own widened bytes
// were others (another place in the fog, another window) then left them in place, for good: its players' view blocks parted
// from the first tick, again after every resync (Linux host and Windows laptop, 15/12: multi-hero-n.md 26). So the game's
// own projection first, on both sides, before the pages are hashed, served and taken
void projection_home() {
    if (const size_t n = render_view_projection_undo(); n != 0)
        std::printf("[net] game frame %llu: the game's own projection back before the state goes over (%zu runs)\n", g.game_frame, n);
}
uint64_t profiles_hash() {
    uint64_t hash = kStateHashSeed;
    for (uint8_t b : profile::confirmed()) hash = state_hash_step(hash, b);
    return hash;
}

#if defined(__WIIU__)
// Whether the machine whose state this one is to have sends its copy of the level's render assets with it (serve_member): one up to 0.9.2, which knows no
// shared screens either; a room's host that is not the session's says nothing of itself here
bool lead_sends_assets() {
    if (lead_member() != kHostMember) return true;
    for (const PeerId p : g.session->endpoint().peers())
        if (const Negotiation* const n = g.session->endpoint().negotiation(p)) return n->version_of(kCapabilityScreen) == 0;
    return true;
}
#endif
void guest_send_hashes() {
    projection_home();
#if defined(__WIIU__)
    if (lead_sends_assets()) wiiu_join_pages(planet());
#endif
    std::vector<uint8_t> body(4);
    const uint32_t level = boot_active() ? kTitleLevel : ee_read<uint32_t>(kLevelWord);  // (the title: in no game, U2)
    put_le(body.data(), level);
    state_page_hashes(state_source(false), body);  // (flushed; u32 n, the pages' hashes: the engine's, 9.23)
    if (g.driver == NetDriver::kHeroes) {
        // (M3: the guest brings its own player part, its game's weapons, ammo, bolts and health, after the hashes; the
        // host and the guest both give it to player 2, who is placed after the transfer: docs/multi-hero.md 14)
        if (g.last_tick < 0) {
            const size_t count = g.lockstep->local_slots().size();
            body.push_back(static_cast<uint8_t>(count));
            for (size_t i = 0; i < count; ++i) {
                body.resize(body.size() + online::kBytes);
                profile::encode(body.data() + body.size() - online::kBytes, i);
            }
            profile::published();
            // (Daino, 26/12: a newcomer's hero is at the planet's start with full health; one that was playing on this planet
            // in this session already keeps its place, which goes with its part: players.cpp arrive())
            const uint64_t loads = lvd::registry_loads();
            const auto part = players_own_part_joining(g.free_mode && (loads != g.loads_at_start || loads == g.loads_at_room_end));
            players_set_part(my_player(), part);
            body.insert(body.end(), part.begin(), part.end());
            if (std::getenv("RAC1_HEADLESS") && std::getenv("RAC1_NET_TEST_BAD_PART")) body.pop_back();
        } else {
            // Repair checks confirmed state only. Never resend an owner's
            // pending edit or import their inventory as a new player.
            append_le(body, profiles_hash());
        }
    }
    Bytes request;
    append_le(request, g.last_tick < 0 ? UINT32_MAX : g.lockstep->tick());
    request.insert(request.end(), body.begin(), body.end());
    if (g.last_tick < 0) {
        links.request = std::move(request);
        links.nonce = serial();
        links.probe_expiry = now_us() + 10'000'000;
        Bytes probe;
        append_le(probe, links.nonce);
        append_le(probe, level);
        if (!send_level_mod(lead_member()) || !reliable(lead_member(), kMsgProbe, probe.data(), probe.size())) return fail("room probe failed");
    } else if (!block(lead_member(), kMsgHashes, request.data(), request.size())) return fail("repair request failed");
    {
        g.phase = Phase::kGuestWait;
        g.room_heard = now_us();
        std::printf("[net] game frame %llu: the state's hashes sent to the host (%zu bytes)\n", g.game_frame, body.size());
        std::fflush(stdout);
    }
}

// testing: RAC1_NET_IOP_DESCRIBE=<from>-<to>[/<every>] or <tick>[,<tick>...]: the game IOP's description (the sim hash's
// "iop" part, snd989_iop_describe: its tick, handlers, voices and streams) after each of those ticks, on stdout as
// "[net] iop after tick N: ...": the same moment on every machine, to compare two machines' logs line by line
void iop_describe_at(uint32_t tick) {
    static bool read = false;
    static std::vector<uint32_t> ticks;
    static uint32_t from = 1, to = 0, every = 1;
    if (!read) {
        read = true;
        if (const char* e = std::getenv("RAC1_NET_IOP_DESCRIBE"); e != nullptr && *e != 0) {
            const std::string v = e;
            if (const size_t dash = v.find('-'); dash != std::string::npos) {
                from = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
                to = static_cast<uint32_t>(std::strtoul(v.c_str() + dash + 1, nullptr, 10));
                if (const size_t sl = v.find('/'); sl != std::string::npos) every = std::max(1ul, std::strtoul(v.c_str() + sl + 1, nullptr, 10));
            } else {
                for (size_t at = 0; at < v.size();) {
                    ticks.push_back(static_cast<uint32_t>(std::strtoul(v.c_str() + at, nullptr, 10)));
                    const size_t comma = v.find(',', at);
                    if (comma == std::string::npos) break;
                    at = comma + 1;
                }
            }
        }
    }
    const bool in_range = from <= to && tick >= from && tick <= to && (tick - from) % every == 0;
    if (!in_range && std::find(ticks.begin(), ticks.end(), tick) == ticks.end()) return;
    std::printf("[net] iop after tick %u: %s\n", tick, snd989_iop_describe().c_str());
    std::fflush(stdout);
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
    static uint32_t at = 0, size = 0, lines = 0, from = 0, lo = 0;
    static bool ov = false;
    static uint64_t last = 0;
    if (!read) {
        read = true;
        // (`ov:<addr>:<size>`: an overlay address, translated on each level, multi-hero-n.md 14.10; RAC1_NET_WATCH_FROM=<tick>:
        // nothing before that tick, so the 400 lines go to the window that matters)
        if (const char* f = std::getenv("RAC1_NET_WATCH_FROM")) from = static_cast<uint32_t>(std::strtoul(f, nullptr, 10));
        const char* e = std::getenv("RAC1_NET_WATCH");
        if (e != nullptr && std::strncmp(e, "ov:", 3) == 0) ov = true, e += 3;
        if (e != nullptr && std::strchr(e, ':') != nullptr) {
            lo = static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) & 0x01ffffffu;
            at = lo;
            size = static_cast<uint32_t>(std::strtoul(std::strchr(e, ':') + 1, nullptr, 0));
            if (at + size > ee_ram_size()) size = 0;
        }
    }
    if (size == 0 || lines >= 400 || tick < from) return;
    if (ov) at = ovl_xlate_data(lo) & 0x01ffffffu;
    if (at == 0 || at + size > ee_ram_size()) return;
    sim_state::flush();
    const uint8_t* b = ee_get_ram_base() + at;
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i = 0; i < size; ++i) h = (h ^ b[i]) * 1099511628211ull;
    if (h == last && tick % 600 != 0) return;
    last = h;
    ++lines;
    const auto rd = [](uint32_t a) { return ee_read<uint32_t>(ovl_xlate_data(a)); };
    uint32_t v = 0;
    std::memcpy(&v, b, std::min<uint32_t>(size, 4));
    std::printf("[net] watch %06x+%x tick %u (game frame %llu): hash %016llx, first word %08x, mode %d, mobys %06x..%06x spawned %06x, pvars %06x\n",
                at, size, tick, g.game_frame, static_cast<unsigned long long>(h), v, static_cast<int32_t>(rd(0x0015f5c4u)),
                rd(0x0015ffd8u), rd(0x0015ffe0u), rd(0x0015ffdcu), rd(0x0015ffe8u));
}

// testing: RAC1_NET_PARTS=<from>-<to> logs the two heroes' sim hash by part (players_log_parts) at each checksum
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

// a join's phase does not time out while this machine is still on its way to the host's level (the trip's own limit,
// kTravelLimitUs, is net_game_frame's lobby_since): the phase's 60 s count from the arrival
bool travelling() { return g_travel.level >= 0 && g_travel.quiet < kTravelQuietFrames; }

// U2, before each game frame (the place RAC1_GOTO asks its change, orig_main.cpp): toward the host's level. On the title
// screen the boot's skip to it (the debug menu's); in play, once quiet (no cutscene, no dialog stream: mode 0), the game's
// own level change (0x24d430 then 0x28eeb0, the Levels tab's), once. Then it counts the quiet frames there
void travel_step(unsigned long long game_frame) {
    if (g_travel.level < 0 || ee_thread_suspended()) return;
    g_travel.frame = game_frame;
    const int32_t level = g_travel.level;
    // (a level mod's level: chosen before the change, as the ship's row and RAC1_GOTO do, or its base level loads; the game's own
    // chosen too, or a machine on a level mod's level going to that level's base would load the mod's again)
    const auto choose = [] {
        if (g_travel.mod != 0) level_slots_choose_id(level_slots_id_of_key(g_travel.mod));
        else level_slots_choose_own();
    };
    if (boot_active()) {
        if (!g_travel.asked) {
            g_travel.asked = true;
            choose();
            boot_skip_to(level);
            std::printf("[net] game frame %llu: from the title to the host's level %d\n", game_frame, level);
            std::fflush(stdout);
        }
        return;
    }
    const bool left = ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) != 0;  // (the level left: its exit under way)
    if (ee_read<int32_t>(kLevelWord) == level && planet_mod() == g_travel.mod && !left) {
        g_travel.quiet = transfer_quiet() ? g_travel.quiet + 1 : 0;
        if (g_travel.quiet == kTravelQuietFrames) {
            std::printf("[net] game frame %llu: on the host's level %d, quiet\n", game_frame, level);
            std::fflush(stdout);
        }
        return;
    }
    g_travel.quiet = 0;
    if (g_travel.asked || left || !transfer_quiet()) return;
    g_travel.asked = true;
    std::printf("[net] game frame %llu: going to the host's level %d (from %d)\n", game_frame, level, ee_read<int32_t>(kLevelWord));
    std::fflush(stdout);
    choose();
    level_change_request(0, level);
    level_exit_to(level);
}
bool travel_there() { return g_travel.level >= 0 && g_travel.quiet >= kTravelQuietFrames; }
// a host's answer naming its level: go there (true), or not (travel off, or no such level: the title screen's too). `mod`: a level
// mod's level on it (level_slots_current_key), 0 the game's own
bool travel_to(int32_t level, uint32_t mod) {
    if (!travel_on() || !membership::level_exists(level)) return false;
    if (g_travel.level != level || g_travel.mod != mod) g_travel = Travel{level, mod};
    return true;
}

// every machine, at the frame boundary the game starts together (the transfer done): tick 0 is the next frame here.
// Two heroes turn player 2 on now, not at the start: the host may play on alone before the transfer (waiting for its
// guests or a quiet frame), and player 2's context is not in the transferred state, so both machines place it at the
// same tick from the same memory
// The game's own settings bytes of the session (net_lobby.cpp settings_of: driver, drop-in, Advanced off, independent,
// synced): the roster carries them in the lobby's envelope (version 1, flags, then the game's), which
// rac::net::LobbyModel::game_settings strips; the same rule here. Read raw, byte 2 was the envelope's game byte 0 (the
// driver), so a guest took every enhancement off (f7g on 759d311: 1.02 fix 7 and the scene skip on the host only)
std::vector<uint8_t> game_settings_of(const rac::net::Roster& r) {
    const std::vector<uint8_t>& s = r.settings;
    if (s.size() < 2 || s[0] != 1) return s;
    return std::vector<uint8_t>(s.begin() + 2, s.end());
}

bool controls_state_set(const std::vector<uint8_t>& b);  // (below)

void lead_locals(std::vector<uint8_t>& parts);
void enter_playing() {
    g.phase = Phase::kPlaying;
    say(NetWord::kNone);  // (the waits are over)
    // (a level load while playing clears the spawned mobys' pvars: what was there before differs between machines that
    // drew different views, docs/multi-hero.md 48)
    g_level_load_clear_spawn_pvars = true;
    if (g.card_mounted && !g.session->is_host()) g.joined_play = true;
    if (g.last_tick >= 0)
        std::printf("[net] game frame %llu: the host's state taken again after tick %lld\n", g.game_frame, static_cast<long long>(g.last_tick)), ++g.resyncs;
    else std::printf("[net] tick 0 is this machine's game frame %llu\n", g.game_frame + 1);
    std::fflush(stdout);
    if (!lead()) ee_t1_set(0x2580);  // (as the host at serving_now: the timer 1 alike from the state's frame boundary)
    if (g.driver == NetDriver::kHeroes) {
        players_net(my_player(), std::min<int>(static_cast<int>(g.lockstep->slot_count()), kMaxHeroes), g.drop_in);
        players_scene_play(events_on());
        std::vector<int> mine;  // (this machine's local players, N6: two or more in split screen)
        for (uint8_t slot : g.lockstep->local_slots())
            if (hero_of_slot(slot) <= kMaxHeroes) mine.push_back(hero_of_slot(slot));
        players_net_split(mine);
        players_region_ranges(session_fix_in(SessionFix::kRegionRanges, fixes_of(g.lockstep->tick())));  // (the state is read by it)
        // (a newcomer, drop-in: the extra players as the host had them at the join's tick, docs/multi-hero-n.md 14)
        const bool snapshot = !g.heroes_state.empty();
        if (snapshot) {
            if (!players_set_net_state(g.heroes_state)) return fail("the host's players' state is not understood");
            g.heroes_state.clear();
        } else if (!g.controls_state.empty()) {  // (the first start: the host's controls state, as a newcomer's comes in hero snapshot)
            if (!controls_state_set(g.controls_state)) return fail("the host's controls state is not understood");
        }
        g.controls_state.clear();
        if (lead() && g.last_tick < 0 && g.drop_in) {
            std::vector<uint8_t> unused{0};
            lead_locals(unused);
        }
        profile::playing(my_player(), snapshot);
        online::applied = online::read_rules();
        if (!lead() && !g.free_mode) online::desired = online::applied;
    }
    progress_map_state_taken();  // (the levels' rows came with the state: no one's new facts here, docs/world.md)
    // (drop-in, a host that started alone: the console clock fixed from now too, for a machine joining later)
    if (g.drop_in && lead() && g.clock_base == 0)
        g.clock_base = static_cast<uint64_t>(g_host_clock_fixed != 0 ? g_host_clock_fixed : std::time(nullptr));
}

// what the host sends a guest at a frame boundary (the start's transfer, or a newcomer's at its join's tick)
// the controls' state outside EE memory (advanced.cpp's, quick_rings.cpp's), as control snapshot carries it
std::vector<uint8_t> controls_state_now() {
    std::vector<uint8_t> out, a, q;
    advanced_heroes_state(a);
    quick_rings_heroes_state(q);
    auto word = [&out](uint32_t v) { for (int k = 0; k < 4; ++k) out.push_back(static_cast<uint8_t>(v >> (8 * k))); };
    word(static_cast<uint32_t>(a.size()));
    out.insert(out.end(), a.begin(), a.end());
    word(static_cast<uint32_t>(q.size()));
    out.insert(out.end(), q.begin(), q.end());
    return out;
}
bool controls_state_set(const std::vector<uint8_t>& b) {
    auto word = [&b](size_t at) { return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24; };
    if (b.size() < 4) return false;
    const uint32_t na = word(0);
    if (b.size() < 8ull + na) return false;
    const uint32_t nq = word(4 + na);
    if (b.size() != 8ull + na + nq) return false;
    return advanced_heroes_set_state(b.data() + 4, na) && quick_rings_heroes_set_state(b.data() + 8 + na, nq);
}

struct Serving {
    uint32_t level = 0;
    uint32_t n = 0;          // pages: RAM, then the scratchpad
    uint64_t hash = 0;       // the state's, after the modules' flush
    std::vector<uint8_t> sound, card, parts, heroes, controls, mods;
};
Serving serving_now() {
    projection_home();
    // (the EE's timer 1 is the host program's, not EE memory: it counts the vsyncs since the main loop's last reset,
    // and overlay_frame adds it to 0x15ed40 and makes the frame's length 0x15f5d4 of it. Not sent with the state, so
    // the host and its guest set it alike at the state's frame boundary (enter_playing): run s3 control on c76c345
    // parted at tick 0 in 0x15ed40, the guest's timer one blocking wait ahead). Set to one vsync (0x2580), what a frame
    // boundary normally holds (the main loop's reset, then its own vsync), so the host's own frame is as it would be
    ee_t1_set(0x2580);
    Serving s;
    sim_state::flush();
    s.level = ee_read<uint32_t>(kLevelWord);
    s.n = ram_pages() + kSprPages;
    s.hash = state_hash();
    // (the game's IOP's banks: every machine's IOP reset to the same state at this frame, after the transfer; the IOP's
    // history is not in EE memory, and a guest that came here by another path would read other answers from it)
    s.sound = snd989_iop_net_table();
    // (the memory card: its contents answer the game's card calls, whose results are the simulation's)
    s.card = mc_net_image();
    s.parts.assign(1, 0);
    if (mod_state_given()) {
        s.mods = mod_state_take();
        std::printf("[net] the level mod's state: %zu bytes\n", s.mods.size());
    }
    g_mod_state_shared = !s.mods.empty();
    return s;
}
// Only the roster can assign a joining profile to a hero. Secondary local pads
// have profiles too, but share the machine's single initial inventory part.
void add_part(int hero, const uint8_t* data, const std::vector<uint8_t>& part, std::vector<uint8_t>& parts) {
    if (tx.newcomer == kNoMember) {
        if (!profile::apply(hero, data)) return fail("invalid profile on admission");
        if (!part.empty()) players_set_part(hero, part);
    }
    parts.push_back(static_cast<uint8_t>(hero));
    parts.insert(parts.end(), data, data + online::kBytes);
    append_le(parts, static_cast<uint32_t>(part.size()));
    parts.insert(parts.end(), part.begin(), part.end());
    ++parts[0];
}

bool take_part(const std::vector<uint8_t>& req, uint32_t n, uint32_t member, std::vector<uint8_t>& parts) {
    size_t at = 8 + static_cast<size_t>(n) * 8;
    if (req.size() <= at) return false;
    const unsigned count = req[at++];
    const size_t end = at + count * online::kBytes;
    if (!count || count > kMaxHeroes || req.size() < end) return false;
    const auto& roster = g.session->roster().players;
    unsigned expected = 0;
    for (const auto& p : roster) {
        if (p.member != member) continue;
        online::Hero decoded;
        if (p.local_index >= count || !profile::decode(req.data() + at + p.local_index * online::kBytes, decoded)) return false;
        ++expected;
    }
    if (expected != count) return false;
    for (const auto& p : roster) {
        if (p.member != member) continue;
        const int hero = hero_of_slot(p.slot);
        if (hero < 2 || hero > kMaxHeroes) continue;
        std::vector<uint8_t> part;
        if (!p.local_index) {
            part.assign(req.begin() + end, req.end());
            if (!players_part_valid(part)) return false;
        }
        add_part(hero, req.data() + at + p.local_index * online::kBytes, part, parts);
    }
    return true;
}

void lead_locals(std::vector<uint8_t>& parts) {
    const auto& slots = g.lockstep->local_slots();
    for (size_t i = 1; i < slots.size(); ++i) {
        uint8_t bytes[online::kBytes];
        profile::encode(bytes, i);
        add_part(hero_of_slot(slots[i]), bytes, {}, parts);
    }
}
enum class Served { kServed, kRefused };
// one guest's request answered: the pages it lacks, the card, the parts (heroes), the clock and the digest. `retry`: another
// level may be asked again later (the start); a newcomer is refused at once (the game is held for it meanwhile)
// (testing: RAC1_PACK_GUESTS=0, a room's state between guests raw as before)
bool pack_guests_off() {
    static const bool off = std::getenv("RAC1_PACK_GUESTS") != nullptr && std::strcmp(std::getenv("RAC1_PACK_GUESTS"), "0") == 0;
    return off;
}
Served serve_member(uint8_t member, const std::vector<uint8_t>& req, const Serving& s, bool retry) {
    uint32_t their_level = 0, their_n = 0;
    if (req.size() >= 8) {
        get_le_into(their_level, req.data());
        get_le_into(their_n, req.data() + 4);
    }
    // (not the same level, or the transfer could not be sent: that guest is removed, and told why when it can be: the
    // kick closes the connection at once, so the refusal may not arrive; its tab then says it was removed)
    // (a newcomer refused only for its level, docs/multiplayer-menus.md U2: not kicked at once, so the refusal naming the
    // level arrives; it leaves by itself to go there, and is kicked only if still here after kRefusedGraceUs)
    const bool level_only = their_level != s.level && their_n == s.n && !retry;
    auto refuse = [&] {
        uint8_t body[4];
        put_le(body, s.level);
        send_level_mod(member);
        reliable(member, kMsgRefuse, body, sizeof body);
        if (level_only) g.refused_at[member] = now_us();
        else if (g.session->is_host() && !g.room) g.session->kick(member);
        g.message = "member " + std::to_string(member) + " removed: on level " + std::to_string(their_level) + ", this game on " +
                    std::to_string(s.level) + " (or its transfer failed)";
        say(NetWord::kRemovedPlayer, static_cast<int32_t>(their_level));
        return Served::kRefused;
    };
    const size_t hashes_end = 8 + static_cast<size_t>(s.n) * 8;
    const bool tail_ok = g.driver == NetDriver::kHeroes ? req.size() >= hashes_end : req.size() == hashes_end;
    if (their_level != s.level || their_n != s.n || !tail_ok) return refuse();
    const StateSource src = state_source(false);  // (the engine's page state, 9.23)
    std::vector<uint32_t> differ = state_pages_differing(src, req.data() + 8, s.n);
    // (not the host's copy of the level's render assets, host_layout.h's CORE to the end of TEX_HEAP's textures: each machine makes it from its
    // disc when the level loads, and it is no part of the game's state. A Wii U draws from other files and has none there: a PC sent it all)
    constexpr uint32_t kTexturesEnd = 0x03c00000;
    std::erase_if(differ, [](uint32_t p) { return p >= host_layout::CORE / kPage && p < kTexturesEnd / kPage; });
    membership::Manifest m;
    const bool packed = g.session->is_host() || member == kHostMember ? g.session->state_pack_with(member)
                                                                      : g.session->state_pack_with(kHostMember) && !pack_guests_off();
    size_t bytes = 0;
    for (size_t at = 0; at < differ.size(); at += kPagesPerBlock) {
        m.pages.push_back(packed ? state_pages_block_packed(src, differ, at, kPagesPerBlock)
                                 : state_pages_block(src, differ, at, kPagesPerBlock));
        bytes += m.pages.back().size();
    }
    const auto sent = static_cast<uint32_t>(differ.size());
    m.count = sent;
    m.hash = s.hash;
    m.clock = g.clock_base;
    m.card = s.card;
    m.sound = s.sound;
    if (g.driver == NetDriver::kHeroes) m.parts = s.parts;
    m.heroes = s.heroes;
    m.controls = s.controls;
    m.mods = s.mods;  // (empty unless every member agreed the rule)
    if (!prepare(member, m)) return refuse();
    room_send_pending(member);
    g.pages_moved += sent;
    std::printf("[net] member %u: %u pages in %zu KB (%s)\n", static_cast<unsigned>(member), sent, bytes / 1024, packed ? "packed" : "raw");
#if defined(__WIIU__)
    // (where they are, per MB of the EE's memory: a state much larger than usual names the part that differs)
    std::map<uint32_t, uint32_t> per_mb;
    for (uint32_t p : differ) ++per_mb[p / ((1u << 20) / kPage)];
    std::string where;
    for (const auto& [mb, k] : per_mb) where += " " + std::to_string(mb) + ":" + std::to_string(k);
    std::printf("[net] member %u: the pages per MB:%s\n", static_cast<unsigned>(member), where.c_str());
#endif
    return Served::kServed;
}

// the host, at a frame boundary, once every guest asked: the pages each lacks
void host_serve() {
    if (!g.guests) return enter_playing();
    for (const auto& [member, req] : g.requests) {
        const auto it = links.accepted.find(member);
        if (it == links.accepted.end() || it->second.binding != binding(member) || g.session->roster().of_member(member).empty()) {
            drop_peer(member, "start membership changed");
            return;
        }
        if (level_loaded_since(it->second)) {  // (this machine played on alone meanwhile: the others at the next frames)
            turn_back(member);
            return;
        }
    }
    links.accepted.clear();
    // (the save the host loaded from the waiting room has its player's volumes in the sound groups; sent as they were, every guest found another
    // state than the host's after its own playing() had put them at the reference level, and was turned away: "final canonical state mismatch")
    if (g.driver == NetDriver::kHeroes) profile::reference_groups();
    if (!g.free_mode) {  // (the session's rules for the play's start, before any state goes)
        std::vector<uint8_t> members;
        for (const auto& [member, req] : g.requests) members.push_back(static_cast<uint8_t>(member));
        fixes_give(g.lockstep->tick(), members);
    }
    begin_transfer(g.lockstep->tick());
    tx.start = true;
    backup_install();
    Serving s = serving_now();
    // (the console clock at tick 0: this machine's, or its fixed one in a headless run)
    g.clock_base = static_cast<uint64_t>(g_host_clock_fixed != 0 ? g_host_clock_fixed : std::time(nullptr));
    // (heroes: each guest's player part, from its request's tail, given to its player here and sent to every guest, so that
    // every machine starts each extra player from the same bytes: docs/multi-hero-n.md 10)
    if (g.driver == NetDriver::kHeroes) {
        lead_locals(s.parts);
        for (auto& [member, req] : g.requests)
            if (!take_part(req, s.n, member, s.parts)) req.clear();  // serve_member refuses this sender
        s.controls = controls_state_now();  // (the first start: the controls' globals as the host has them, 13.3)
    }
    std::vector<uint8_t> refused;
    for (const auto& [member, req] : g.requests) {
        if (serve_member(static_cast<uint8_t>(member), req, s, true) != Served::kServed)
            refused.push_back(member);
    }
    for (auto member : refused) drop_peer(member, "start refused");
    g.requests.clear();
    if (const auto why = snd989_iop_net_reset(s.sound); !why.empty()) tx.barrier.cancel(why);
}
// drop-in, every machine, before the game frame of tick `tick`: each join at that tick done (docs/multi-hero-n.md 14).
// The host serves the newcomer the state as it is now (the stream is held at the join's tick until then), tells the
// other guests, and lets the stream go; a guest waits for the host's word. Every machine then resets its sound driver to
// the host's table, and its newcomer's players start over (players_net_rejoin). false: not yet (the frame held)
bool joins_at(uint32_t tick) {
    for (Play::Join& j : g.joins) {
        if (j.done || j.tick != tick) continue;
        if (lead()) {
            if (j.left) {  // (gone before its state went over: nothing to do, its slots idle)
                j.done = true;
                std::printf("[net] tick %u: member %u left before its join was served\n", tick, static_cast<unsigned>(j.member));
                std::fflush(stdout);
                continue;
            }
            auto req = g.requests.find(j.member);
            if (req == g.requests.end()) {  // (its hashes not here yet: the game held at the tick meanwhile)
                if (!j.waited) {
                    j.waited = true;
                    std::printf("[net] tick %u: held for member %u's state hashes\n", tick, static_cast<unsigned>(j.member));
                    std::fflush(stdout);
                }
                return false;
            }
            if (j.member == 2) test_gate("before");
            {  // (the session's rules from this join on: the newcomer's offer with the play's; a room's too)
                std::vector<uint8_t> members{j.member};
                for (const auto& [member_id, generation] : links.active)
                    if (member_id != j.member) members.push_back(static_cast<uint8_t>(member_id));
                // (never on again within a play: a fix off stays off to its end. But mod-state, no behaviour of the game's:
                // on again with the state that goes over, here when nobody else is in, else at a repair: mod_state_members)
                fixes_give(tick, members, g_session_fixes | (members.size() == 1 ? kModStateBit : 0u));
                fixes_end_duel(tick);
            }
            begin_transfer(tick);
            tx.newcomer = j.member;
            backup_install();
            Serving s = serving_now();
            if (g.driver == NetDriver::kHeroes) {
                if (!take_part(req->second, s.n, j.member, s.parts)) req->second.clear();
                s.heroes = players_net_state();
            }
            const uint64_t t0 = now_us();
            const Served r = serve_member(j.member, req->second, s, false);
            if (r != Served::kServed) {
                tx.barrier.cancel("joining state refused");
                return false;
            }
            g.requests.erase(req);
            std::printf("[net] tick %u: member %u %s (%llu pages, %llu ms; the stream goes on while it travels)\n", tick, static_cast<unsigned>(j.member),
                        r == Served::kServed ? "served its state" : "refused", static_cast<unsigned long long>(g.pages_moved),
                        static_cast<unsigned long long>((now_us() - t0) / 1000));
            std::fflush(stdout);
            // (the other guests: the same tick's work, before the tick is complete)
            std::vector<uint8_t> body(12);
            const uint32_t member = j.member, size = static_cast<uint32_t>(s.sound.size());
            put_le(body.data(), tick);
            put_le(body.data() + 4, member);
            put_le(body.data() + 8, size);
            body.insert(body.end(), s.sound.begin(), s.sound.end());
            body.insert(body.end(), s.parts.begin(), s.parts.end());
            membership::Manifest incumbent;
            incumbent.incumbent = std::move(body);
            for (const auto& [member_id, generation] : links.active) {
                if (member_id != j.member && !prepare(member_id, incumbent)) {
                    tx.barrier.cancel("incumbent transfer failed");
                    return false;
                }
            }
            tx.join_sound = std::move(s.sound);
            tx.join_parts = std::move(s.parts);
            j.done = true;
            return false;
        }
        auto b = g.join_bodies.find({tick, j.member});
        if (b == g.join_bodies.end()) {
            if (!j.waited) {
                j.waited = true;
                std::printf("[net] tick %u: held for the host's word on member %u's join\n", tick, static_cast<unsigned>(j.member));
                std::fflush(stdout);
            }
            return false;
        }
        if (!tx.barrier.id || tx.barrier.tick != tick || tx.stage.cursor != g.seq_applied) {
            fail("join cursor mismatch");
            return false;
        }
        const std::vector<uint8_t>& d = b->second;
        uint32_t size = 0;
        get_le_into(size, d.data() + 8);
        if (12 + static_cast<size_t>(size) > d.size()) {
            fail("the host's join message is short");
            return false;
        }
        const Bytes parts(d.begin() + 12 + size, d.end());
        if (g.driver == NetDriver::kHeroes && !valid_parts(parts, &j.slots)) {
            tx.barrier.cancel("invalid join bindings");
            return false;
        }
        tx.newcomer = j.member;
        tx.join_sound.assign(d.begin() + 12, d.begin() + 12 + size);
        tx.join_parts = parts;
        tx.installed = true;  // validated and waiting for the common decision
        g.join_bodies.erase(b);
        j.done = true;
        guest_ready();
        std::printf("[net] tick %u: member %u's join done here\n", tick, static_cast<unsigned>(j.member));
        std::fflush(stdout);
        return false;
    }
    // (the host: every join at this tick done, the stream goes on; the newcomers' records complete it from here)
    if (lead() && g.lockstep->holding()) g.lockstep->release();
    return true;
}

// Out of sync (docs/multi-hero-n.md 25): a machine's world differs from the host's. The host stops the stream at a tick
// (Lockstep::resync, rac-engine docs/online.md 9.29) and there every guest is given the host's state again, as a drop-in's
// newcomer: its pages' hashes, the pages that differ, the sound driver reset alike on every machine. Asked at the first
// mismatch, at a frame the state may go over at (in play, no dialogue stream: a scene playing at the host is waited out);
// when they keep coming, each waits longer than the one before. Called before the game frame of tick ls.tick(), its
// checksum sent; false: the frame held
// The lead, on a level whose mod runs code: a member that does not know the mod's state is let go (it was in the play before
// the flight here; one that comes in is stopped at its probe), and the rule, off since such a member's join, comes on again
// with a repair, which gives every machine the mod's state. So does a flight here together (g_mod_state_shared). True while
// that repair is needed: asked anew each frame, since a join under way gives the state too
bool mod_state_members() {
    if (!lead() || g.phase != Phase::kPlaying || !mod_state_active() || tx.barrier.id || g.resync_tick >= 0) return false;
    for (const auto& [m, generation] : links.active) {
        if (mod_state_knows(m)) continue;
        std::printf("[net] member %u removed: this level's mod runs code, and its version does not send that code's state\n", static_cast<unsigned>(m));
        std::fflush(stdout);
        drop_peer(m, "no mod-state on a level mod's level");
        say(NetWord::kRemovedVersion);
        return false;  // (links.active changed: the others at the next frame)
    }
    return !links.active.empty() && !g_fixes_at.set && ((g_session_fixes & kModStateBit) == 0 || !g_mod_state_shared);
}
bool resync_step() {
    const bool mods_want = mod_state_members();
    Lockstep& ls = *g.lockstep;
    uint32_t t = 0;
    const uint64_t now = now_us();
    const bool quiet = !boot_active() && !ee_thread_suspended() && ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) == 0 && transfer_quiet();
    const bool joining = std::any_of(g.joins.begin(), g.joins.end(), [](const Play::Join& j) { return !j.done; });
    static bool test_repair = std::getenv("RAC1_HEADLESS") && std::getenv("RAC1_NET_TEST_REPAIR");
    if (test_repair && lead() && !joining && links.active.size() >= 2 && !g.joins.empty() &&
        ls.tick() >= g.joins.back().tick + 70) {
        test_repair = false;
        g.resync_want = true;
    }
    // (nor at a join's own tick, just served: the newcomer is not among a repair's members there, and would wait for its state)
    const bool past_joins = g.joins.empty() || ls.tick() > g.joins.back().tick;
    if (lead() && (g.resync_want || mods_want) && g.resync_tick < 0 && now >= g.resync_next && quiet && mod_state_wait(false)[0] == 0 && !joining &&
        past_joins && g.held_all.empty() && ls.resync()) {
        g.resync_since = now;
        std::printf("[net] game frame %llu: the host gives its state again (last mismatch: %s)\n", g.game_frame,
                    g.last_desync.empty() ? "none" : g.last_desync.c_str());
        std::fflush(stdout);
    }
    while (ls.poll_resync(t))
        if (links.cancelled_repair != t) g.resync_tick = t;
    if (g.resync_tick < 0 || static_cast<int64_t>(ls.tick()) < g.resync_tick || !g.held_all.empty()) return true;
    if (!lead()) {
        g.resync_tick = -1;
        guest_send_hashes();  // (then as a newcomer: kGuestWait, guest_apply; or refused, on another level: it goes there)
        return false;
    }
    auto members = ls.resync_members();
    const bool join_here = std::any_of(g.joins.begin(), g.joins.end(),
                                       [&](const Play::Join& j) { return !j.done && j.tick == ls.tick(); });
    auto go_on = [&] {
        g.resync_tick = -1;
        if (!join_here) ls.release();  // (else joins_at does, once the newcomer is served)
    };
    if (!quiet) {  // (a scene or a dialogue began in the ticks between: later)
        const uint32_t at = ls.tick();
        for (uint8_t m : members) {
            Bytes body;
            append_le(body, at);
            if (!reliable(m, kMsgResyncOff, body.data(), body.size())) drop_peer(m, "repair cancellation failed");
            g.requests.erase(m);
        }
        go_on();
        return true;
    }
    const bool all = std::all_of(members.begin(), members.end(), [](uint8_t m) { return g.requests.count(m) != 0; });
    if (!all && now - g.resync_since < 10'000'000) {
        ++g.stalls;
#if !defined(__WIIU__)  // (net_play_wait_inputs waits, the lock not held)
        std::this_thread::sleep_for(std::chrono::microseconds(500));
#endif
        return false;
    }
    if (!all) {
        std::erase_if(members, [&](uint8_t m) {
            if (g.requests.count(m)) return false;
            drop_peer(m, "missing repair request");
            return true;
        });
    }
    if (mod_state_active() && (g_session_fixes & kModStateBit) == 0 && !g_fixes_at.set && !members.empty() && !join_here &&
        std::all_of(members.begin(), members.end(), mod_state_knows))
        fixes_give(ls.tick(), members, g_session_fixes | kModStateBit);
    begin_transfer(ls.tick());
    backup_install();
    const bool shared_before = g_mod_state_shared;
    for (const auto& f : g.at_resync) f();
    g.at_resync.clear();
    Serving s = serving_now();
    std::vector<uint8_t> with_profiles;
    if (g.driver == NetDriver::kHeroes) s.heroes = players_net_state(false);
    const uint64_t before = g.pages_moved;
    for (uint8_t m : members) {
        auto req = g.requests.find(m);
        if (req == g.requests.end()) continue;  // checked again against the pinned count below
        const size_t end = 8 + static_cast<size_t>(s.n) * 8;
        uint64_t checksum = 0;
        if (req->second.size() == end + 8) get_le_into(checksum, req->second.data() + end);
        if (g.driver == NetDriver::kHeroes && req->second.size() != end + 8) {
            drop_peer(m, "bad repair request length");
            continue;
        }
        const bool changed = g.driver == NetDriver::kHeroes && checksum != profiles_hash();
        if (changed) {
            if (with_profiles.empty()) with_profiles = players_net_state(true);
            s.heroes.swap(with_profiles);
        }
        const auto result = serve_member(m, req->second, s, false);
        if (changed) s.heroes.swap(with_profiles);
        std::printf("[net] repair member=%u profile_bytes=%zu\n", m, changed ? 4 * online::kBytes : size_t{0});
        g.requests.erase(req);
        if (result != Served::kServed) drop_peer(m, "repair transfer refused");
    }
    const auto served = tx.out.size();
    if (const std::string why = snd989_iop_net_reset(s.sound); !why.empty()) {
        fail("the sound's reset: " + why);
        return false;
    }
    g.resync_want = false;
    if (shared_before || !g_mod_state_shared) ++g.resyncs;  // (else the first giving after a flight together: guest_apply)
    const uint64_t done = now_us();
    g.resync_close = g.resync_last != 0 && done - g.resync_last < 60'000'000 ? std::min(g.resync_close + 1, 6u) : 0;
    g.resync_last = done;
    g.resync_next = done + (1'000'000ull << g.resync_close);
    std::printf("[net] tick %u: the host's state given to %zu of %zu guests (%llu pages, %llu ms)\n", ls.tick(), served, members.size(),
                static_cast<unsigned long long>(g.pages_moved - before), static_cast<unsigned long long>((done - g.resync_since) / 1000));
    std::fflush(stdout);
    g.resync_tick = -1;
    return false;
}

// Only the frame thread may swap the validated pages. The journal and
// native state stay alive until a matching final decision.
void guest_apply() {
    auto& m = tx.stage;
    const StateSource src = state_source(false);
    if (!mc_net_validate(m.card) || (!m.heroes.empty() && !players_validate_net_state(m.heroes)) ||
        (g.driver == NetDriver::kHeroes && (!valid_parts(m.parts) || (m.heroes.empty() && m.controls.empty()))))
        return tx.barrier.cancel("invalid card or hero bindings");
    if (!tx.barrier.id || m.binding != binding(g.session->member()) || m.level != planet() || m.tick != g.lockstep->tick() ||
        m.cursor < g.seq_applied || !tx.journal.stage(src.pages, m.pages, m.count))
        return tx.barrier.cancel("invalid baseline or duplicate page");
    projection_home();
    rac1::gs::memory_join();
    backup_install();
    save_system::online_follow(true);
    tx.journal.swap(src);
    tx.journal_live = true;
#if defined(__WIIU__)
    g_state_taken = true;
#endif
    mrpw::scene_begin_update();
    // the mobys noted by the last step too: a picture drawn before the next one read their classes in the memory that has just
    // changed, and an item class held here in one of its two buffers may never have been unpacked there on the host's machine
    mrp_scene_begin_frame();
    g.pages_moved = m.count;
#if defined(__WIIU__)
    if (m.count > 2048) {  // (where they were, per MB of the EE's memory, when there were many: as serve_member says of its own)
        std::map<uint32_t, uint32_t> per_mb;
        for (const auto& [p, page] : tx.journal.pages) ++per_mb[p / ((1u << 20) / kPage)];
        std::string where;
        for (const auto& [mb, k] : per_mb) where += " " + std::to_string(mb) + ":" + std::to_string(k);
        std::printf("[net] the pages taken, per MB:%s\n", where.c_str());
    }
#endif
    if (state_hash() != m.hash) return tx.barrier.cancel("post-import state mismatch");
    if (!mc_net_mount(m.card)) return tx.barrier.cancel("invalid virtual card");
    g.card_mounted = true;
    if (const auto why = snd989_iop_net_reset(m.sound); !why.empty()) return tx.barrier.cancel(why);
    if (!m.mods.empty()) {
        if (const auto why = mod_state_check(m.mods); !why.empty()) return tx.barrier.cancel("the level mod's state does not fit: " + why);
        tx.mods_put = true;
        if (const auto why = mod_state_put(m.mods); !why.empty()) return tx.barrier.cancel("the level mod's state does not fit: " + why);
        std::printf("[net] the level mod's state taken: %zu bytes\n", m.mods.size());
    }
    const bool first_mods = g.last_tick >= 0 && !g_mod_state_shared && !m.mods.empty();
    g_mod_state_shared = !m.mods.empty();
    g.clock_base = m.clock;
    g.seq_applied = m.cursor;
    g.room_events.erase(g.room_events.begin(), g.room_events.upper_bound(m.cursor));
    if (g.driver == NetDriver::kHeroes) {
        if (m.parts.empty()) return tx.barrier.cancel("missing player bindings");
        if (m.heroes.empty()) take_parts_body(m.parts);
        if (g.phase == Phase::kFailed) return;
    }
    const bool newcomer = !m.heroes.empty() && !m.parts.empty() && m.parts.front();
    g.heroes_state = std::move(m.heroes);
    g.controls_state = std::move(m.controls);
    const auto sent_groups = profile::groups_now();  // (a host up to 0.9.2 sends its own volumes at a start from the waiting room: host_serve)
    enter_playing();
    if (g.phase != Phase::kPlaying) return;
    if (first_mods) --g.resyncs;  // (after a flight together: nothing had drifted apart, nothing to say)
    if (newcomer) install_join(m.parts);
    const auto groups = profile::groups_now();
    profile::groups_put(sent_groups);
    const bool as_sent = state_hash() == m.hash;
    profile::groups_put(groups);
    if (!as_sent) return tx.barrier.cancel("final canonical state mismatch");
    test_gate("installed");
    if (std::getenv("RAC1_HEADLESS") && std::getenv("RAC1_NET_TEST_ABORT"))
        return tx.barrier.cancel("injected abort after install");
    guest_ready();
}

const char* phase_name(Phase p);

// a `[net]` line when the phase changes (the scripted runs' log, dev_net_lobby.h RAC1_NET_AUTO)
Phase g_logged = Phase::kOff;
void log_phase(unsigned long long game_frame) {
    if (g.phase == g_logged) return;
    if (g.session) {
        std::printf("[net] build=%s git=%s sim=%s driver=%d member=%u host=%d room=%u lead=%u level=%d tick=%lld record=%zu",
                    RAC1_VERSION, RAC1_GIT_COMMIT, RAC1_SIM_ID, int(g.driver), g.session->member(), g.session->is_host(),
                    unsigned(g.room), lead_member(), ee_read<int32_t>(kLevelWord), static_cast<long long>(g.last_tick), kRecord);
        for (const auto& p : g.session->roster().players)
            std::printf(" member%u.slot%u=hero%d", p.member, p.slot, hero_of_slot(p.slot));
        std::printf("\n");
    }
    // (the time the phase before lasted: a join's hashes, transfer and apply in a player's log, 20.12, the lag of a join)
    static uint64_t s_since = 0;
    const uint64_t t = now_us();
    const unsigned long long took = s_since != 0 && g_logged != Phase::kOff ? (t - s_since) / 1000 : 0;
    s_since = t;
    g_logged = g.phase;
    std::printf("[net] game frame %llu: %s%s%s (pages moved %llu; %llu ms in the phase before)\n", game_frame, phase_name(g.phase),
                g.message.empty() ? "" : ": ", g.message.c_str(), static_cast<unsigned long long>(g.pages_moved), took);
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
        case Phase::kFree: return "free (progress shared, each machine its own game)";
    }
    return "?";
}

}  // namespace

// The keepalive thread (docs/multi-hero.md 29): a window whose present blocks (an occluded window on some compositors),
// a long first-time stall (shaders), or a frame held by the game leaves the network unpumped; after 5 s the peers drop
// each other ("timeout"). While the game has not pumped for 100 ms, this thread updates the Lockstep (the session's
// sends, acks and keepalives; its game events stay queued for the game's own pump), under the same lock.
#if defined(__WIIU__)
// (on core 0, below the sound and above the chain's reader. As a std::thread it is wut's: any core, a third of its time the game thread's,
// which it stopped each time, and turns of 1 ms)
PinnedThread g_keepalive;
#else
std::thread g_keepalive;
#endif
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
// (free mode's session timeouts, runs f4c3/f4d on 7f85fa8: members timed out "heard 500x ms ago" while the session's
// host, alone after the ship's boarding, logged nothing. Every machine now notes, from this thread and so whatever the
// game does, each peer that has sent nothing for a second, and when it is heard again, with what this machine itself
// sent it meanwhile: the silent side shows in the logs of both ends)
struct LinkWatch {
    uint64_t received = 0, sent = 0;  // the counts when they last moved
    uint64_t heard_at = 0;            // when packets_received last moved
    uint64_t sent_at_silence = 0;     // packets_sent when the silence was first noted
    uint64_t logged = 0;              // the last silence line
    bool silent = false;
};
std::map<PeerId, LinkWatch> g_link_watch;
void link_watch(uint64_t t) {
    if (g.session == nullptr || g.phase == Phase::kOff) {
        g_link_watch.clear();
        return;
    }
    Endpoint& ep = g.session->endpoint();
    const std::vector<PeerId> peers = ep.peers();
    for (auto it = g_link_watch.begin(); it != g_link_watch.end();)
        it = std::find(peers.begin(), peers.end(), it->first) == peers.end() ? g_link_watch.erase(it) : std::next(it);
    for (PeerId id : peers) {
        const PeerStats* st = ep.stats(id);
        if (st == nullptr) continue;
        auto [w, fresh] = g_link_watch.try_emplace(id);
        LinkWatch& x = w->second;
        if (fresh || st->packets_received != x.received) {
            if (x.silent) {
                std::printf("[net] game frame %llu, phase '%s': peer %u heard again after %llu ms (this machine sent it %llu "
                            "packets meanwhile, reliable pending %zu)\n", g.game_frame, phase_name(g.phase), static_cast<unsigned>(id),
                            static_cast<unsigned long long>((t - x.heard_at) / 1000),
                            static_cast<unsigned long long>(st->packets_sent - x.sent_at_silence), st->reliable_pending);
                std::fflush(stdout);
            }
            x.received = st->packets_received;
            x.heard_at = t;
            x.silent = false;
            continue;
        }
        if (t - x.heard_at < 1'000'000) continue;
        if (!x.silent) {
            x.silent = true;
            x.sent_at_silence = st->packets_sent;
        }
        if (t - x.logged < 1'000'000) continue;
        x.logged = t;
        std::printf("[net] game frame %llu, phase '%s'%s: peer %u silent for %llu ms (packets received %llu; this machine "
                    "sent it %llu since, reliable pending %zu, resent %llu; game last pumped %llu ms ago, kept alive %llu)\n",
                    g.game_frame, phase_name(g.phase), g.room != 0 ? " in a room" : "", static_cast<unsigned>(id),
                    static_cast<unsigned long long>((t - x.heard_at) / 1000), static_cast<unsigned long long>(st->packets_received),
                    static_cast<unsigned long long>(st->packets_sent - x.sent_at_silence), st->reliable_pending,
                    static_cast<unsigned long long>(st->messages_resent),
                    static_cast<unsigned long long>(g.last_pump_us != 0 && t > g.last_pump_us ? (t - g.last_pump_us) / 1000 : 0),
                    static_cast<unsigned long long>(g.kept_alive));
        std::fflush(stdout);
    }
}
// The game's thread stopped (it pumps the network every frame): its call stack written to the log, once 2 s into the stop
// and again at 10 s (the same frames: stuck there; others: slow). Orxon 22/12: the game stopped 18 s and 54 s, a log
// with no clue where. Linux: SIGURG to the game's thread, glibc's backtrace in the handler (warmed up first); each frame
// "binary(+offset)" for addr2line on the same build
#ifdef RAC1_STALL_STACK
pthread_t g_game_thread{};
std::atomic<bool> g_game_thread_known{false};
std::atomic<int> g_stall_done{0};
void stall_stack_signal(int) {
    void* frames[48];
    const int n = backtrace(frames, 48);
    char head[96];
    const int k = std::snprintf(head, sizeof head, "[stall] thread %ld%s, its stack:\n", static_cast<long>(syscall(SYS_gettid)),
                                pthread_equal(pthread_self(), g_game_thread) ? " (the game's)" : "");
    (void)!write(2, head, static_cast<size_t>(k > 0 ? k : 0));
    backtrace_symbols_fd(frames, n, 2);
    g_stall_done.fetch_add(1);
}
// every thread's stack, one after the other (the game's may wait on another: the drawing's workers, 22/12)
void stall_stack_all() {
    DIR* d = opendir("/proc/self/task");
    if (d == nullptr) return;
    const long self = static_cast<long>(syscall(SYS_gettid));
    while (const dirent* e = readdir(d)) {
        const long tid = std::atol(e->d_name);
        if (tid <= 0 || tid == self) continue;
        const int before = g_stall_done.load();
        if (syscall(SYS_tgkill, static_cast<long>(getpid()), tid, SIGURG) != 0) continue;
        for (int i = 0; i < 100 && g_stall_done.load() == before; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    closedir(d);
}
void stall_stack_note_thread() {
    if (g_game_thread_known.load(std::memory_order_relaxed)) return;
    void* warm[4];
    backtrace(warm, 4);  // (the unwinder's library loaded now, not in the handler)
    struct sigaction sa {};
    sa.sa_handler = stall_stack_signal;
    sa.sa_flags = SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGURG, &sa, nullptr);
    g_game_thread = pthread_self();
    g_game_thread_known.store(true);
}
void stall_stack_check(uint64_t t, uint64_t last_pump) {
    static uint64_t dumped_for = 0;
    static int dumps = 0;
    if (!g_game_thread_known.load() || last_pump == 0) return;
    if (dumped_for != last_pump) dumped_for = last_pump, dumps = 0;
    const uint64_t stopped = t - last_pump;
    if ((dumps == 0 && stopped > 2'000'000) || (dumps == 1 && stopped > 10'000'000)) {
        ++dumps;
        std::printf("[stall] the game's thread stopped for %llu ms: its stack (%d of 2)\n",
                    static_cast<unsigned long long>(stopped / 1000), dumps);
        std::fflush(stdout);
        stall_stack_all();
    }
}
#else
void stall_stack_note_thread() {}
void stall_stack_check(uint64_t, uint64_t) {}
#endif
void keepalive_loop() {
    uint64_t lock_wait_from = 0, lock_logged = 0, pump_logged = 0, link_logged = 0;
    while (!g_keepalive_stop.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::unique_lock<std::mutex> lock(g.mutex, std::try_to_lock);
        uint64_t t = now_us();
        if (!lock.owns_lock()) {
            if (lock_wait_from == 0) lock_wait_from = t;
            if (t - lock_wait_from > 1'000'000 && t - lock_logged > 1'000'000) {
                std::printf("[net] the network lock has been held by the game for %llu ms (game frame %llu)\n",
                             static_cast<unsigned long long>((t - lock_wait_from) / 1000), g.game_frame);
                lock_logged = t;
                std::fflush(stdout);
            }
            continue;
        }
        lock_wait_from = 0;
        link_watch(t);
        // (free mode alone: no lockstep, but the session is still this machine's to keep alive: as the session's host it
        // also passes on the rooms' traffic between its guests; run f4c3 on b765ca8: the host loading a planet went
        // silent, its guests' room timed out, "heard 5005 ms ago")
        if (g.phase == Phase::kFree && g.session && !g.lockstep) {
            if (g.last_pump_us == 0 || t - g.last_pump_us < 100'000) continue;
            g.session->update(t);
            ++g.kept_alive;
            stall_stack_check(t, g.last_pump_us);
            if (t - g.last_pump_us > 1'000'000 && t - pump_logged > 1'000'000) {
                std::printf("[net] the game has not pumped the network for %llu ms (game frame %llu, phase 'free'; kept "
                                     "alive %llu times)\n", static_cast<unsigned long long>((t - g.last_pump_us) / 1000), g.game_frame,
                             static_cast<unsigned long long>(g.kept_alive));
                pump_logged = t;
                std::fflush(stdout);
            }
            continue;
        }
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
        stall_stack_check(t, g.last_pump_us);
        if (t - g.last_pump_us > 1'000'000 && t - pump_logged > 1'000'000) {
            std::printf("[net] the game has not pumped the network for %llu ms (game frame %llu, phase '%s'; kept "
                                 "alive %llu times)\n", static_cast<unsigned long long>((t - g.last_pump_us) / 1000),
                         g.game_frame, phase_name(g.phase), static_cast<unsigned long long>(g.kept_alive));
            pump_logged = t;
            std::fflush(stdout);
        }
    }
}
void keepalive_start() {
    if (g_keepalive.joinable()) return;
    g_keepalive_stop.store(false);
#if defined(__WIIU__)
    g_keepalive.start(0, 14, "rac1 net keepalive", keepalive_loop);
#else
    g_keepalive = std::thread(keepalive_loop);
#endif
    std::atexit(net_play_at_exit);
}

void net_play_at_exit() {
    static bool done = false;
    if (done) return;
    done = true;
    {
        g_keepalive_stop.store(true);
        if (g_keepalive.joinable()) g_keepalive.join();
        // (whether a machine left the session by ending its run: the scripted runs' host may exit before a slow guest joins)
        std::unique_lock<std::mutex> lock(g.mutex, std::try_to_lock);
        std::printf("[net] the process exits at game frame %llu in phase '%s'%s\n", g.game_frame, phase_name(g.phase),
                    lock.owns_lock() ? "" : " (the network lock held)");
        // (the session left on the way out, its members told at once: a scripted run's host that ends at RAC1_FRAMES
        // otherwise goes silent, and its guests time out 5 s later, "heard 500x ms ago", which reads as a network fault:
        // runs f4c3/f4d on 7f85fa8. The lobby's session, a function static, is still alive: orig_main calls this before its
        // std::_Exit, which runs no atexit handler (run f4c3 on a531952: the guests' exits were not announced))
        if (lock.owns_lock() && g.session != nullptr && g.phase != Phase::kOff) {
            g.session->leave(now_us());
            std::printf("[net] left the session on the way out (its members told)\n");
        }
        std::fflush(stdout);
    }
}

void net_play_start(Session& session, NetDriver driver, bool drop_in, bool independent, bool synced) {
    // (session_fix.h: a session that shares the game's frames runs the behaviour of the release its base names; Separate
    // shares none, each machine its own campaign)
    g_sim_base = RAC1_SIM_BASE;
    g_net_session = !independent;
#if defined(__WIIU__)
    snd989_streams_in_step(!independent);
#endif
    g_session_fixes = 0;  // (the released behaviour until the host gives the play's rules)
    g_fixes_at = {};
    g_fix_offers.clear();
    g_level_mods.clear();
    for (const SessionFixInfo& f : kSessionFixes)
        std::printf("[net] session fix %s: %s\n", f.id, session_fix(static_cast<SessionFix>(&f - kSessionFixes)) ? "on" : "off (the released behaviour)");
    keepalive_start();
    std::lock_guard<std::mutex> lock(g.mutex);
    reset_locked();
    lang_start(driver);
    g_guest_over = false;  // (joined again: not over)
    g.session = &session;
    if (session.is_host() && driver != NetDriver::kFree) links.lease = next_lease();
    if (g.chat != nullptr && g.chat_session == &session) {  // (the lobby's, made when its session was: its lines come with it)
        std::printf("[mp] chat: the lobby's goes on in the play (%zu lines)\n", g.chat->lines().size());
        std::fflush(stdout);
    } else {
        g.chat = std::make_unique<Chat>(session);
        g.chat_session = &session;
        g.chat_owner = nullptr;
        screens_with_chat_locked();
    }
    g.driver = driver;
    if (driver == NetDriver::kHeroes || (driver == NetDriver::kFree && !independent)) {
        advanced_prefs_load();
        online::session = true;
        online::host = session.is_host();
        online::original = online::desired = online::applied = g.queued = g.announced = online::read_rules();
        // (online nothing stops the world: the quick select's pause stays the host's preference, never the session's rule)
        if (online::host) online::applied = online::never_paused(online::original);
        save_system::online_begin(session.is_host());
        if (session.is_host() && driver == NetDriver::kFree && !announce_rules()) g.announced = 0xff;
        g.card_mounted = true;
    }
    if (driver == NetDriver::kHeroes) profile::begin();
    // World rules still come from the lead. Owner profiles were captured above.
    if (const std::vector<uint8_t> gs = game_settings_of(session.roster()); !session.is_host() && driver != NetDriver::kFree && gs.size() >= 3) {
        advanced_net_begin(gs[2] != 0);
        g.advanced_taken = true;
    }
    if (driver == NetDriver::kFree && !session.is_host()) {  // (the session's rules: this build's fixes, for the rooms' hosts)
        uint8_t offer[4];
        put_le(offer, fixes_mine());
        const bool sent_offer = session.send(kHostMember, Channel::kReliable, kMsgFixOffer, offer, sizeof offer);
        std::printf("[net] this machine offers the session fixes %x%s\n", fixes_mine(), sent_offer ? "" : " (not sent)");
    }
    if (driver == NetDriver::kFree) g_session_fixes = fixes_mine();  // (alone: its own; a room's join gives the room's)
    if (driver == NetDriver::kFree) {  // (docs/multiplayer-modes.md 12: no lockstep, no transfer; this machine plays on)
        // (independent, 16: each machine's campaign its own: no Progress, progress_map not run, no replace, no rooms)
        g.independent = independent;
        if (!independent) {
            g.progress = std::make_unique<Progress>(session, ProgressConfig{progress_kinds()});
            if (!g.progress->valid()) return fail("progress: " + g.progress->error());
        }
        g.presence = std::make_unique<Presence>(session);
        if (!g.presence->valid()) return fail("presence: " + g.presence->error());
        if (!independent) {
            progress_map_reset();
            progress_map_set_replace(!session.is_host());  // (F3e: the host's campaign replaces a joining guest's, Daino 12-11)
            // (Daino, 20/12: in Shared the weapons, ammo and bolts are everyone's too, on any planet, at once)
            const char* own = std::getenv("RAC1_SHARED_OWN_ITEMS");  // (=1: the old way, each player's own)
            const bool shared = !(own != nullptr && std::atoi(own) != 0);
            progress_map_counting(shared, session.member());
            players_items_shared(shared, "Shared mode");
        }
        std::printf("[free] %s mode: %s\n", independent ? "independent" : "free",
                    independent ? "each machine its own campaign, nothing shared, no rooms" : "progress shared, rooms on one planet");
        std::fflush(stdout);
        g.free_mode = true;
        g.loads_at_start = lvd::registry_loads();
        if (!independent) {
            g_finale_credits_hook = finale_credits;  // (F8: this machine's finale ends the game for everyone)
            g_end_choice_hook = end_choice_pad;      // (F8 part 2: the end menu's answer for everyone)
            g_end_chosen_hook = end_chosen;
        }
        advanced_world_pause_off(true);  // (F5: nothing pauses the world in free mode, the quick select's pause neither)
        g.phase = Phase::kFree;
        return;
    }
    if (driver == NetDriver::kHeroes) players_synced_rules(synced, synced ? "the session's Co-op" : "a session without them");  // (S3: before any placing)
    LockstepConfig c;
    c.generations = true;
    c.input_size = kRecord;
    c.delay = 3;
    pace(c);
    c.checksum_interval = 60;
    // (drop-in: every machine keeps the heroes' four slots from the start, a newcomer fills a free one, multi-hero-n.md 14)
    g.drop_in = drop_in;
    if (g.drop_in) c.capacity = kMaxHeroes;
    g.lockstep = std::make_unique<Lockstep>(session, c);
    if (!g.lockstep->valid()) return fail("lockstep: " + g.lockstep->error());
    size_t guests = 0;
    for (const SessionPlayer& p : session.roster().players)
        if (p.member != kHostMember && p.local_index == 0) ++guests;
    g.guests = guests;
    if (session.is_host() && !g.free_mode) g_fixes_at = {true, 0, fixes_mine()};  // (alone so far: its own, until a guest)
    if (!session.is_host() && !g.free_mode) {  // (the session's rules: this build's fixes offered before its state request)
        uint8_t offer[4];
        put_le(offer, fixes_mine());
        const bool sent_offer = session.send(kHostMember, Channel::kReliable, kMsgFixOffer, offer, sizeof offer);
        std::printf("[net] this machine offers the session fixes %x%s\n", fixes_mine(), sent_offer ? "" : " (not sent)");
    }
    g.phase = session.is_host() ? Phase::kHostWait : Phase::kGuestSend;
    if (session.is_host() && guests == 0) enter_playing();  // (alone: no transfer)
    if (g_host_frames) g_host_frames(true);  // (the game frames on the main thread while online, at speed 1: net_play.h)
}

void net_play_stop() {
    g_net_session = false;
#if defined(__WIIU__)
    snd989_streams_in_step(false);
#endif
    g_session_fixes = 0;
    std::lock_guard<std::mutex> lock(g.mutex);
    discard_transfer();
    if (g.driver == NetDriver::kHeroes && g.phase != Phase::kOff) {
        players_save_part();                 // (what the guest takes home)
        players_region_ranges(true, false);  // (outside a session every fix is on)
    }
    reset_locked();
}

bool net_play_active() { return g.phase != Phase::kOff; }

bool net_play_lockstep() { return g.lockstep != nullptr && g.phase != Phase::kOff && g.phase != Phase::kEnded && g.phase != Phase::kFailed; }
bool net_play_stepping() { return g.lockstep != nullptr && g.phase == Phase::kPlaying; }
#if defined(__WIIU__)
namespace {
// (the first tick whose inputs are not all here: the engine's Lockstep keeps it to itself)
template <uint32_t Lockstep::*M>
struct CompleteUpto {
    friend uint32_t complete_upto(const Lockstep& ls) { return ls.*M; }
};
uint32_t complete_upto(const Lockstep& ls);
template struct CompleteUpto<&Lockstep::complete_upto_>;
struct Waits {
    uint64_t steps = 0, us = 0, longest = 0, gave_up = 0;
} g_waits;
std::atomic<uint64_t> g_waited_us{0};  // (net_play_waited_take)
std::atomic<int> g_room_late{0};       // (net_play_late)
struct StepTimes {
    uint64_t steps = 0, page = 0, lock = 0, pump = 0, rest = 0;  // (us)
    uint64_t waits_us = 0, waits = 0;                             // (g_waits' at the line before)
    uint32_t late[11] = {};                                       // (the steps by their lateness, -4 and under .. 6 and over)
    uint64_t caught_up = 0, let_go = 0;                           // (g_room_pace's)
} g_step_times;
}  // namespace
RoomPace g_room_pace;
uint64_t net_play_waited_take() { return g_waited_us.exchange(0); }
int net_play_late() { return g_room_late.load(std::memory_order_relaxed); }
void net_play_page_time(uint64_t us) { g_step_times.page += us; }
// orig: (none) -- enhancement (net_play.h)
bool net_play_wait_inputs(unsigned long long game_frame, int ms) {
    const uint64_t from = now_us(), until = from + static_cast<uint64_t>(ms) * 1000;
    bool here = false;
    while (!here && net_play_stepping() && now_us() < until) {
        rac1_wiiu_nap(500);  // (the lock free meanwhile: the drawing asks for the pages' and the chat's things)
        here = net_game_frame(game_frame);
    }
    const uint64_t took = now_us() - from;
    ++g_waits.steps;
    g_waits.us += took;
    g_waited_us.fetch_add(took);
    g_waits.longest = std::max(g_waits.longest, took);
    if (!here) ++g_waits.gave_up;
    if (g_waits.steps % 600 == 0)
        std::printf("[net] game frame %llu: %llu waits for the others' inputs, %.1f ms each, the longest %.1f; %llu of them given up (the picture kept, asked again)\n", game_frame,
                    static_cast<unsigned long long>(g_waits.steps), static_cast<double>(g_waits.us) / 1000.0 / static_cast<double>(g_waits.steps),
                    static_cast<double>(g_waits.longest) / 1000.0, static_cast<unsigned long long>(g_waits.gave_up));
    return here;
}
// orig: (none) -- enhancement (net_play.h)
bool net_play_next_here() {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (g.lockstep == nullptr || !g.held_all.empty() || g.resync_want || g.resync_tick >= 0) return false;
    for (const Play::Join& j : g.joins)
        if (!j.done) return false;
    return complete_upto(*g.lockstep) > g.lockstep->tick();
}
#endif
bool net_play_change(std::function<void()> f) {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (g.lockstep == nullptr || g.phase == Phase::kOff || g.phase == Phase::kEnded || g.phase == Phase::kFailed) return false;
    if (g.phase == Phase::kPlaying && lead()) {
        g.at_resync.push_back(std::move(f));
        g.resync_want = true;
        g.resync_next = 0;
    } else {
        std::printf("[net] a debug tool's change is not made: the host's alone in a game over the network\n");
        std::fflush(stdout);
    }
    return true;
}

bool abort_pending = false;
bool net_play_abort_pending() { return std::exchange(abort_pending, false); }
bool g_lobby_hold = false;       // (net_play_hold)
uint64_t g_host_hold_until = 0;  // (net_play_hold_host)
uint32_t g_quiet_frames = 0;     // (net_play_quiet_frames)
void net_play_go(int32_t level) {
    // (free mode: the host's directory entry says when its level is a level mod's. Co-op's lobby knows only the number: the
    // host's first answer, kMsgRetry, sends this machine on)
    uint32_t mod = 0;
    {
        std::lock_guard<std::mutex> lock(g.mutex);
        const PresenceEntry* const x = g.presence && g.session != nullptr ? g.presence->find(kHostMember) : nullptr;
        if (x != nullptr && x->level == level) mod = presence_mod(*x);
    }
    if (level_slots_id_of_key(mod).empty()) mod = 0;
    if (!travel_to(level, mod)) return;
    g_travel.rejoin = true;
    g_scene_skip_hook = net_play_travelling;  // (no scene of his own on the way: the host's game is waiting or going on)
}
bool net_play_there() { return travel_there(); }
void net_play_go_cancel() { g_travel = Travel{}; }
void net_play_hold(bool on) { g_lobby_hold = on; }
bool net_play_quiet() { return !boot_active() && ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) == 0 && transfer_quiet(); }
uint32_t net_play_quiet_frames() { return g_quiet_frames; }
int32_t net_play_host_level() {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (!g.presence || g.session == nullptr) return -1;
    const PresenceEntry* const x = g.presence->find(kHostMember);
    return x != nullptr ? x->level : -1;
}
int net_play_end_reason() { return g_end_reason.exchange(-1); }
bool net_play_left() {
    if (g_travel.level >= 0 || boot_active() || ee_thread_suspended()) return false;
    // (the host closed it, or the connection was lost: the play let go as by Leave; not for a change of mode, joined again)
    if (g.joined_play && (g.phase == Phase::kEnded || g.phase == Phase::kFailed) && g.mode_notice == 0) {
        {
            std::lock_guard<std::mutex> lock(g.mutex);
            if (g.session) g.session->leave(now_us());
        }
        net_play_stop();
    }
    if (!g_guest_over) return false;
    g_guest_over = false;
    return true;
}
void net_play_hold_host(uint64_t us) { g_host_hold_until = us != 0 ? now_us() + us : 0; }

bool net_play_travelling() { return g_travel.level >= 0 && g_travel.rejoin; }

bool net_play_travel_done() {
    if (!g_travel.rejoin || !travel_there()) return false;
    std::printf("[net] game frame %llu: joining the host again\n", g_travel.frame);
    std::fflush(stdout);
    g_travel = Travel{};
    return true;
}

void net_play_pump() {
    std::lock_guard<std::mutex> lock(g.mutex);
    pump_locked();
}

// free: this machine's entry in the session's directory (its level, its game mode; a load: level -1), and a line when the
// directory changed (docs/multiplayer-modes.md 12.5)
void presence_frame(unsigned long long game_frame) {
    if (!g.presence) return;
    const bool loading = boot_active() || ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) != 0;  // (the title, a level loading: progress_map.cpp's in_play)
    // (its room and whether it hosts it: info[0], F4b; info[2..5] the level mod's level it is on, presence_mod)
    const uint32_t mod = loading ? 0 : planet_mod();
    g.presence->set(g.room, loading ? -1 : ee_read<int32_t>(kLevelWord),
                    static_cast<uint8_t>(std::min<uint32_t>(ee_read<uint32_t>(ovl_xlate_data(0x0015f5c4u)), 0xff)),
                    {static_cast<uint8_t>(g.room != 0 && lead() ? 1 : 0), static_cast<uint8_t>(lw(0x0015ed88) + 1),
                     static_cast<uint8_t>(mod), static_cast<uint8_t>(mod >> 8), static_cast<uint8_t>(mod >> 16), static_cast<uint8_t>(mod >> 24),
                     static_cast<uint8_t>(!loading && mod_state_wait(true)[0] != 0 ? 1 : 0)});
    // (info[1]: the language + 1. A guest plays in the host's: taken before its levels load, the session's language)
    if (g.session != nullptr && !g.session->is_host())
        if (const PresenceEntry* const h = g.presence->find(kHostMember); h != nullptr && h->info.size() >= 2 && h->info[1] != 0)
            lang_take(static_cast<int32_t>(h->info[1]) - 1);
    if (g.presence->version() == g.presence_logged) return;
    g.presence_logged = g.presence->version();
    std::fprintf(stderr, "[free] game frame %llu: where everyone is (version %u):", game_frame, g.presence_logged);
    for (const PresenceEntry& x : g.presence->table()) std::fprintf(stderr, " member %u level %d mode %u;", x.member, x.level, x.state);
    std::fprintf(stderr, "\n");
}

// ---- free mode's rooms (docs/multiplayer-modes.md 14, F4b) ----

void room_end(const char* why) {  // (asked in an event: done at the next frame boundary)
    if (g.room != 0 && g.room_end_why.empty()) g.room_end_why = why;
}

// the session slot of a member's first player (the engine's slots are the session's in every room)
int slot_of_member(uint8_t member) {
    for (const SessionPlayer& p : g.session->roster().players)
        if (p.member == member && p.local_index == 0) return p.slot;
    return -1;
}

LockstepConfig room_config(uint8_t host, bool join) {
    LockstepConfig c;
    c.generations = true;
    c.input_size = kRecord;
    c.delay = 3;
    pace(c);
    c.checksum_interval = 60;
    c.capacity = kMaxHeroes;
    c.room = static_cast<uint8_t>(host + 1);  // (one room per hosting member: never two of one id)
    c.room_host = host;
    c.room_members = {host};
    c.room_join = join;
    return c;
}

// this machine hosts a room on its planet: a Lockstep with itself alone, the heroes on (hero 1 its own), playing at once;
// the others join it (kMsgHashes -> admit -> the drop-in's serve)
void room_form(unsigned long long game_frame) {
    const uint8_t me = g.session->member();
    const int slot = slot_of_member(me);
    if (slot < 0) return;
    g.lockstep = std::make_unique<Lockstep>(*g.session, room_config(me, false));
    if (!g.lockstep->valid()) {
        std::printf("[free] game frame %llu: no room: %s\n", game_frame, g.lockstep->error().c_str());
        g.lockstep.reset();
        return;
    }
    profile::begin();
    g.room = static_cast<uint8_t>(me + 1);
    g.room_host = me;
    if (g.session->is_host()) links.lease = next_lease();
    else {
        links.lease_request = serial();
        if (!reply(kHostMember, kMsgLease, links.lease_request, g.room)) room_end("room lease unavailable");
    }
    g.room_members = {me};
    g_session_fixes = fixes_mine(), g_fixes_at = {};  // (its room alone so far: its own rules; each join gives the room's)
    g_lead_slot = static_cast<uint8_t>(slot);
    g.driver = NetDriver::kHeroes;
    g.drop_in = true;
    g.guests = 0;
    g.phase = Phase::kHostWait;
    std::printf("[free] game frame %llu: room %u formed on level %d, this machine its host\n", game_frame, static_cast<unsigned>(g.room),
                g.room_level);
    std::fflush(stdout);
    enter_playing();
}

// this machine joins the room of `host` on its planet: a Lockstep waiting for the host's admit, the hashes sent at a
// quiet frame (kGuestSend), the room's state back; hero 1 the host's
void room_join(uint8_t host, unsigned long long game_frame) {
    const int slot = slot_of_member(host);
    if (slot < 0) return;
    g.lockstep = std::make_unique<Lockstep>(*g.session, room_config(host, true));
    if (!g.lockstep->valid()) {
        std::printf("[free] game frame %llu: cannot join member %u's room: %s\n", game_frame, static_cast<unsigned>(host),
                    g.lockstep->error().c_str());
        g.lockstep.reset();
        return;
    }
    if (g.session->member() != kHostMember && !g.session->can_relay_block() && host != kHostMember) {
        std::printf("[free] game frame %llu: member %u's room needs blocks between guests (engine.session 3)\n", game_frame,
                    static_cast<unsigned>(host));
        g.lockstep.reset();
        return;
    }
    profile::begin();
    g.room = static_cast<uint8_t>(host + 1);
    g.room_host = host;
    g.room_members.clear();
    g_session_fixes = 0, g_fixes_at = {};  // (the released behaviour until the room's host gives its rules: none from 0.9.0)
    g_lead_slot = static_cast<uint8_t>(slot);
    g.driver = NetDriver::kHeroes;
    g.drop_in = true;
    g.phase = Phase::kGuestSend;
    g.waited_quiet = false;
    g.send_after = 0;
    // The session switch applies to world rules only.
    if (const std::vector<uint8_t> gs = game_settings_of(g.session->roster()); !g.advanced_taken && gs.size() >= 3) {
        advanced_net_begin(gs[2] != 0);
        g.advanced_taken = true;
    }
    std::printf("[free] game frame %llu: joining member %u's room %u on level %d\n", game_frame, static_cast<unsigned>(host),
                static_cast<unsigned>(g.room), g.room_level);
    std::fflush(stdout);
}

// a room's guest waiting for its state (the join, or a resync): alone again when the directory says that the host is not in
// that room any more, or when nothing came from it for kRoomAnswerUs. It waited for ever before (21/12)
void room_wait_check() {
    if (g.room == 0 || lead() || (g.phase != Phase::kGuestSend && g.phase != Phase::kGuestWait) || !g.presence) return;
    const PresenceEntry* const x = g.presence->find(g.room_host);
    if (x == nullptr || x->level != g.room_level || presence_mod(*x) != planet_mod() || x->room != g.room) return room_end("the room's host is not there any more");
    if (g.phase == Phase::kGuestWait && now_us() - g.room_heard > kRoomAnswerUs) {
        room_end("no answer from the room's host");
    }
}

// a directory entry of the room this machine just left, not changed since: old (its host's own word is still on its way:
// the guest joined the room again 2 frames after it had ended and waited for ever, 21/12)
bool room_stale(const PresenceEntry& x) {
    if (x.member != g.gone_host) return false;
    if (x.level == g.gone_level && x.room == static_cast<uint32_t>(x.member) + 1 && now_us() < g.gone_until) return true;
    g.gone_host = kNoMember;
    return false;
}

// at a frame boundary: a room's end asked (its host gone, a refusal): this machine plays alone again, its own hero as
// player 1 (players_go_alone), free mode as before
void room_end_now(unsigned long long game_frame) {
    if (g.room == 0 || g.room_end_why.empty()) return;
    if (g.session && g.lockstep && !g.session->ended()) {
        if (lead()) {
            for (const auto& peer : links.active) reliable(peer.first, kMsgClosing, nullptr, 0);
        } else if (g.lockstep->generation(g.room_host)) reliable(g.room_host, kMsgRoomGone, nullptr, 0);
    }
    discard_transfer();
    links = {};
    // (played in the room, also while it waits for the host's state again after an out of sync)
    const bool played = g.lockstep && (g.phase == Phase::kPlaying || g.last_tick >= 0);
    const int mine = played ? my_player() : 1;
    if (g.session != nullptr && !lead()) {  // (the directory may still show that room for a while: room_stale)
        g.gone_host = g.room_host;
        g.gone_level = g.room_level;
        g.gone_until = now_us() + kRoomGoneUs;
    }
    std::printf("[free] game frame %llu: room %u left (%s): alone again, hero %d this machine's\n", game_frame,
                static_cast<unsigned>(g.room), g.room_end_why.c_str(), mine);
    std::fflush(stdout);
    if (played) players_go_alone(mine), g.loads_at_room_end = lvd::registry_loads();
    room_menu_drop("room ended");
    players_scene_play(false);
    g.lockstep.reset();
    g_session_fixes = fixes_mine(), g_fixes_at = {};  // (alone again: its own rules)
    g.room = 0;
    g.room_host = kNoMember;
    g.room_members.clear();
    g.trip = {};
    g.departing = 0;
    g.room_events.clear();
    g.seq_given = g.seq_applied = 0;
    g.held_all.clear();
    g.actions.clear();
    g.resync_want = false;
    g.resync_tick = -1;
    g.resync_since = g.resync_next = g.resync_last = 0;
    g.resync_close = 0;
    g_mod_state_shared = false;
    g.at_resync.clear();
    g.refused_at.clear();
    g.room_end_why.clear();
    g_lead_slot = 0;
    g.driver = NetDriver::kFree;
    g.phase = Phase::kFree;
    g.wait_since = 0;
    g.joins.clear();
    g.join_bodies.clear();
    g.requests.clear();
    g.heroes_state.clear();
    g.controls_state.clear();
    g.reported.clear();  // (the next room's ticks start again from 0)
#if defined(__WIIU__)
    players_sim_hash_drop();
#endif
    g.kept.clear();
    g.parts_kept.clear();
    g.last_tick = -1;
    g.hashed_tick = -1;
    g_level_load_clear_spawn_pvars = false;
    if (g.advanced_taken) {
        advanced_net_end();
        g.advanced_taken = false;
    }
    profile::end();
    save_system::online_follow(false);
    online::write_rules(online::desired);
    online::applied = g.queued = online::desired;
    g.room_level = -1;  // (the arrival rule looks again from scratch)
}

// ---- the chat's commands (chat_commands.h, docs/multiplayer.md): carried to every machine of a world, run at one tick ----
// Co-op carries a command in the asking machine's record (flags bits 2..6: its code), so every machine reads it at the same tick; a
// room carries it as an action numbered with the progress events (kCommandAction); alone it is run at the next frame boundary.
namespace {

// whether the world is in play: the world's own state, so that every machine of a lockstep world decides alike at a tick
// (not a scene, a menu, the Vendor, a level load or the hero's own loss under way)
Say world_check() {
    if (boot_active()) return Say::kNotNow;
    if (ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) != 0 || ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) != 0 ||
        ee_read<int32_t>(ovl_xlate_data(0x0015f5d8u)) != 0 || ee_read<uint8_t>(0x0013f350u + 0x20b1u) != 0)
        return Say::kNotNow;
    return Say::kNone;
}

// a reload's (22/12: Reload level, for a stuck game): a scene, the hero's loss or a menu do not refuse it, only the title and a
// level's load. The reload itself waits for the menus to close (reload_step)
Say reload_world_check() {
    if (boot_active() || ee_read<int32_t>(ovl_xlate_data(0x0015f5d8u)) != 0) return Say::kNotNow;
    return Say::kNone;
}

// (under the lock) hero `hero`'s name in the roster; this machine's own when alone
std::string command_name(int hero, bool alone) {
    for (const SessionPlayer& p : g.session->roster().players)
        if (alone ? (p.member == g.session->member() && p.local_index == 0) : p.slot == slot_of_hero(hero)) return p.name;
    return {};
}

class NetChatGame final : public ChatGame {
public:
    std::string say(Say id, const std::string& arg) override {
        Txt t = Txt::kCmdUnknown;
        switch (id) {
            case Say::kUnknown: t = Txt::kCmdUnknown; break;
            case Say::kHelpHead: t = Txt::kCmdHelpHead; break;
            case Say::kHelpHelp: t = Txt::kCmdHelpHelp; break;
            case Say::kHelpRespawn: t = Txt::kCmdHelpRespawn; break;
            case Say::kHelpReload: t = Txt::kCmdHelpReload; break;
            case Say::kNoGame: t = Txt::kCmdNoGame; break;
            case Say::kNotNow: t = Txt::kCmdNotNow; break;
            case Say::kReloaded: t = Txt::kCmdReloaded; break;
            case Say::kHelpDuel: t = Txt::kCmdHelpDuel; break;
            case Say::kNoRival: t = Txt::kCmdNoRival; break;
            case Say::kOldRival: t = Txt::kCmdOldRival; break;
            case Say::kNone: return {};
        }
        std::string s = txt(t);
        if (const size_t at = s.find("%s"); at != std::string::npos) s.replace(at, 2, arg);
        return s;
    }
    void reply(const std::string& line) override {
        std::printf("[cmd] a line here: %s\n", line.c_str());
        std::fflush(stdout);
        chat_reply_add(line);
    }
    // the sender's machine, no lock held: Co-op in the next record, a room through its host, alone at the next frame boundary
    bool carry(uint8_t code) override {
        std::unique_lock<std::mutex> lock(g.mutex);
        if (g.session == nullptr) return false;
        if (g.phase == Phase::kFree) {
            g.cmd_alone.push_back(code);
            return true;
        }
        if (g.phase != Phase::kPlaying || g.driver != NetDriver::kHeroes || !g.lockstep) return false;
        if (g.room == 0 && !coop_events()) {
            if (g.free_mode) return false;
            g.cmd_out.push_back(code);
            return true;
        }
        const uint32_t id = static_cast<uint32_t>(my_player()) << 16 | code;
        lock.unlock();
        return net_play_room_action(kCommandAction, id, 0);
    }
    Say respawn_check() override { return world_check(); }
    Say reload_check() override { return reload_world_check(); }
    Say duel_check(const Origin& who) override {
        if (const Say why = world_check(); why != Say::kNone) return why;
        const bool in = duel::rules.fights(who.hero) && duel::rules.phase != duel::Phase::kResult;
        return in || duel::possible() ? Say::kNone : duel::known() ? Say::kNoRival : Say::kOldRival;
    }
    // (from here on at a tick, under the lock, on every machine of the world alike)
    void duel(const Origin& who) override { duel::toggle(who.hero); }
    void respawn(const Origin& who) override {
        std::printf("[cmd] game frame %llu: hero %d (%s) respawns\n", g.game_frame, who.hero, who.name.c_str());
        std::fflush(stdout);
        players_respawn(who.hero);
    }
    void reload(const Origin& who) override {
        std::printf("[cmd] game frame %llu: hero %d (%s) reloads the planet%s\n", g.game_frame, who.hero, who.name.c_str(),
                    g.room != 0 ? ": the room ends, each member loads alone and the room forms again" : "");
        std::fflush(stdout);
        chat_reply_add(say(Say::kReloaded, who.name));  // (every machine of the world says it, from the same name)
        g.reload_pending = true;
        if (g.room != 0 && g.room_end_why.empty()) g.room_end_why = "the planet was reloaded";  // (room_end_now at the next frame boundary)
    }
} g_chat_game;

// at a tick (or at a frame boundary, alone): code `code` of hero `hero`
void command_apply(uint8_t code, int hero, unsigned long long game_frame, bool alone) {
    if (hero < 1 || hero > kMaxHeroes || g.session == nullptr) return;
    Origin o;
    o.hero = hero;
    o.mine = alone || (g.lockstep != nullptr && hero == my_player());
    o.name = command_name(hero, alone);
    std::printf("[cmd] game frame %llu: command %u of hero %d (%s)%s\n", game_frame, static_cast<unsigned>(code), hero, o.name.c_str(),
                o.mine ? ", this machine's" : "");
    std::fflush(stdout);
    chat_command_apply(g_chat_game, code, o);
}

// Co-op, after a tick's records: the commands they carry, by slot (the same order on every machine)
void commands_take(const std::vector<uint8_t>& all, size_t slots, unsigned long long game_frame) {
    if (g.room != 0 || g.free_mode || g.driver != NetDriver::kHeroes || coop_events()) return;  // (Co-op online: as a room's actions)
    for (size_t s = 0; s < slots && s < 4; ++s) {
        const uint8_t* r = all.data() + s * kRecord;
        if (s * kRecord + kRecord > all.size() || !pad_record_present(r)) continue;
        if (const uint8_t code = (r[6] >> 2) & 31; code != 0) command_apply(code, hero_of_slot(static_cast<uint8_t>(s)), game_frame, false);
    }
}

// alone (free mode outside a room), at a frame boundary: the commands asked here
void commands_alone(unsigned long long game_frame) {
    while (!g.cmd_alone.empty()) {
        const uint8_t code = g.cmd_alone.front();
        g.cmd_alone.pop_front();
        command_apply(code, 1, game_frame, true);
    }
}

// a /reload asked at a tick, at the next frame boundary: the game's own level change to the level it is on (RAC1_GOTO's and the edit
// mode's reload: level_change_request, which keeps the progress, then level_exit_to; the level is then set up as for an arrival).
// Co-op (`alone` false): every machine does it at the same boundary and the lockstep goes on through the load as through a planet
// change. In a room it waited for room_end_now: each member is alone by now and loads by itself, the room forms again by the arrival
// rule. If the world is no longer in play (a scene began in the frame between), nobody reloads, on every machine alike
void reload_step(unsigned long long game_frame, bool alone) {
    if (!g.reload_pending || g.room != 0 || alone != (g.phase == Phase::kFree)) return;
    if (ee_thread_suspended()) return;  // (a blocking loop of the game's runs: the next boundary)
    if (ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) != 0 || ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) == 3)
        return;  // (a menu open: the reload when it closes, on every machine alike)
    g.reload_pending = false;
    if (reload_world_check() != Say::kNone) {
        std::printf("[cmd] game frame %llu: the reload is not made: the world is not in play any more\n", game_frame);
        std::fflush(stdout);
        return;
    }
    const int32_t level = ee_read<int32_t>(kLevelWord);
    std::printf("[cmd] game frame %llu: the reload: the level change to %d (the level it is on)\n", game_frame, level);
    std::fflush(stdout);
    level_change_request(0, level);
    level_exit_to(level);
}

}  // namespace

// ---- F4d: progress inside a room (docs/multiplayer-modes.md 14.6) ----



void room_send_event(uint8_t member, uint64_t seq, const RoomEvent& ev) {
    Bytes b;
    Writer w(b);
    w.u64(seq);
    w.u16(ev.kind);
    w.u32(ev.id);
    w.u64(ev.value);
    if (ev.kind == kProfileAction) w.bytes(ev.profile.data(), ev.profile.size());
    if (!reliable(member, kMsgApply, b.data(), b.size())) fail("room event enqueue failed");
}

// the room's host, before a frame in play: the events other machines made (polled from Progress) numbered and sent to the
// room's members; its next records carry the last number, and every machine applies them at the tick those records make
// (room_seq_take). At most 24 in flight (the number is 5 bits); the rest wait in Progress
void room_give_events() {
    if (online::session) {
        // Only the session host can author rules. A Shared room has its
        // own clock, so its leader schedules the authenticated host value.
        if (g.free_mode && !g.room && online::host) online::desired = online::read_rules();
        if (g.free_mode && online::host && online::desired != g.announced && announce_rules()) g.announced = online::desired;
        if (g.free_mode && !g.room) {
            online::write_rules(online::desired);
            online::applied = g.queued = online::desired;
        } else if (lead() && g.phase == Phase::kPlaying && g.queued != online::desired) {
            g.queued = online::desired;
            g.actions.push_back(ProgressEvent{kRulesAction, online::never_paused(g.queued), 0});
        }
    }
    if (events_on() && g.phase == Phase::kPlaying && profile::changed()) {
        RoomEvent ev(ProgressEvent{kProfileAction, static_cast<uint32_t>(my_player()), 0});
        profile::encode(ev.profile.data(), 0);
        if (lead()) g.actions.push_back(ev);
        else if (!reliable(lead_member(), kMsgProfile, ev.profile.data(), ev.profile.size())) return;
        profile::published();
    }
    if (!events_on() || !lead() || (g.room != 0 && !g.progress) || g.phase != Phase::kPlaying) return;
    RoomEvent ev;
    auto take = [&](RoomEvent& out) {  // (the members' actions first, then the progress from elsewhere)
        if (!g.actions.empty()) {
            out = g.actions.front();
            g.actions.erase(g.actions.begin());
            return true;
        }
        return g.progress != nullptr && g.room != 0 && g.progress->poll(out);
    };
    while (g.seq_given - g.seq_applied < 24 && take(ev)) {
        if (ev.kind == kTripOffer || ev.kind == kTripLevelOffer) {
            // Derive the electorate here, never from a guest's request. Include
            // every local pad of every admitted member, even before its first input.
            uint32_t mask = 0;
            for (const auto& p : g.session->roster().players)
                if (p.slot < kMaxHeroes && (p.member == lead_member() || links.active.count(p.member)))
                    mask |= Consent::bit(coop_player_id(hero_of_slot(p.slot)));
            if (ev.kind == kTripOffer) ev.value = (ev.value & UINT32_MAX) | (uint64_t(mask) << 32);
            else ev.value = (ev.value & 0xffffffff000000ffull) | (uint64_t(mask & 0xffffffu) << 8);
        }
        g.room_events[++g.seq_given] = ev;
        for (const auto& [member, generation] : links.active) room_send_event(member, g.seq_given, ev);
    }
}
// a newly admitted member: the events numbered and not applied yet (later ones reach it as a member)
void room_send_pending(uint8_t member) {
    for (const auto& [seq, ev] : g.room_events) room_send_event(member, seq, ev);
}

// The map can stay open while a character or the world changes state.
// `mod`: a level mod's level on `level` (level_slots_current_key), 0 the game's own. The ship's list has it whatever planets are
// unlocked. Not asked here: whether this machine has the mod on, which is not the same on every machine
bool can_fly_to(int level, uint32_t mod) {
    if (level < (mod != 0 ? 0 : 1) || level >= 19 || reload_world_check() != Say::kNone ||
        (planet() == uint32_t(level) && planet_mod() == mod) ||
        ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) != 0 || ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) != 0) return false;
    if (mod != 0) return true;
    for (uint32_t i = 0; i < 20; ++i) {
        const int unlocked = ee_read<int32_t>(0x0013d510 + i * 4);
        if (!unlocked) break;
        if (unlocked == level) return true;
    }
    return false;
}

namespace {
bool room_action_locked(uint16_t kind, uint32_t id, uint64_t value);

// A Co-op flight with a level mod's level at either end: every machine has to know what the offer means. A machine that does not
// knows no level mod's running state either (0.9.2 and before)
bool trip_levels_known() { return session_fix(SessionFix::kModState); }
// a flight that does not leave is said on this machine: the map had closed as if it did
void trip_say(Txt line) {
    std::printf("[flight] said here: %s\n", txt(line));
    std::fflush(stdout);
    chat_reply_add(txt(line));
}

// Select is normally the private map. While voting it is a modifier so
// jumping or firing on its own cannot answer a travel request.
void trip_pad(int hero, uint8_t* pad) {
    if (hero < 1 || hero > kMaxHeroes) return;
    const uint8_t buttons = ~pad[1] & 0x60;
    const uint8_t pressed = buttons & ~g.held_votes[hero];
    g.held_votes[hero] = buttons;
    if (!g.trip.serial() || race::invited(hero) || duel::rules.asked(hero) || (pad[0] & 1)) return;
    pad[0] |= 1;
    pad[1] |= 0x60;
    if (pressed)
        room_action_locked(kTripVote, (uint32_t(hero) << 16) | ((pressed & 0x20) ? 0u : 1u), g.trip.serial());
}
}  // namespace

void trip_step(uint32_t tick, const std::vector<uint8_t>& records) {
    if (!g.trip.serial()) return;
    uint32_t present = 0;
    for (int hero = 1; hero <= kMaxHeroes; ++hero) {
        const size_t at = slot_of_hero(hero) * kRecord;
        if (at + kRecord <= records.size() && pad_record_present(records.data() + at))
            present |= Consent::bit(coop_player_id(hero));
    }
    const auto result = g.trip.advance(tick, present);
    if (result == Consent::Result::waiting) return;
    if (result == Consent::Result::unanimous && can_fly_to(g.destination, g.destination_mod) &&
        ((g.destination_mod == 0 && planet_mod() == 0) || trip_levels_known())) {
        g.departing = g.destination + 1;
        g.departing_mod = g.destination_mod;
        g.flight_origin = planet();
    } else trip_say(Txt::kTripOff);
    std::printf("[trip] tick %u planet=%d %s (result %d)\n", tick, g.destination,
                g.departing ? "unanimous" : "cancelled", int(result));
}

// after a tick's records, on every machine of a room: the numbers the room host's record carries. `apply` false: only
// whether every event up to it is known here (false: hold the tick until it arrives); true: applied, in order
bool room_seq_take(const std::vector<uint8_t>& all, unsigned long long game_frame, uint32_t tick, bool apply) {
    if (g.driver != NetDriver::kHeroes || (g.room != 0 ? !g.free_mode : !coop_events())) return true;
    const size_t at = static_cast<size_t>(slot_of_hero(1)) * kRecord + 6;
    if (at >= all.size()) return true;
    const uint8_t seq = static_cast<uint8_t>((all[at] >> 2) & 31);
    // The snapshot includes the last applied sequence. The first record
    // can already reference newer changes, including on a late admission.
    uint64_t end = 0;
    if (!membership::actions_ready(g.room_events, g.seq_applied, seq, end)) return false;
    if (!apply) return true;
    for (uint64_t s = g.seq_applied + 1; s <= end; ++s) {
        auto it = g.room_events.find(s);

        const RoomEvent& x = it->second;
        if (coop_events() && (x.kind == kTripOffer || x.kind == kTripLevelOffer || x.kind == kTripVote)) {
            const int hero = int(x.id >> 16), action = int(x.id & 0xffff);
            const bool levels = x.kind == kTripLevelOffer, offer = levels || x.kind == kTripOffer;
            const uint32_t from = uint32_t(x.value) & (levels ? 0xffu : UINT32_MAX), mod = levels ? uint32_t(x.value >> 32) : 0;
            const uint32_t voters = levels ? uint32_t(x.value) >> 8 : uint32_t(x.value >> 32);
            if (hero >= 1 && hero <= kMaxHeroes) {
                if (offer && from == planet() && (!levels || trip_levels_known()) && can_fly_to(action, mod) &&
                    g.trip.propose(s, tick, 1800, coop_player_id(hero), voters)) {
                    g.destination = action;
                    g.destination_mod = mod;
                    std::printf("[trip] tick %u player=%d proposed=%d electorate=%x", tick, hero, action, g.trip.required());
                    if (mod != 0) std::printf(" level mod %08x", mod);
                    std::printf("\n");
                    // (which mods are on is each machine's own: one without this level's answers no, and all of them stay)
                    if (mod != 0 && !level_slots_key_on(mod, action)) {
                        room_action_locked(kTripVote, uint32_t(my_player()) << 16, s);
                        trip_say(Txt::kTripNoMod);
                    }
                } else if (x.kind == kTripVote && action <= 1 && g.trip.answer(x.value, coop_player_id(hero), action == 1))
                    std::printf("[trip] tick %u player=%d vote=%d\n", tick, hero, action);
            }
        } else if (x.kind == kRulesAction && x.id < 16) {
            online::applied = static_cast<uint8_t>(x.id);
            online::write_rules(online::applied);
            std::printf("[net] rules tick=%u mask=%u\n", tick, x.id);
        } else if (x.kind == kProfileAction) {
            profile::apply(x.id, x.profile.data());
            std::printf("[net] profile tick=%u hero=%u bytes=%zu\n", tick, x.id, x.profile.size());
        } else if (x.kind == kEndingAction) {
            // (F8: every machine of the room at this tick; a room in the finale itself is in its credits already)
            if (ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) == 0) {
                std::printf("[free] game frame %llu: member %u's game ended: the credits, at the room's tick\n", game_frame,
                            static_cast<unsigned>(x.id));
                std::fflush(stdout);
                credits_start_tr(0);
                g.credits_from = game_frame;
                g.credits_remote = true;
            }
        } else if (x.kind == kEndChoiceAction) {
            g.end_forced = static_cast<int>(x.id);  // (F8 part 2: the room follows the answer at this tick, every machine alike)
            std::printf("[free] game frame %llu: member %u's answer %s, at the room's tick\n", game_frame, static_cast<unsigned>(x.value),
                        end_choice_name(g.end_forced));
            std::fflush(stdout);
        } else if (x.kind == kVendorAction) {
            free_vendor_buy(static_cast<int>(x.id >> 16), static_cast<int32_t>((x.id >> 8) & 0xff), (x.id & 1) != 0,
                            static_cast<int32_t>(x.value), game_frame, (x.id & 2) != 0);
            room_vendor_answer(static_cast<int>(x.id >> 16));
        } else if (x.kind == kMenuAction) {
            room_menu_apply(x.id, x.value, game_frame);
        } else if (x.kind == kCommandAction) {
            command_apply(static_cast<uint8_t>(x.id & 0xff), static_cast<int>(x.id >> 16), game_frame, false);  // (a chat command, at the room's tick)
        } else if (x.kind < 0x100) {
            progress_map_apply(x.kind, x.id, x.value, game_frame, "a progress event, at the room's tick");
        }
        g.room_events.erase(it);
        g.seq_applied = s;
    }
    return true;
}

// free mode, alone, each frame: the arrival rule (14.1). On a planet in play for 60 frames, with the directory naming
// another member there: its room's host is joined; or, everyone there alone, the lowest member forms the room (the
// others join it once the directory says so)
// (run f4c3 on d172eec: after a room's end two members alone on one level formed no new room; why the rule waits is
// logged when it changes, "[free] arrival: ...")
std::string g_arrival_why;
void arrival_why(unsigned long long game_frame, const std::string& why) {
    if (why == g_arrival_why) return;
    g_arrival_why = why;
    std::printf("[free] game frame %llu: arrival: %s\n", game_frame, why.c_str());
    std::fflush(stdout);
}
// the frames in play before entering a room already on the level (RAC1_ROOM_JOIN_AFTER: testing, 60 the old wait)
uint64_t room_join_after() {
    static const uint64_t n = std::getenv("RAC1_ROOM_JOIN_AFTER") ? std::strtoull(std::getenv("RAC1_ROOM_JOIN_AFTER"), nullptr, 10) : 2;
    return n;
}
constexpr unsigned long long kRoomFormAfter = 60;    // frames in play before a room is made here
constexpr unsigned long long kRoomFormAnyway = 300;  // the same when the one that should make it does not
void room_step(unsigned long long game_frame) {
    g.arriving = false;
    if (!g.presence || g.room != 0 || g.lockstep || g.independent) return;  // (independent: no rooms, 16)
    if (std::getenv("RAC1_FREE_ROOMS") != nullptr && std::strcmp(std::getenv("RAC1_FREE_ROOMS"), "0") == 0) return;
    const int32_t busy = ee_read<int32_t>(ovl_xlate_data(0x0015f570u)), mode = ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u));
    const bool in_play = !boot_active() && busy == 0 && mode == 0;
    const int32_t level = ee_read<int32_t>(kLevelWord);
    if (!in_play || level != g.room_level) {
        g.room_level = in_play ? level : -1;
        g.room_level_since = game_frame;
        if (!in_play) arrival_why(game_frame, "not in play (0x15f570 " + std::to_string(busy) + ", mode " + std::to_string(mode) + ")");
        return;
    }
    // (a room already on this level: entered at the flight's end, kRoomJoinAfter frames in play, so this machine does not
    // play on alone and then jump into the room's world; forming a new room waits a second, as before)
    const uint8_t me = g.session->member();
    // (the same level: a level mod's and its base level have one number, and are two places)
    const auto same = [level](const PresenceEntry& x) { return x.level == level && presence_mod(x) == planet_mod(); };
    // (a level whose mod runs code: only with a machine that gives that code's state, and only while both can, not in a wave
    // with enemies of its own: until then each plays on alone. The offers come through the session's host: one before the
    // rule leaves it out of them, and nobody forms a room here)
    const bool coded = mod_state_active();
    const auto here = [&](const PresenceEntry& x) {
        return same(x) && (!coded || x.member == me || (mod_state_knows(x.member) && !presence_mod_busy(x)));
    };
    if (coded)
        if (const char* const why = mod_state_wait(true); why[0] != 0) return arrival_why(game_frame, std::string("the level mod: ") + why);
    // (until the room is there the original's own menus would stop the game, and nobody could come in: mp_page.cpp keeps
    // them for the room. Never for long: a room that cannot be made leaves the player its menus)
    g.arriving = game_frame < g.room_level_since + 2 * kRoomFormAnyway;
    bool room_here = false;
    for (const PresenceEntry& x : g.presence->table())
        room_here = room_here || (x.member != me && here(x) && x.room != 0 && !x.info.empty() && x.info[0] == 1 && !room_stale(x));
    if (game_frame < g.room_level_since + (room_here ? room_join_after() : kRoomFormAfter)) return;
    const PresenceEntry* mine = g.presence->find(me);
    if (mine == nullptr || !here(*mine)) {  // (the directory has not seen this machine here yet)
        arrival_why(game_frame, "the directory has this machine " + std::string(mine == nullptr ? "nowhere" : "on level " + std::to_string(mine->level)) +
                                    ", not on level " + std::to_string(level));
        return;
    }
    uint8_t lowest = me;
    bool others = false;
    std::string seen;
    for (const PresenceEntry& x : g.presence->table()) {
        seen += " m" + std::to_string(x.member) + ":L" + std::to_string(x.level) + "/r" + std::to_string(x.room) +
                (!x.info.empty() && x.info[0] == 1 ? "h" : "");
        if (x.member == me || !here(x) || room_stale(x)) continue;
        // (testing: RAC1_NET_TEST_ROOM_ALONE=1, the room already here not seen until this machine's own is made: room_merge)
        static bool blind = std::getenv("RAC1_NET_TEST_ROOM_ALONE") != nullptr;
        if (std::exchange(blind, false)) return room_form(game_frame);
        if (x.room != 0 && !x.info.empty() && x.info[0] == 1) {
            room_join(x.member, game_frame);
            return;
        }
        // (only a member in play forms: one on the ship's planet menu, in a scene or a menu (its game mode, the entry's
        // state) stays on the level's number but forms nothing; run f4c3: the host that boarded sat on the ship's menu on
        // level 1, the lowest alone member, and the two guests waited for it)
        if (x.state != 0) continue;
        others = true;
        if (x.room == 0) lowest = std::min(lowest, x.member);
    }
    // (alone on the planet too, Daino 26/12: online the game never stops. In a room of one the menus, the map and the Vendor
    // are this player's own as with others, and whoever comes enters at once, whatever this player is doing)
    if (!others || lowest == me || game_frame >= g.room_level_since + kRoomFormAnyway) {
        room_form(game_frame);
        return;
    }
    arrival_why(game_frame, std::string(others ? "waiting for member " + std::to_string(lowest) + " to form" : "alone on level " + std::to_string(level)) +
                                "; directory:" + seen);
}

// two rooms on one planet (two machines that came at the same moment and did not see each other yet, or a room made while
// another's end was not known here): a machine alone in its room lets it go for the other's. The higher member at once, the
// lower after a while, if the other has not (it is not alone, or its player is in a menu). Then room_step joins as at an
// arrival, the hero where it is
void room_merge(unsigned long long game_frame) {
    const auto idle = [] {
        return g.free_mode && g.room != 0 && lead() && g.phase == Phase::kPlaying && g.presence && links.active.empty() && links.accepted.empty() &&
               links.offered.empty() && g.requests.empty() && !tx.barrier.id && !g.departing && g.room_end_why.empty() && g.actions.empty() &&
               g.seq_given == g.seq_applied && !room_menu_on() && !mod_state_active() && !boot_active() &&
               ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) == 0 && ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) == 0;
    };
    const uint8_t me = g.session->member();
    const PresenceEntry* other = nullptr;
    if (idle())
        for (const PresenceEntry& x : g.presence->table())
            if (x.member != me && x.level == static_cast<int32_t>(planet()) && presence_mod(x) == planet_mod() && x.room != 0 &&
                !x.info.empty() && x.info[0] == 1 && !room_stale(x) && (other == nullptr || x.member < other->member))
                other = &x;
    if (other == nullptr) {
        g.merge_since = 0;
        return;
    }
    if (g.merge_since == 0) g.merge_since = game_frame;
    if (game_frame < g.merge_since + (other->member < me ? 2 : 180)) return;
    g.merge_since = 0;
    room_end("another room on this planet");
    room_end_now(game_frame);
}

namespace {
// A guest announces its own slots only. The session host also forwards choices
// it cannot display locally. Re-send on a join, even in a different Shared room.
void clank_frame(Session& session) {
    auto& state = g.clank;
    const auto& players = session.roster().players;
    const uint8_t me = session.member();
    state.sync_roster(players);
    const auto changes = skins::clank_look_changes();
    if (!state.dirty && changes == state.choices) return;
    state.choices = changes;
    state.dirty = false;
    for (const auto& p : players)
        if (p.member == me && p.slot < state.owners.size()) state.looks[p.slot] = skins::clank_look(p.local_index + 1);
    for (const auto& to : players) {
        if (to.local_index || to.member == me || (!session.is_host() && to.member != kHostMember) ||
            !clank_peer(session, to.member)) continue;
        for (const auto& p : players) {
            if (p.slot >= state.owners.size() || p.member == to.member || (!session.is_host() && p.member != me)) continue;
            const auto& look = state.looks[p.slot];
            const auto msg = clank_look::encode(p.slot, clank_look::valid(look) ? std::string_view(look) : std::string_view{});
            if (!session.send(to.member, Channel::kReliable, kMsgClankLook, msg.data(), msg.size())) state.dirty = true;
        }
    }
}

// the skins' view of the session (skins.h, rac-engine docs/skins.md S3): whose look each hero wears now. Cosmetic
void skins_frame() {
    if (g.session == nullptr || g.phase == Phase::kOff || g.phase == Phase::kEnded || g.phase == Phase::kFailed) return skins::session_frame(nullptr);
    clank_frame(*g.session);
    if (!skins::on()) return;
    // a choice made in the menu during the session: sent again (the engine's session: the host's table, a guest's message)
    static uint32_t s_sent = skins::own_look_changes();
    if (const uint32_t now = skins::own_look_changes(); now != s_sent && g.session->set_local_looks({skins::own_look()})) s_sent = now;
    skins::SessionView v;
    v.seed = g.session->seed();
    v.clank_looks = g.clank.looks;
    for (const SessionPlayer& p : g.session->roster().players) {
        if (p.slot >= 4) continue;
        v.looks[p.slot] = p.look;
        if (g.phase == Phase::kPlaying) {
            const int hero = hero_of_slot(p.slot);
            if (hero >= 1 && hero <= 4) v.hero_slot[static_cast<size_t>(hero - 1)] = p.slot;
        } else if (p.member == g.session->member() && p.local_index == 0) {
            v.hero_slot[0] = p.slot;  // (alone in its own game: the host waiting, free mode outside a room)
        }
    }
    skins::session_frame(&v);
}
}  // namespace

#if defined(__WIIU__)
bool net_play_state_taken() { return g_state_taken; }
void net_play_state_ran() { g_state_taken = false; }
#endif
#if defined(__WIIU__)
// a checksum whose hash was made beside the game (players_sim_hash_begin) told, as below, once it is there: a few steps after its own; `wait`: now
static void later_hash_told(Lockstep& ls, bool wait) {
    uint32_t tick = 0;
    uint64_t h = 0;
    std::vector<uint64_t> parts;
    if (!players_sim_hash_take(wait, tick, h, parts)) return;
    g.parts_kept[tick] = std::move(parts);
    while (g.parts_kept.size() > 16) g.parts_kept.erase(g.parts_kept.begin());
    ls.report_checksum(tick, h);
    g.reported[tick] = h;
    while (g.reported.size() > 64) g.reported.erase(g.reported.begin());
    static const bool told = std::getenv("RAC1_NET_TEST_HASH") != nullptr;
    if (told) std::printf("[net-test] hash tick=%u %016llx (told at %lld)\n", static_cast<unsigned>(tick), static_cast<unsigned long long>(h), static_cast<long long>(g.last_tick));
}
#endif
#if defined(__WIIU__)
namespace {
// (the guests' records here already, by the one the fewest are here of: the ticks past the one to run, less those its lead gives. The engine's Lockstep keeps them to itself)
template <auto M>
struct FewestAhead {
    friend int64_t fewest_ahead(const Lockstep& ls, uint32_t lead) {
        int64_t n = INT64_MAX;
        for (const auto& rm : ls.*M)
            if (!rm.gone && ls.tick() >= rm.from) n = std::min(n, static_cast<int64_t>(rm.next_needed) - ls.tick() - (rm.lead != 0 ? rm.lead : lead) - 1);
        return n == INT64_MAX ? 0 : n;
    }
};
int64_t fewest_ahead(const Lockstep& ls, uint32_t lead);
template struct FewestAhead<&Lockstep::remotes_>;
constexpr uint32_t kDelay = 3;  // (LockstepConfig::delay below)
// how late this machine's steps are beside the others', in ticks. 0 (or -1, the way between them): in step. Down to -3: their records are only just here
// when a step wants them. Above 2: the others are about to wait for this machine's (a guest's lead gives it up to three more)
int late_of(const Lockstep& ls) {
    const int64_t n = lead() ? fewest_ahead(ls, kDelay) : static_cast<int64_t>(complete_upto(ls)) - ls.tick() - kDelay - 1;
    return static_cast<int>(std::clamp<int64_t>(n, -9, 9));
}
// a step's time outside the game's own update, by its part, and how late it was: a line every 600 ticks
struct StepScope {
    uint64_t from = now_us(), locked = 0, pumped = 0;
    static inline int64_t s_tick = -1;
    ~StepScope() {
        if (locked == 0 || g.lockstep == nullptr || g.phase != Phase::kPlaying) return;
        const uint64_t end = now_us();
        const bool again = s_tick == static_cast<int64_t>(g.game_frame);
        s_tick = static_cast<int64_t>(g.game_frame);
        if (again) return;  // (asked again: net_play_wait_inputs's time)
        ++g_step_times.steps;
        g_step_times.lock += locked - from;
        if (pumped != 0) g_step_times.pump += pumped - locked, g_step_times.rest += end - pumped;
    }
};
void step_times_line(uint32_t tick) {
    StepTimes& t = g_step_times;
    const double n = std::max<uint64_t>(t.steps, 1);
    WiiuNetCounts c;
    rac1_wiiu_net_counts(&c);
    static WiiuNetCounts was;
    std::printf("[net] tick %u: us a step: the pages %.0f, the lock %.0f, the network read and sent %.0f, the rest %.0f, waited for the others %.0f (%.2f times); packets a step %.1f in, %.1f out (%u by the game itself, "
                "%u lost, at most %u waiting); late by -4 .. 6 ticks:",
                tick, static_cast<double>(t.page) / n, static_cast<double>(t.lock) / n, static_cast<double>(t.pump) / n, static_cast<double>(t.rest) / n, static_cast<double>(g_waits.us - t.waits_us) / n,
                static_cast<double>(g_waits.steps - t.waits) / n, (c.in - was.in) / n, (c.out - was.out) / n, c.direct - was.direct, c.lost - was.lost, c.most_in);
    for (const uint32_t v : t.late) std::printf(" %u", v);
    std::printf("; %llu steps more to catch up with the others, %llu owed ones let go\n", static_cast<unsigned long long>(g_room_pace.caught_up - t.caught_up),
                static_cast<unsigned long long>(g_room_pace.let_go - t.let_go));
    was = c;
    t = StepTimes{};
    t.waits_us = g_waits.us;
    t.waits = g_waits.steps;
    t.caught_up = g_room_pace.caught_up;
    t.let_go = g_room_pace.let_go;
}
}  // namespace
#endif
bool net_game_frame(unsigned long long game_frame) {
    stall_stack_note_thread();
    {  // (testing: RAC1_NET_TEST_STALL=<frame>:<ms>, the game's thread stopped there: the stall's stack in the log)
        static const char* const st = std::getenv("RAC1_NET_TEST_STALL");
        if (st != nullptr && std::strtoull(st, nullptr, 10) == game_frame) {
            const char* c = std::strchr(st, ':');
            std::this_thread::sleep_for(std::chrono::milliseconds(c != nullptr ? std::atoi(c + 1) : 3000));
        }
    }
#if defined(__WIIU__)
    StepScope times;
#endif
    players_frame_begin();  // (testing: RAC1_MULTIHERO_DRAW_APART=check, docs/multi-hero.md 25)
    static uint64_t lobby_since = 0;
    if (!g_lobby_hold && g_travel.level < 0) lobby_since = 0;
    else if (!lobby_since) lobby_since = now_us();
    else if (now_us() - lobby_since > kTravelLimitUs) {
        std::fprintf(stderr, "[net] timeout waiting for the lobby or level travel\n");
        abort_pending = true;
        return false;
    }
    travel_step(game_frame);       // (U2: toward the host's level, the game playing alone meanwhile)
    g_quiet_frames = net_play_quiet() ? g_quiet_frames + 1 : 0;
    if (g_auto_frame != nullptr && !g_auto_frame(game_frame)) return false;  // (testing: RAC1_NET_AUTO's lobby, not started yet)
    std::lock_guard<std::mutex> lock(g.mutex);
#if defined(__WIIU__)
    times.locked = now_us();
#endif
    skins_frame();
    if (g.phase == Phase::kOff || g.phase == Phase::kEnded || g.phase == Phase::kFailed) {
        log_phase(game_frame);
        if (g.session && !g.mode_notice && g_travel.level < 0) {
            abort_pending = true;
            return false;
        }
        if (g.advanced_taken) {  // (the session over, its host gone or this machine left: its own Advanced settings again, here
                                 // at a frame boundary, on the game's thread; the 53366a1 runs kept the host's after it left)
            advanced_net_end();
            g.advanced_taken = false;
        }
        return !g_lobby_hold;  // (offline; held while the lobby waits for the players on their way to this level)
    }
    pump_locked();
#if defined(__WIIU__)
    times.pumped = now_us();
#endif
    log_phase(game_frame);
    g.game_frame = game_frame;
    if (!decision_step()) return false;
    // Do not let keepalives disguise a stalled transfer or a missing input.
    // Time the simulation boundary, including repeated calls for the same frame.
    const auto now = now_us();
    if (g.waited != g.phase || g.wait_tick != g.last_tick || !g.wait_since || g.phase == Phase::kFree ||
        (g.phase != Phase::kPlaying && travelling())) {
        g.waited = g.phase;
        g.wait_tick = g.last_tick;
        g.wait_since = now;
    } else if (now - g.wait_since > (g.phase == Phase::kPlaying ? 15'000'000u : 60'000'000u)) {
        fail(std::string("timeout in ") + phase_name(g.waited));
        abort_pending = true;
        return false;
    }
    // Integration tests can hold a tick while transport and the leave path
    // continue. This also exercises the real wall-clock watchdog.
    if (static const char* stall = std::getenv("RAC1_HEADLESS") ? std::getenv("RAC1_NET_TEST_STALL") : nullptr;
        stall && g.phase == Phase::kPlaying && g.last_tick == std::strtoll(stall, nullptr, 10)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        return false;
    }
    if (g.leave_now) {  // (U2: refused for its level, this machine leaves; the lobby joins again once it is there)
        g.leave_now = false;
        g.session->leave(now_us());
        g.phase = Phase::kEnded;
        return true;
    }
    room_wait_check();
    room_end_now(game_frame);  // (F4b: a room's end asked in an event)
    room_merge(game_frame);
    if (g.free_mode) {  // (free: the progress seen before the frame; applied only alone: in a room at a tick, F4d)
        if (g.progress_hold) {  // (F8 part 2: Challenge Mode's new game loaded and in play before its bytes count)
            const bool loading = boot_active() || ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) != 0;
            if (loading) g.progress_hold_load = true;
            else if (g.progress_hold_load) {
                g.progress_hold = false;
                std::printf("[free] game frame %llu: the new game is in play: the session's progress recorded again\n", game_frame);
                std::fflush(stdout);
            }
        }
        if (g.progress && !g.progress_hold) progress_map_frame(*g.progress, game_frame, g.room == 0, g.room != 0 ? int(g.room_host) : -1,
                                                                 int(g.session->member()));
        room_give_events();  // (F4d: the room's host numbers the events from elsewhere)
        presence_frame(game_frame);
    } else if (coop_events()) {
        room_give_events();  // (Co-op over the network: the players' own menus' and Vendors' changes, numbered by the host)
    }
    {  // (testing: RAC1_FREE_ENDING_AT=<game frame>: this machine's game ends there, as the finale's step 9 would: the hook,
       // then its own credits; F8)
        static const unsigned long long ending_at = [] {
            const char* v = std::getenv("RAC1_FREE_ENDING_AT");
            return v != nullptr ? std::strtoull(v, nullptr, 10) : 0ull;
        }();
        // (from that frame on, at the first frame in play: run f8a on 6e0fa12 fell in a scene at 2000 and never fired)
        if (ending_at != 0 && game_frame >= ending_at && g.free_mode && !g.ending_seen && !boot_active() &&
            ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) == 0 && ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) == 0) {
            std::printf("[free] game frame %llu: RAC1_FREE_ENDING_AT fired (game mode 0x15f5c4 %d, 0x15f570 %d): the credits\n",
                        game_frame, ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)), ee_read<int32_t>(ovl_xlate_data(0x0015f570u)));
            std::fflush(stdout);
            finale_credits_locked();
            credits_start_tr(0);
            g.credits_from = game_frame;
            g.ending_test = true;
        }
    }
    // (F8: how long the credits ran, at their end: the original's Start skips them, pad 1's pressed word 0x13cae4 bit
    // 0x800, so a scripted run pressing Start ends them at once: run f8a on 6e0fa12 saw no credits)
    if (g.credits_from != 0 && game_frame > g.credits_from + 1 && ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) != 7) {
        std::printf("[free] game frame %llu: the credits ended after %llu frames%s\n", game_frame, game_frame - g.credits_from,
                    game_frame - g.credits_from < 60 ? " (skipped: Start pressed?)" : "");
        std::fflush(stdout);
        g.credits_from = 0;
        // (F8 part 2: another player's end: the end menu, waiting for their answer, unless that answer is Timewarp
        // (theirs alone: this machine plays on). In a room every machine is here at the same frame: end_forced is
        // set at a tick there, and credits_remote at the credits' tick)
        if (g.ending_test && !g.credits_remote && ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) == 0) {
            g.ending_test = false;  // (testing: as the finale's step 0xb, this machine's own end menu)
            menu_open(0x21);
            std::printf("[free] game frame %llu: the end menu opened (RAC1_FREE_ENDING_AT: this machine's own)\n", game_frame);
            std::fflush(stdout);
        }
        if (g.credits_remote) {
            g.credits_remote = false;
            if (g.end_forced == 2 || (g.room == 0 && g.end_choice == 2 && g.end_forced == 0)) {
                g.end_forced = 0;
                std::printf("[free] game frame %llu: member %u chose Timewarp: no end menu here, this machine plays on\n", game_frame,
                            static_cast<unsigned>(g.end_choice_by));
            } else if (ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) == 0) {
                g.end_menu_ours = true;
                menu_open(0x21);
                std::printf("[free] game frame %llu: the end menu opened: member %u chooses\n", game_frame, static_cast<unsigned>(g.ending_by));
            }
            std::fflush(stdout);
        }
    }
    if (g.phase == Phase::kFree && g.ending_pending && !boot_active() && ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) == 0 &&
        ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) == 0) {  // (F8, alone: the credits at the first frame in play)
        g.ending_pending = false;
        std::printf("[free] game frame %llu: member %u's game ended: the credits\n", game_frame, static_cast<unsigned>(g.ending_by));
        std::fflush(stdout);
        credits_start_tr(0);
        g.credits_from = game_frame;
        g.credits_remote = true;
    }
    if (g.phase == Phase::kFree) {  // (free, alone: never held)
        commands_alone(game_frame);  // (the chat's commands asked here, and a reload they or a room's tick asked)
        reload_step(game_frame, true);
        if (!g.independent && !g.session->is_host() && net_play_quiet()) g.joined_play = true;
        if (travel_there()) g_travel = Travel{};  // (there: his own game goes on from here)
        room_step(game_frame);
        return true;
    }
    switch (g.phase) {
        case Phase::kGuestSend:
            // (U2: on its way to the host's level, the game alone until it is there and quiet)
            if (g_travel.level >= 0 && !travel_there()) {
                if (!g.waited_quiet) g.message = "going to the host's level " + std::to_string(g_travel.level), say(NetWord::kGoingToHost, g_travel.level);
                g.waited_quiet = true;
                return true;
            }
            // (the guest too sends its pages' hashes only at a quiet frame, in play: a guest still loading the level, or
            // in a cutscene, plays on alone until then; the host compares levels at that point. On the title screen at
            // once: it names no level, and the host's answer names its own, U2)
            if (boot_active() && g_travel.level < 0) {
                guest_send_hashes();
                return false;
            }
            // (a drop-in newcomer only waits out a level load: the running game is held for it from its join's tick, and
            // the transfer replaces its whole state, a cutscene or dialog included. o3 held the host ~780 frames on the
            // quiet wait, multiplayer-menus.md 5)
            if (!(g.drop_in ? ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) == 0 : transfer_quiet()) || game_frame < g.send_after) {
                if (!g.waited_quiet) g.message = "waiting for a quiet frame (in play, no dialog stream) to send the hashes", say(NetWord::kWaitingQuiet);
                g.waited_quiet = true;
                return true;
            }
            // (a level mod's level: what this machine makes of it at its start, and its own wave's enemies gone, before the host's
            // state can be put on it: put on them it would not fit, and the join would be refused)
            if (mod_state_hold("this machine")) {
                if (!g.waited_quiet) say(NetWord::kWaitingQuiet);
                g.waited_quiet = true;
                return true;
            }
            g_travel = Travel{};  // (there: this ask is the one the host answers)
            guest_send_hashes();
            return false;
        case Phase::kGuestApply: guest_apply(); return false;
        case Phase::kHostWait:
            if (g.requests.size() >= g.guests) {
                // (the state goes over only at a quiet frame: in play, no dialog stream started or playing. The sound
                // driver's reset at the transfer stops every stream; a cutscene waiting for its dialog stream, 0x15172a
                // == 3 in cutscene_start, would then wait for ever. Until then the host plays on alone: the guests'
                // hashes are compared with the pages as they are when it serves)
                if (!transfer_quiet() || mod_state_hold_requests("the play's start")) {
                    if (!g.waited_quiet) g.message = "waiting for a quiet frame (in play, no dialog stream) to send the state", say(NetWord::kWaitingQuiet);
                    g.waited_quiet = true;
                    return true;
                }
                host_serve();
            } else {
                // (the guests not all asked yet: the host plays on alone; it serves the pages as they are then. From the
                // lobby they were all there at the start, so their requests are on their way: it waits for them)
                return now_us() >= g_host_hold_until;
            }
            if (g.phase != Phase::kPlaying || tx.barrier.id) return false;
            break;
        case Phase::kPlaying: break;
        default: return false;
    }
    Lockstep& ls = *g.lockstep;
    // the frame before's checksum, once (the state after tick last_tick): before a join at this tick changes anything
    // (its IOP reset, its players), so every machine hashes the same moment (multi-hero-n.md 14.22)
    if (g.last_tick >= 0 && g.hashed_tick != g.last_tick) {
        g.hashed_tick = g.last_tick;
        static const bool trace = std::getenv("RAC1_NET_EXEC_TRACE") != nullptr;
        if (trace) std::printf("[net] executed=%lld frame=%llu time_us=%llu\n", static_cast<long long>(g.last_tick),
                               game_frame, static_cast<unsigned long long>(now_us()));
        dump_at_tick(static_cast<uint32_t>(g.last_tick));  // (testing: RAC1_NET_DUMP_TICKS)
        iop_describe_at(static_cast<uint32_t>(g.last_tick));  // (testing: RAC1_NET_IOP_DESCRIBE)
        watch_at_tick(static_cast<uint32_t>(g.last_tick));  // (testing: RAC1_NET_WATCH)
        ring_at_tick(static_cast<uint32_t>(g.last_tick));   // (testing: RAC1_NET_RING)
        // testing: RAC1_NET_LEAVE_AT=<tick> has a guest leave the session after that tick and end its run (the others
        // play on: their hero for it leaves, docs/multi-hero-n.md 11)
        if (static const char* leave = std::getenv("RAC1_NET_LEAVE_AT");
            leave != nullptr && !lead() && static_cast<uint32_t>(g.last_tick) == std::strtoul(leave, nullptr, 10)) {
            std::printf("[net] after tick %lld: this guest leaves the session (RAC1_NET_LEAVE_AT)\n", static_cast<long long>(g.last_tick));
            std::fflush(stdout);
            g.session->leave(now_us());
            std::fflush(stderr);
            std::_Exit(0);  // (at once: the session's goodbye sent, nothing of this machine's game matters to the others)
        }
#if defined(__WIIU__)
        const bool later = g.driver == NetDriver::kHeroes && players_sim_hash_later() && dump_on_desync() == nullptr &&
                           ls.checksum_due(static_cast<uint32_t>(g.last_tick)) && !parts_due(static_cast<uint32_t>(g.last_tick));
        later_hash_told(ls, ls.checksum_due(static_cast<uint32_t>(g.last_tick)));  // (the one before it first: they are told in their order)
        if (later) {
            players_range_dump(static_cast<unsigned long long>(g.last_tick));
            players_sim_hash_begin(static_cast<uint32_t>(g.last_tick));
        } else
#endif
        if (ls.checksum_due(static_cast<uint32_t>(g.last_tick))) {  // (two heroes: the simulation's hash, each machine draws its own view)
            if (g.driver == NetDriver::kHeroes && parts_due(static_cast<uint32_t>(g.last_tick)))  // (testing: RAC1_NET_PARTS)
                players_log_parts("tick", static_cast<unsigned long long>(g.last_tick));
            if (g.driver == NetDriver::kHeroes) players_range_dump(static_cast<unsigned long long>(g.last_tick));
            std::vector<uint64_t> parts;
            const uint64_t h = g.driver == NetDriver::kHeroes ? players_sim_hash(&parts) : state_hash();
            if (!parts.empty()) {  // (the last 16 checksums' parts: what differs is named when one does, kMsgParts2)
                g.parts_kept[static_cast<uint32_t>(g.last_tick)] = std::move(parts);
                while (g.parts_kept.size() > 16) g.parts_kept.erase(g.parts_kept.begin());
            }
            ls.report_checksum(static_cast<uint32_t>(g.last_tick), h);
            // (the hashes this machine reported, the last 64: an out-of-sync line names this machine's own, so two machines'
            // lines show whether the reported hashes differ where the parts did not, multi-hero-n.md 14.8)
            g.reported[static_cast<uint32_t>(g.last_tick)] = h;
            while (g.reported.size() > 64) g.reported.erase(g.reported.begin());
            if (dump_on_desync() != nullptr && g.driver == NetDriver::kHeroes) {  // (testing: the moby records kept, the last 4)
                Play::Kept& k = g.kept[static_cast<uint32_t>(g.last_tick)];
                k.bytes = players_moby_bytes(k.first);
                sound_state_flush();  // (RAC1_SOUND_STATE=native: its host copy to the EE bytes first)
                {
                    const auto* sb = static_cast<const uint8_t*>(ee_ram_ptr_read(0x0013e550u));
                    k.sound.assign(sb, sb + 0xd90);
                }
                k.iop = snd989_iop_describe();
                while (g.kept.size() > 4) g.kept.erase(g.kept.begin());
            }
            if (std::getenv("RAC1_NET_TEST_HASH"))
                std::printf("[net-test] hash tick=%lld %016llx\n", static_cast<long long>(g.last_tick), static_cast<unsigned long long>(h));
            if (g.driver == NetDriver::kHeroes && parts_due(static_cast<uint32_t>(g.last_tick))) {
                std::fprintf(stderr, "[net] tick %lld: reported %016llx\n", static_cast<long long>(g.last_tick), static_cast<unsigned long long>(h));
                // (the game's IOP at each checksum tick of the window: where it starts to part, 14.21)
                std::fprintf(stderr, "[net] tick %lld: game IOP: %s\n", static_cast<long long>(g.last_tick), snd989_iop_describe().c_str());
            }
        }
    }
    // A Shared traveller leaves only after confirming the private map.
    // Wait out an admission or repair, and recheck in the live world,
    // never against the menu's private RAM. Room teardown notifies peers
    // and restores this machine's own hero before the planet load.
    if (g.departing && (coop_events() || (g.room && !tx.barrier.id && !g.resync_want && g.resync_tick < 0))) {
        const int to = std::exchange(g.departing, 0) - 1;
        const uint32_t mod = std::exchange(g.departing_mod, 0);
        const bool alone = g.room != 0;
        if (planet() != g.flight_origin || !can_fly_to(to, mod)) {
            std::printf("[flight] from %u to %d (level mod %08x) cannot leave now: planet %u\n", g.flight_origin, to, mod, planet());
            trip_say(Txt::kTripOff);
        } else {
            if (alone) {
                std::printf("[trip] Shared member=%u hero=%d from=%u to=%d after tick %lld\n",
                            unsigned(g.session->member()), my_player(), planet(), to, static_cast<long long>(g.last_tick));
                room_end("this machine confirmed a flight");
                room_end_now(game_frame);
            } else {
                room_menu_drop("leaving together");
            }
            // (as travel_step: the level mod's level chosen before the change, or its base level loads; the game's own too)
            if (mod != 0) level_slots_choose_id(level_slots_id_of_key(mod));
            else level_slots_choose_own();
            level_change_request(0, to);
            level_exit_to(to);
            if (alone) return true;  // room_end_now released ls
        }
    }
    // Clear the same request on every peer. Only its owner sees the map.
    if (events_on() && g.driver == NetDriver::kHeroes) {
        int who = players_boarder();
        // (testing: RAC1_FREE_BOARD_AT=<hero>@<tick> on every machine of the room: that hero boards at that tick, as if it
        // had asked at the ship)
        // (several, comma separated: <hero>@<tick>,<hero>@<tick>, each at its tick)
        if (static const char* b = std::getenv("RAC1_FREE_BOARD_AT"); b != nullptr)
            for (const char* e = b; e != nullptr && *e != 0; e = std::strchr(e, ',') ? std::strchr(e, ',') + 1 : nullptr)
                if (const char* at = std::strchr(e, '@'); at != nullptr && (std::strchr(e, ',') == nullptr || at < std::strchr(e, ',')) &&
                                                          ls.tick() == std::strtoul(at + 1, nullptr, 10))
                    who = std::atoi(e);
        if (who != 0) {
            ee_write<int32_t>(ovl_xlate_data(0x0015f630u), 0);
            if (who == my_player() && !g.trip.serial()) room_menu_open(who, kShipMap);
        }
    }
    {  // testing: RAC1_NET_PART_AT=<tick>: this machine alone moves player 1 at that tick, so the worlds part (25)
        static const char* part = std::getenv("RAC1_NET_PART_AT");
        if (part != nullptr && ls.tick() == std::strtoul(part, nullptr, 10)) {
            hero_view().pos.x = hero_view().pos.x + 2.0f;
            std::printf("[net] tick %u: player 1 moved on this machine alone (RAC1_NET_PART_AT)\n", ls.tick());
            std::fflush(stdout);
            part = nullptr;
        }
    }
    reload_step(game_frame, false);  // (Co-op: a /reload applied at the last tick, after its hash: the same frame boundary on every machine)
    if (!resync_step()) return false;
    if (g.drop_in && !joins_at(ls.tick())) {  // (drop-in: a join at this tick not done yet, docs/multi-hero-n.md 14)
        ++g.stalls;
#if !defined(__WIIU__)  // (net_play_wait_inputs waits, the lock not held)
        std::this_thread::sleep_for(std::chrono::microseconds(500));
#endif
        return false;
    }
    fixes_end_duel(ls.tick());  // (every machine at the same point of the tick)
#if defined(__WIIU__)
    if (static uint32_t s_late_tick = UINT32_MAX; ls.tick() != s_late_tick) {  // (once a tick, as it is first asked for)
        s_late_tick = ls.tick();
        const int late = late_of(ls);
        g_room_late.store(late, std::memory_order_relaxed);
        ++g_step_times.late[std::clamp(late + 4, 0, 10)];
    }
#endif
    if (ls.needs_input()) {
        std::vector<uint8_t> mine(ls.local_count() * kRecord, 0);
        if (!mine.empty() && coop_events()) trip_pad(my_player(), g_host_pad_packet);
        if (!mine.empty()) make_record(mine.data(), g.driver == NetDriver::kHeroes);
        if (!mine.empty() && events_on() && lead()) mine[6] |= static_cast<uint8_t>(membership::sequence(g.seq_given) << 2);  // (F4d: the events' number; Co-op online too)
        if (!mine.empty() && g.room == 0 && !coop_events() && g.driver == NetDriver::kHeroes && !g.free_mode && !g.cmd_out.empty()) {  // (a chat command in a record: only where no events' number uses the bits, never now that Co-op over the network has them)
            mine[6] |= static_cast<uint8_t>((g.cmd_out.front() & 31) << 2);
            g.cmd_out.pop_front();
        }
        // (heroes: this machine's other local players, each from its own source, docs/multi-hero-n.md 13; other drivers:
        // one pad here, the others idle)
        for (size_t i = 1; i < mine.size() / kRecord && g.driver == NetDriver::kHeroes; ++i) {
            uint8_t pk[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
            players_local_packet(static_cast<int>(i), pk);
            if (coop_events()) trip_pad(hero_of_slot(ls.local_slots()[i]), pk);
            make_record_of_packet(mine.data() + i * kRecord, pk);
        }
        ls.submit(mine.data());
        // (the lead grew: one more record, the same buttons and sticks; what is done once, the PC's next / previous item and
        // the mouse's movement, is not done again)
        if (ls.needs_input()) {
            for (size_t i = 0; i < mine.size(); i += kRecord) {
                PadRecord again = pad_record_decode(mine.data() + i);
                again.flags &= static_cast<uint8_t>(~(kPadRecordNext | kPadRecordPrev));
                if (g.room == 0 && !coop_events()) again.flags &= static_cast<uint8_t>(~0x7cu);  // (Co-op: a chat command is done once, in the first record)
                for (auto& look : again.look) look = 0;
                pad_record_encode(again, mine.data() + i);
            }
            ls.submit(mine.data());
        }
        static uint32_t s_lead = 0;
        if (ls.lead() != s_lead) {
            if (s_lead != 0) std::printf("[net] tick %u: this machine's inputs %u ticks ahead (%u before)\n", ls.tick(), ls.lead(), s_lead);
            s_lead = ls.lead();
        }
    }
    std::vector<uint8_t> all;
    uint32_t tick = ls.tick();
    if (!g.held_all.empty()) {  // (F4d: a tick held for an event: its records again)
        all.swap(g.held_all);
        tick = g.held_tick;
    } else if (!ls.advance(all)) {
        ++g.stalls;
#if !defined(__WIIU__)  // (net_play_wait_inputs waits, the lock not held)
        std::this_thread::sleep_for(std::chrono::microseconds(500));  // (a headless run waits here for the others' records)
#endif
        return false;
    }
    if (!room_seq_take(all, game_frame, tick, false)) {  // (F4d: an event the tick applies has not arrived: held until it has)
        g.held_all.swap(all);
        g.held_tick = tick;
        ++g.stalls;
#if !defined(__WIIU__)  // (net_play_wait_inputs waits, the lock not held)
        std::this_thread::sleep_for(std::chrono::microseconds(500));
#endif
        return false;
    }
    room_seq_take(all, game_frame, tick, true);
    if (coop_events()) trip_step(tick, all);
    if (g.driver == NetDriver::kHeroes) {
        online::write_rules(online::applied);
        online::advance_camera_input();
    }
    apply_records(all, ls.slot_count(), g.driver);
    if (g.driver == NetDriver::kHeroes) profile::trace(tick);

    commands_take(all, ls.slot_count(), game_frame);  // (Co-op: the chat commands this tick's records carry)
    ring_at_start(tick);  // (testing: RAC1_NET_RING)
    vsyncs_check(tick);   // (testing: the game's IOP steps of each game frame, multi-hero-n.md 14.18)
    fixes_at(tick);       // (the session's rules given for this tick)
    iop_trace_at(tick);   // (testing: RAC1_NET_IOP_TRACE, 14.23)
    if (uint32_t ra = 0; g.driver == NetDriver::kHeroes && ring_on(ra)) players_query_tick(tick);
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
#if defined(__WIIU__)
        step_times_line(tick);
#endif
        std::fflush(stdout);
    }
    return true;
}

bool net_play_mode_notice(bool free_mode) {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (!g.session || !g.session->is_host()) return false;
    const uint8_t b = free_mode ? 1 : 0;
    return reliable(kAllMembers, kMsgMode, &b, 1);
}


bool net_play_room_action(uint16_t kind, uint32_t id, uint64_t value) {
    std::lock_guard<std::mutex> lock(g.mutex);
    return room_action_locked(kind, id, value);
}
namespace {
bool room_action_locked(uint16_t kind, uint32_t id, uint64_t value) {
    if (!events_on() || !g.session || g.phase != Phase::kPlaying) return false;
    const uint32_t mod = kind == kTripLevelOffer ? uint32_t(value >> 32) : 0;
    if (g.room && (kind == kTripOffer || kind == kTripLevelOffer || kind == kTripVote)) {
        // Private intent only. No vote or remote command can move a Shared player.
        const int to = int(id & 0xffff);
        if (kind == kTripVote || int(id >> 16) != my_player() || uint32_t(value) != planet() || (mod != 0 && !level_slots_key_on(mod, to)) ||
            to < (mod != 0 ? 0 : 1) || to >= 19 || g.departing) return false;
        g.departing = to + 1;
        g.departing_mod = mod;
        g.flight_origin = uint32_t(value);
        return true;
    }
    if (kind == kTripLevelOffer && !trip_levels_known()) {
        trip_say(Txt::kTripOldVersion);
        return false;
    }
    ProgressEvent ev;
    ev.kind = kind;
    ev.id = id;
    ev.value = value;
    if (lead()) {
        g.actions.push_back(ev);
        return true;
    }
    uint8_t b[14];
    put_le(b, kind);
    put_le(b + 2, id);
    put_le(b + 6, value);
    // (to the lead: a room's host, or the session's host in Co-op over the network, where g.room_host is nobody's: a guest's
    // action went nowhere, its /respawn and what its own pause menu changed never reached the others, run T4a of 19/12)
    return reliable(lead_member(), kMsgAction, b, sizeof b);
}

}  // namespace

namespace {
// The chat as the player saw it, kept across sessions (Daino, 19/12: the chat must not go with a session that ends between
// worlds, at a rejoin, or with a room): every line a session's chat had, in the order they came, numbered here (ChatLine::number
// is this list's, from 1, not a host's). A session's lines are taken by their host's number, so the earlier lines a later chat of
// the same session asks for again are not taken twice. RAC1_CHAT_LOG=1 (or a file's path) also writes them to a text file:
// <data folder>/chat/<date>.txt, one "hh:mm:ss name: text" a line.
struct ChatHistory {
    std::deque<ChatLine> lines;
    uint32_t next = 1;
    const Session* from = nullptr;  // the session the last lines came from
    uint32_t from_last = 0;         // its host's number of the last one taken
    std::FILE* file = nullptr;
    bool file_tried = false;
};
ChatHistory g_hist;
constexpr size_t kHistKept = 60;
void chat_file_line(const ChatLine& l) {
    if (!g_hist.file_tried) {
        g_hist.file_tried = true;
        const char* e = std::getenv("RAC1_CHAT_LOG");
        if (e != nullptr && std::strcmp(e, "0") != 0) {
            std::filesystem::path path = e;
            if (std::strcmp(e, "1") == 0) {
                const std::filesystem::path d = platform::data_dir();
                char day[16];
                const std::time_t now = std::time(nullptr);
                std::strftime(day, sizeof day, "%Y-%m-%d", std::localtime(&now));
                path = (d.empty() ? std::filesystem::path("chat") : d / "chat") / (std::string(day) + ".txt");
            }
            std::error_code ec;
            if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
            g_hist.file = std::fopen(path.string().c_str(), "a");
            std::printf("[mp] chat: %s %s\n", g_hist.file != nullptr ? "written to" : "cannot write", path.string().c_str());
            std::fflush(stdout);
        }
    }
    if (g_hist.file == nullptr) return;
    char at[16];
    const std::time_t now = std::time(nullptr);
    std::strftime(at, sizeof at, "%H:%M:%S", std::localtime(&now));
    std::fprintf(g_hist.file, "%s %s: %s\n", at, l.name.c_str(), l.text.c_str());
    std::fflush(g_hist.file);
}
// (under the lock) the current chat's new lines into the history
void chat_hist_take_locked() {
    if (g.chat == nullptr || g.chat_session == nullptr) return;
    if (g_hist.from != g.chat_session) {
        g_hist.from = g.chat_session;
        g_hist.from_last = 0;
    }
    for (const ChatLine& l : g.chat->lines()) {
        if (l.number <= g_hist.from_last) continue;
        g_hist.from_last = l.number;
        ChatLine c = l;
        c.number = g_hist.next++;
        chat_file_line(c);
        g_hist.lines.push_back(std::move(c));
        if (g_hist.lines.size() > kHistKept) g_hist.lines.pop_front();
    }
}
// (under the lock) the chat, when there is one and its session is the one it was made for. A lobby's chat is checked against the
// lobby's session as it is now before the session is touched: a menu may have reset the lobby since its last frame
bool chat_valid_locked() {
    if (g.chat == nullptr || g.chat_session == nullptr) return false;
    if (g.chat_owner != nullptr && g.chat_probe != nullptr && g.chat_probe() != g.chat_session) {
        chat_hist_take_locked();
        g.chat.reset();
        g.chat_session = nullptr;
        g.chat_owner = nullptr;
        screens_with_chat_locked();
        return false;
    }
    return true;
}
// a command typed where no play runs (the lobby): the words are the play's, the world is none, so the lockstep ones say so
class NoWorldChatGame final : public ChatGame {
public:
    std::string say(Say id, const std::string& arg) override { return g_chat_game.say(id, arg); }
    void reply(const std::string& line) override { g_chat_game.reply(line); }
    bool carry(uint8_t) override { return false; }
    Say respawn_check() override { return Say::kNoGame; }
    void respawn(const Origin&) override {}
    Say reload_check() override { return Say::kNoGame; }
    void reload(const Origin&) override {}
    Say duel_check(const Origin&) override { return Say::kNoGame; }
    void duel(const Origin&) override {}
};
}  // namespace

bool net_play_chat_on() {
    std::lock_guard<std::mutex> lock(g.mutex);
    return chat_valid_locked() && !g.chat_session->ended();
}
// The chat's copy on the network server (docs/multiplayer.md, "The chat on the server"; engine rac/net/chat_archive.h): the host's
// choice, off by default. Turned on, the host first says the notice line (kChatArchiveMark + the server: every machine shows it
// as the game's own line, in its language), then the lines after it go to the server; turned off, the copy ends with a line.
namespace {
struct ChatArchiveWant {
    bool on = false;
    std::string server, title, build, mode;
} g_archive_want;
#ifdef RAC1_CHAT_ARCHIVE
std::unique_ptr<rac::net::ChatArchive> g_archive;
uint32_t g_archive_from = 0;  // (the lines after this number are the copy's: the notice and what follows)
const void* g_archive_chat = nullptr;  // (the chat it copies: a new session's chat numbers again)
#endif
}  // namespace
bool net_play_chat_archive_offered() {
#ifdef RAC1_CHAT_ARCHIVE
    return true;
#else
    return false;
#endif
}
void net_play_chat_archive_want(bool on, const std::string& server, const std::string& title, const std::string& build, const std::string& mode) {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (on != g_archive_want.on) std::printf("[mp] chat on the server: %s by the host (%s)\n", on ? "on" : "off", server.c_str()), std::fflush(stdout);
    g_archive_want = {on, server, title, build, mode};
}
bool net_play_chat_archive_wanted() {
    std::lock_guard<std::mutex> lock(g.mutex);
    return g_archive_want.on;
}
std::string net_play_chat_archive_state() {
    std::lock_guard<std::mutex> lock(g.mutex);
#ifdef RAC1_CHAT_ARCHIVE
    if (g_archive == nullptr) return {};
    using S = rac::net::ChatArchive::State;
    if (g_archive->state() == S::kOff) return "off: " + g_archive->problem();
    return (g_archive->state() == S::kOn ? "on" : "opening") + (g_archive->problem().empty() ? std::string() : ": " + g_archive->problem());
#else
    return {};
#endif
}
namespace {
// each frame, after the chat's update: the host's copy begun, fed or ended as the host wants it
void chat_archive_update_locked(uint64_t now) {
#ifdef RAC1_CHAT_ARCHIVE
    const bool host = chat_valid_locked() && g.chat_session->is_host();
    if (g_archive != nullptr && (!host || g_archive_chat != g.chat.get())) {
        std::printf("[mp] chat on the server: ended (%s), %llu lines kept\n", host ? "a new chat" : "not the host's chat any more",
                    static_cast<unsigned long long>(g_archive->stats().sent));
        g_archive.reset();
    }
    if (!host) return;
    static bool env_done = false;  // (testing: RAC1_CHAT_ARCHIVE=1 at the host, its server RAC1_CHAT_ARCHIVE_SERVER: on from the start)
    if (!env_done) {
        env_done = true;
        if (const char* e = std::getenv("RAC1_CHAT_ARCHIVE"); e != nullptr && std::atoi(e) != 0) {
            const char* srv = std::getenv("RAC1_CHAT_ARCHIVE_SERVER");
            g_archive_want = {true, srv != nullptr ? srv : rac::net::kDefaultDirectory, "RAC1 test", "test", "test"};
            std::printf("[mp] chat on the server: on by RAC1_CHAT_ARCHIVE\n");
        }
    }
    const std::deque<ChatLine>& lines = g.chat->lines();
    if (g_archive_want.on && g_archive == nullptr) {
        g_archive_from = lines.empty() ? 0 : lines.back().number;
        g.chat->say(std::string(kChatArchiveMark) + g_archive_want.server);  // (the notice: before any line of the copy)
        rac::net::ChatArchiveConfig c;
        c.game_id = 1;  // (RAC_GAME_ID)
        c.server = g_archive_want.server.empty() ? std::string(rac::net::kDefaultDirectory) : g_archive_want.server;
        if (const char* k = std::getenv("RAC1_CHAT_ARCHIVE_KEY")) c.key = k;
        c.title = g_archive_want.title;
        c.build = g_archive_want.build;
        c.mode = g_archive_want.mode;
        g_archive = std::make_unique<rac::net::ChatArchive>(std::move(c));
        g_archive_chat = g.chat.get();
        std::printf("[mp] chat on the server: begun on %s, from line %u\n", g_archive_want.server.c_str(), g_archive_from + 1);
        std::fflush(stdout);
    } else if (!g_archive_want.on && g_archive != nullptr) {
        g.chat->say(kChatArchiveEndMark);
        std::deque<ChatLine> copy;
        for (const ChatLine& l : g.chat->lines())
            if (l.number > g_archive_from) copy.push_back(l);
        g_archive->update(copy, now);  // (the end line too, if the chat has it numbered already)
        std::printf("[mp] chat on the server: ended by the host, %llu lines kept\n", static_cast<unsigned long long>(g_archive->stats().sent));
        std::fflush(stdout);
        g_archive.reset();
        return;
    }
    if (g_archive == nullptr) return;
    std::deque<ChatLine> copy;
    for (const ChatLine& l : lines)
        if (l.number > g_archive_from) copy.push_back(l);
    const auto before = g_archive->state();
    g_archive->update(copy, now);
    if (g_archive->state() != before) {
        std::printf("[mp] chat on the server: %s%s%s\n", g_archive->state() == rac::net::ChatArchive::State::kOn ? "on" : "off",
                    g_archive->problem().empty() ? "" : ": ", g_archive->problem().c_str());
        std::fflush(stdout);
    }
#else
    (void)now;
#endif
}
}  // namespace
// ---- the players' screens (mp_screens.h, docs/multiplayer-screens.md) ----
namespace {
std::shared_ptr<rac::net::ScreenFeed> screen_feed() {
    static const auto feed = std::make_shared<rac::net::ScreenFeed>();
    return feed;
}
// (under the lock) one for the chat's session, whenever that changes; what this machine shared ends with it
void screens_with_chat_locked() {
    g.screens.reset();
    if (g.chat != nullptr && g.chat_session != nullptr) g.screens = std::make_unique<rac::net::ScreenShare>(*g.chat_session, screen_feed());
}
#if defined(__WIIU__)
// (the thread that rebuilds the others' pictures is made at the first one's packets: ports/wiiu/game/wiiu_threads.cpp has it run where the game leaves time)
bool screens_take_low(const SessionEvent& e) {
    rac1_wiiu_threads_low(true);
    const bool taken = g.screens->on_event(e);
    rac1_wiiu_threads_low(false);
    return taken;
}
#endif
void screens_update_locked() {
    if (g.screens == nullptr) return;
    g.screens->update(now_us());
    static uint64_t told = 0;  // (the log: what this machine's screen costs, while somebody watches)
    if (g.screens->kbps() > 0 && now_us() - told > 10'000'000) {
        told = now_us();
        const auto& st = g.screens->stats();
        std::printf("[mp] screen: %d kbit/s now, %llu pictures, %llu KB sent, %llu KB passed on, %llu dropped, %llu refused\n", g.screens->kbps(),
                    static_cast<unsigned long long>(st.pictures_sent), static_cast<unsigned long long>(st.bytes_sent / 1024),
                    static_cast<unsigned long long>(st.passed_on / 1024), static_cast<unsigned long long>(st.dropped), static_cast<unsigned long long>(st.refused));
        std::fflush(stdout);
    }
}
}  // namespace
rac::net::ScreenFeed& net_play_screen_feed() { return *screen_feed(); }
void net_play_with_screens(const std::function<void(rac::net::ScreenShare*, bool)>& with) {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (!chat_valid_locked() || g.screens == nullptr || g.chat_session->ended()) return with(nullptr, false);
    const bool was = g.screens->offering();
    with(g.screens.get(), !g.screens->available() && g.chat_session->member() != kNoMember);
    if (g.screens->offering() == was) return;
    std::printf("[mp] screen: %s\n", was ? "no longer shared" : "shared with the other players");
    std::fflush(stdout);
}

bool net_play_chat_say(const std::string& text) {
    std::lock_guard<std::mutex> lock(g.mutex);
    return chat_valid_locked() && g.chat->say(text);
}
bool net_play_chat_command(const std::string& text) {
    if (text.empty() || text[0] != '/') return false;
    Origin me;
    bool world = false;
    {
        std::lock_guard<std::mutex> lock(g.mutex);
        const bool together = g.session != nullptr && g.phase == Phase::kPlaying && g.lockstep != nullptr && g.driver == NetDriver::kHeroes;
        me.hero = together ? my_player() : 1;
        me.name = g.session != nullptr ? command_name(me.hero, !together) : std::string();
        world = g.phase != Phase::kOff;  // (no play yet: the lobby's chat)
    }
    if (!world) {
        NoWorldChatGame none;
        return chat_command_typed(none, text, me);
    }
    return chat_command_typed(g_chat_game, text, me);
}
std::vector<ChatLine> net_play_chat() {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (chat_valid_locked()) chat_hist_take_locked();
    return {g_hist.lines.begin(), g_hist.lines.end()};
}

bool net_play_chat_session(Session* session, const void* owner, Session* (*probe)()) {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (g.chat != nullptr && g.chat_owner != nullptr && (session == nullptr || g.chat_session != session || g.chat_owner != owner)) {
        chat_hist_take_locked();
        std::printf("[mp] chat: off (%s), %zu lines kept\n", session == nullptr ? "the lobby's session ended" : "the lobby's session was replaced",
                    g_hist.lines.size());
        std::fflush(stdout);
        g.chat.reset();
        g.chat_session = nullptr;
        g.chat_owner = nullptr;
        screens_with_chat_locked();
    }
    if (session == nullptr) return false;
    if (g.chat == nullptr) {
        g.chat = std::make_unique<Chat>(*session);
        g.chat_session = session;
        g.chat_owner = owner;
        g.chat_probe = probe;
        screens_with_chat_locked();
    } else if (g.chat_session == session && g.chat_owner == nullptr) {  // (made by net_play_start for this session: the lobby's from now on)
        g.chat_owner = owner;
        g.chat_probe = probe;
    } else if (g.chat_session != session) {
        return false;  // (a play's own, of another session)
    }
    return g.phase == Phase::kOff;  // (a play polls the session's events itself: pump_locked)
}
bool net_play_chat_event(const SessionEvent& e) {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (g.phase != Phase::kOff || !chat_valid_locked()) return false;
    if (g.chat->on_event(e)) return true;
#if defined(__WIIU__)
    if (g.screens && screens_take_low(e)) return true;
#else
    if (g.screens && g.screens->on_event(e)) return true;
#endif
    return false;
}
void net_play_chat_update(uint64_t now) {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (g.phase == Phase::kOff && chat_valid_locked()) {
        g.chat->update(now);
        screens_update_locked();
        chat_archive_update_locked(now);
    }
}

std::string net_play_hero_name(int hero) {
    std::lock_guard<std::mutex> lock(g.mutex);
    if (g.session == nullptr || hero < 1) return {};
    const uint8_t slot = slot_of_hero(hero);
    for (const SessionPlayer& p : g.session->roster().players)
        if (p.slot == slot) return p.name;
    return {};
}

NetPlayStatus net_play_status() {
    std::lock_guard<std::mutex> lock(g.mutex);
    NetPlayStatus st;
    st.active = g.phase != Phase::kOff;
    st.resyncs = g.resyncs;
    st.phase = phase_name(g.phase);
    st.message = g.message;
    st.word = g.word;
    st.word_arg = g.word_arg;
    if (g.driver == NetDriver::kHeroes && g.phase == Phase::kPlaying) {
        st.my_player = my_player();
        if (!boot_active() && ee_read<int32_t>(ovl_xlate_data(0x0015f5c4u)) == 3) st.paused_by = players_menu_player();
    }
    if (g.end_menu_ours && g.end_waiting_at != 0 && g.game_frame <= g.end_waiting_at + 2 && g.session != nullptr) {
        st.end_waiting = true;  // (F8 part 2: "NAME is choosing...")
        for (const SessionPlayer& p : g.session->roster().players)
            if (p.member == g.ending_by && p.local_index == 0) st.end_chooser = p.name;
    }
    st.driver = g.driver;
    st.free_mode = g.free_mode;
    st.independent = g.independent;
    st.room = g.room;
    st.coop_own = coop_events();
    st.arriving = g.phase == Phase::kFree && g.arriving;
    if (st.coop_own && g.trip.serial()) {
        st.trip = g.trip.serial();
        st.destination = g.destination;
        st.destination_mod = g.destination_mod;
        st.accepted = std::popcount(g.trip.agreed());
        st.voters = std::popcount(g.trip.required());
    }
    st.pages_moved = g.pages_moved;
    st.playing = g.lockstep != nullptr;
    if (g.lockstep) st.tick = g.lockstep->tick();
    st.frames = g.frames;
    st.stalls = g.stalls;
    st.desyncs = g.desyncs;
    st.last_desync = g.last_desync;
    st.progress_recorded = progress_map_stats().recorded;
    st.progress_applied = progress_map_stats().applied;
    if (g.presence && g.session) {
        for (const PresenceEntry& x : g.presence->table()) {
            NetPlayStatus::Where w;
            for (const SessionPlayer* p : g.session->roster().of_member(x.member)) w.name += (w.name.empty() ? "" : ", ") + p->name;
            if (w.name.empty()) w.name = "member " + std::to_string(x.member);
            w.level = x.level;
            w.mode = x.state;
            w.me = x.member == g.session->member();
            st.where.push_back(std::move(w));
        }
    }
    return st;
}

}  // namespace rac1::mp
