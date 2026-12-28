// The save system's calls on the game's side (save_system.h): the port's items of a slot, and in the r1s form the answers to
// the game's save menus in place of the card machine.
#include <game/save/save_system.h>

#include <game/enhance/advanced.h>
#include <game/enhance/online_options.hpp>
#include <game/enhance/voice_language.h>
#include <game/lib/libmc.h>
#include <game/ovl/memory_card.h>
#include <game/ovl/level_change.h>
#include <game/ovl/memory_card_ops.h>
#include <game/ovl/music_streams.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <host/level_slots.h>
#include <host/mod_code.h>
#include <host/quick_rings.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>

namespace rac1::save_system {

namespace {
namespace fs = std::filesystem;

constexpr uint32_t S = 0x0013d290;    // the save block (memory_card_ops.cpp)
constexpr uint32_t DIR = 0x0013d1d0;  // "/BASCUS-97199RATCHET": the name the game made from the disc's serial
constexpr uint32_t TOC = 0x00137b80;  // the disc's table of contents: +0x10 / +0x14 save_game.bin's sector / count
constexpr uint32_t GAME_BLOCK = 0x0014eed0, LEVEL_BLOCK = 0x001506d0;  // a save's two blocks as read / written
constexpr int32_t kNotFound = -4;
constexpr int32_t kFreeClusters = 8000;  // the room answered: an empty 8 MB card's free clusters

// orig: (host) a string of the game's memory
std::string ee_text(uint32_t a) {
    std::string s;
    for (; s.size() < 64; ++a) {
        const char c = static_cast<char>(ee_read<uint8_t>(a));
        if (c == 0) break;
        s += c;
    }
    return s;
}

// orig: (host) the card path of slot `slot`'s items: the game's directory + "/save<N>.pc"
std::string items_path(int slot) { return ee_text(DIR) + "/save" + std::to_string(slot) + ".pc"; }

// The r1s form's answers. The card machine's rhythm is kept call for call: a step that sends a card command makes the
// next call the command's answer (sceMcSync: the command and its result at +0xb8 / +0xbc), a step that sends none clears
// that; a command sent while one is unanswered is refused and the step tried again. The commands are answered from the
// slots held here (each slot as the card form's save<N>.bin / save<N>.pc) instead of the virtual card.
struct Menus {
    bool inserted = false;  // the slots read (a card inserted)
    std::string game_dir;   // "BASCUS-97199RATCHET"
    Slots slots{};          // per slot: its save<N>.bin and save<N>.pc as the card form would hold them
    bool sync = false;      // the next call answers the command sent (the card machine's +0xcc)
    bool cmd_on = false;    // a command sent, not answered yet
    int32_t cmd = 0, result = 0;
    uint32_t step = 0;      // the operation's step (the card machine's +0xd8)
    int32_t file = -1;      // the slot whose file is open
    uint32_t pos = 0;       // its position
    bool written = false;   // written since its opening
    std::vector<uint8_t> data;  // its bytes
    int32_t store = -1;     // a slot written, stored when its items come (advanced_save_written)
    bool stored = false;    // the last store written
    SlotFiles before;       // the slot written's files before (put back when it cannot be stored)
};
Menus g_m;
std::optional<Menus> offline, normal;
bool session_host = false, following = false;
std::string own_dir;
constexpr int undecided = -2;
int own_slot = -1;
std::array<SlotSummary, kSlots> personal_slots;

SlotSummary personal_summary(int slot) {
    if (format() == Format::Card) {
        SlotFiles f;
        f.bin = mc_card_file_read(own_dir + "/save" + std::to_string(slot) + ".bin", f.bin_bytes);
        return slot_summary(f);
    }
    if (g_m.inserted) return slot_summary(g_m.slots[slot]);
    // A join from the title may precede the game's first card poll. Only
    // read existing files here. A scan that imports old saves may write.
    for (auto suffix : {"", ".bak", ".tmp"}) {
        auto file = slot_path(saves_dir(), slot);
        save_r1s::Save save;
        if (!save_r1s::read_file(file += suffix, save)) continue;
        SlotFiles f;
        f.bin = static_cast<bool>(save_r1s::encode_bin(save, f.bin_bytes));
        return slot_summary(f);
    }
    return {};
}
int resume_slot = -1;
std::atomic<LocalNotice> notice{LocalNotice::None};
// A pending online command must never resume on a guest's physical card.
std::array<uint32_t, 0x100 / 4> before_join;


// Personalise the *copy*. Changing the card's live bytes would make the next
// read produce different data on each peer. Resolve record ids through this
// overlay's save list so PAL and NTSC use the same path.
bool personalize(SlotFiles& f) {
    save_r1s::Save save;
    if (!save_r1s::decode_bin(f.bin_bytes, save, "recovery") ||
        (f.pc && !save_r1s::decode_pc(f.pc_bytes, save, "recovery"))) return false;
    // Shared can save outside a room, with the session language still in EE.
    const int32_t language = voice_session_own_language();
    const auto& hero = online::owner;
    if (online::coupled) {
        for (auto& item : save.settings)
            if (item.bytes.size() == 1) online::save_value(item.id, item.bytes[0]);
        save.quick_rings.clear();
        save_r1s::Item rings{save_r1s::kItemQuickRings, {1, 0}};
        rings.bytes.insert(rings.bytes.end(), hero.rings.begin(), hero.rings.end());
        save.quick_rings.push_back(std::move(rings));
    }
    for (uint32_t p = OV(0x001845c0); lw(p) != 0; p += 16) {
        const uint32_t base = lwu(p);
        for (auto& record : save.career) {
            if (record.id != lwu(p + 8)) continue;
            const auto replace = [&](uint32_t at, uint32_t value) {
                if (at < base || at - base + 4 > record.bytes.size()) return;
                for (uint32_t k = 0; k < 4; ++k) record.bytes[at - base + k] = static_cast<uint8_t>(value >> (k * 8));
            };
            if (language >= 0) replace(0x15ed88, static_cast<uint32_t>(language));
            if (!online::coupled) continue;
            for (int i = 0; i < 3; ++i) replace(0x15eddc + 4 * i, hero.style[11 + i]);
            replace(0x15ede8, online::device.stereo);
            replace(0x15edec, online::device.music);
            replace(0x15edf0, online::device.effects);
            if (base <= 0x15ee40 && 0x15ee40 - base < record.bytes.size())
                record.bytes[0x15ee40 - base] = online::device.subtitles;
        }
    }
    f.pc = true;
    return save_r1s::encode_bin(save, f.bin_bytes) && save_r1s::encode_pc(save, f.pc_bytes);
}

bool recover(int slot, SlotFiles f) {
    if (!offline || own_slot < 0) return false;
    // Only completed saves reach here. slot_store validates the game records,
    // stages a replacement and keeps a backup. Never mirror deletes or imports.
    if (!f.bin || slot < 0 || slot >= kSlots || own_dir.empty() || !personalize(f)) {
        notice = LocalNotice::SaveFailed;
        std::fprintf(stderr, "[saves] invalid online save %d\n", slot);
        return false;
    }
    // A synchronized save only tells us when and what to save. Its virtual
    // slot (including one in a guest-led room) is never a disk destination.
    const int dest = own_slot;
    const bool copy = slot_store(saves_dir() / "multiplayer-recovery", own_dir, dest, f);
    if (!copy) std::fprintf(stderr, "[saves] cannot update multiplayer recovery slot %d\n", dest);
    const bool ok = format() == Format::R1s ? slot_store(saves_dir(), own_dir, dest, f)
                                           : mc_net_store(own_dir, dest, f.bin_bytes, f.pc_bytes);
    if (!ok) std::fprintf(stderr, "[saves] cannot update local slot %d\n", dest);
    else offline->slots[dest] = std::move(f);
    if (!ok) notice = LocalNotice::SaveFailed;
    else if (!copy) notice = LocalNotice::RecoveryFailed;
    return ok;
}

uint32_t rec(uint32_t field) { return S + static_cast<uint32_t>(lw(S + 0xc4) * 0xb8) + field; }  // orig: (host) the port's record
int32_t slot_of() { return lw(rec(0x14)); }                                                       // orig: (host)

// orig: (host) a command sent: false (nothing done) while one is unanswered
bool send(int32_t cmd, int32_t result) {
    if (g_m.cmd_on) return false;
    g_m.cmd_on = true;
    g_m.cmd = cmd;
    g_m.result = result;
    return true;
}

void stop() {  // orig: (host) the machine's stop: no command, state 0 (polling), port 0
    g_m.sync = false;
    sw(S + 0xd4, 0);
    sw(S + 0xc4, 0);
}

void fail(uint32_t e) {  // orig: (host) an error and its port, then stop
    sw(S + 0xe4, e);
    sw(S + 0xe8, lwu(S + 0xc4));
    stop();
}

// orig: (host) the slot's file opened (a slot without a save shows the game's two list sizes only, as a card's default
// save would); its fd 0, or kNotFound for a slot out of range
int32_t file_open(int32_t slot) {
    if (slot < 0 || slot >= kSlots) return kNotFound;
    g_m.file = slot;
    g_m.pos = 0;
    g_m.written = false;
    const SlotFiles& f = g_m.slots[static_cast<size_t>(slot)];
    if (f.bin) {
        g_m.data = f.bin_bytes;
    } else {
        g_m.data.assign(8, 0);
        const uint32_t a = save_list_size(OV(0x001845c0)), b = save_list_size(OV(0x001848c0));
        for (int i = 0; i < 4; ++i) g_m.data[static_cast<size_t>(i)] = static_cast<uint8_t>(a >> (8 * i));
        for (int i = 0; i < 4; ++i) g_m.data[static_cast<size_t>(4 + i)] = static_cast<uint8_t>(b >> (8 * i));
    }
    return 0;
}

// orig: (host) bytes of the open file into the game's memory; the count read
int32_t file_read(uint32_t buf, int32_t size) {
    const size_t have = g_m.pos < g_m.data.size() ? g_m.data.size() - g_m.pos : 0;
    const uint32_t n = size <= 0 ? 0u : static_cast<uint32_t>(std::min<size_t>(static_cast<size_t>(size), have));
    for (uint32_t i = 0; i < n; ++i) ee_write<uint8_t>(buf + i, g_m.data[g_m.pos + i]);
    g_m.pos += n;
    return static_cast<int32_t>(n);
}

// orig: (host) bytes of the game's memory into the open file; the count written
int32_t file_write(uint32_t buf, int32_t size) {
    const uint32_t n = size <= 0 ? 0u : static_cast<uint32_t>(size);
    if (g_m.pos + n > g_m.data.size()) g_m.data.resize(g_m.pos + n);
    for (uint32_t i = 0; i < n; ++i) g_m.data[g_m.pos + i] = ee_read<uint8_t>(buf + i);
    g_m.pos += n;
    g_m.written = true;
    return static_cast<int32_t>(n);
}

// orig: (host) the open file's position (origin 0 the start, 1 the position, 2 the end)
int32_t file_seek(int32_t offset, int32_t origin) {
    const int64_t base = origin == 1 ? g_m.pos : origin == 2 ? static_cast<int64_t>(g_m.data.size()) : 0;
    g_m.pos = static_cast<uint32_t>(std::max<int64_t>(0, base + offset));
    return static_cast<int32_t>(g_m.pos);
}

// orig: (host) the open file closed: written, the slot's save bytes replaced (stored with its items: save_written)
int32_t file_close() {
    if (g_m.file >= 0 && g_m.written) {
        SlotFiles& f = g_m.slots[static_cast<size_t>(g_m.file)];
        g_m.before = f;
        f.bin = true;
        f.bin_bytes = std::move(g_m.data);
        f.time = std::time(nullptr);
        g_m.store = g_m.file;
    }
    g_m.file = -1;
    g_m.data.clear();
    g_m.written = false;
    return 0;
}

// orig: (host) a slot's files stored into its .r1s; false (a line said) when they were not
bool store_slot(int slot) {
    if (g_m.store == slot) g_m.store = -1;
    const auto& files = g_m.slots[static_cast<size_t>(slot)];
    if (offline) recover(slot, files);
    g_m.stored = offline || (!g_m.game_dir.empty() && slot_store(saves_dir(), g_m.game_dir, slot, files));
    return g_m.stored;
}

// orig: (host) a save written into slot `slot`: the port's items asked for (advanced_save_written: items_write stores the
// slot with them, one file write); stored without new items when none came. False when it could not be stored: the
// slot's save is then the file's again
bool save_written(int slot) {
    g_m.store = slot;
    g_m.stored = false;
    advanced_save_written(slot);
    if (g_m.store == slot) store_slot(slot);
    if (!g_m.stored) g_m.slots[static_cast<size_t>(slot)] = g_m.before;
    return g_m.stored;
}

// The card machine's step for the state `st`, as memory_card_ops.cpp's card_step does it on its success paths, its
// commands answered from the slots held here. The card's own failures (no room, unformatted, a file missing) cannot
// happen; a store that fails answers as the card's close failing (0x2c).
// orig: (host) 0x0024b690's steps, the r1s form
void step(uint32_t st, uint32_t sp) {
    const int32_t bc = lw(S + 0xbc);
    uint32_t d8 = g_m.step;
    switch (st) {
        case 0: {  // the card asked for (sceMcGetInfo)
            if (lw(S + 0xc4) < 0) sw(S + 0xc4, 0);
            if (g_m.cmd_on) return;
            const int32_t r = mc_card_status(lw(rec(0)), lw(rec(4)));
            const bool card = r != -10;
            sw(rec(8), card ? 2u : 0u);
            if (card) {
                sw(rec(0xc), static_cast<uint32_t>(kFreeClusters));
                sw(rec(0x10), 1);
            }
            send(1, r);
            sw(S + 0xd4, 1);
            return;
        }
        case 1:
            if (lw(S + 0xbc) != 0) {
                sw(rec(0x14), static_cast<uint32_t>(-3));
                sw(rec(0x1c), lwu(S + 0xbc));
                sw(rec(0xac), 0xffffffffu);
            }
            {
                const int32_t p = lw(S + 0xc4) + 1;
                sw(S + 0xc4, static_cast<uint32_t>(p));
                sw(S + 0xd4, 0 < p ? 2u : 0u);
            }
            g_m.sync = false;
            return;
        case 2: {  // idle: an operation asked for started on its port
            const int32_t op = lw(S + 0xdc);
            if (op < 0) {
                const int32_t n = lw(S + 0xc4) + 1;
                sw(S + 0xc4, static_cast<uint32_t>(n));
                if (!(n < 0x1f)) {
                    sw(S + 0xd4, 0);
                    sw(S + 0xc4, 0);
                }
                g_m.sync = false;
                return;
            }
            if (lw(S + 0x1c) == 0) {
                const int32_t p = lw(S + 0xe0);
                if (p < 0) {
                    sw(S + 0xe4, 0x271a);
                } else {
                    sw(S + 0xc4, static_cast<uint32_t>(p));
                    sw(S + 0xd4, static_cast<uint32_t>(op));
                    sw(S + 0xe4, 0);
                }
            }
            sw(S + 0xe0, 0xffffffffu);
            sw(S + 0xdc, 0xffffffffu);
            g_m.sync = false;
            return;
        }
        case 3:  // format / unformat: the card is formatted, nothing to do
        case 5:
            g_m.sync = false;
            sw(S + 0xd4, 2);
            return;
        case 4:
        case 6:
            stop();
            return;
        case 7:  // the save's directory: always there
            if (!send(0xc, 0)) return;
            g_m.step = 0;
            sw(S + 0xd4, 8);
            return;
        case 8:  // save0's two sizes checked against the game's lists, then the summaries
            switch (d8) {
                case 0:
                    if (lw(rec(0x14)) < 0) sw(rec(0x14), 0xffffffffu);
                    g_m.sync = false;
                    g_m.step = 1;
                    return;
                case 1:
                    if (g_m.cmd_on) return;
                    send(2, file_open(0));
                    g_m.step = 2;
                    return;
                case 2:
                    g_m.step = 3;
                    g_m.sync = false;
                    return;
                case 3:
                    if (g_m.cmd_on) return;
                    send(5, file_read(rec(0xb0), 8));
                    g_m.step = 4;
                    return;
                case 4:
                    sw(rec(0xac), 0);
                    if (lwu(rec(0xb0)) != save_list_size(OV(0x001845c0))) sw(rec(0xac), lwu(rec(0xac)) + 1);
                    if (lwu(rec(0xb4)) != save_list_size(OV(0x001848c0))) sw(rec(0xac), lwu(rec(0xac)) + 1);
                    g_m.sync = false;
                    g_m.step = 5;
                    return;
                case 5:
                    if (g_m.cmd_on) return;
                    send(3, file_close());
                    g_m.sync = false;
                    sw(S + 0xd4, 0x15);
                    return;
            }
            return;
        case 9:  // the directory and its default saves made: nothing to make, the card's answer at once
        case 0xa:
            sw(S + 0x14, 0xffffffffu);
            sw(S + 0xac, 0);
            sw(S + 0xd4, 0);
            sw(S + 0xc4, 0);
            return;
        case 0xb:  // the save data deleted: the five slots' .r1s (their markers kept)
        case 0xc:
            sw(rec(0x14), static_cast<uint32_t>(-2));
            for (int n = 0; n < kSlots; ++n) {
                g_m.slots[static_cast<size_t>(n)] = SlotFiles{};
                if (!offline && !g_m.game_dir.empty()) slot_store(saves_dir(), g_m.game_dir, n, SlotFiles{});
            }
            stop();
            return;
        case 0xd:  // a save read into the game: the slot +0x14
            if (slot_of() < 0) {
                g_m.sync = false;
                sw(S + 0xe4, 0x13);
                sw(S + 0xd4, 0);
                sw(S + 0xc4, 0);
                return;
            }
            sw(S + 0xc8, 0);
            sw(S + 0xd4, 0xe);
            g_m.step = 0;
            d8 = 0;
            [[fallthrough]];
        case 0xe:
        case 0x17: {  // (0x17: a slot's summary, the slot +0x18)
            const bool summary = lw(S + 0xd4) == 0x17;
            auto short_io = [&](int32_t r) {  // (a short read: the card's code 0x1b, the file closed)
                sw(S + 0xe8, lwu(S + 0xc4));
                sw(S + 0xe4, 0x1b);
                (void)r;
                if (g_m.cmd_on) return;
                send(3, file_close());
                stop();
            };
            switch (d8) {
                case 0:
                    if (g_m.cmd_on) return;
                    send(2, file_open(lw(rec(summary ? 0x18 : 0x14))));
                    g_m.step = d8 + 1;
                    return;
                case 1:
                    if (bc >= 0) {
                        g_m.step = 2;
                        g_m.sync = false;
                        return;
                    }
                    sw(S + 0xe8, lwu(S + 0xc4));
                    sw(S + 0xe4, 0x16);
                    sw(S + 0xc4, 0);
                    sw(S + 0xd4, 0);
                    g_m.sync = false;
                    return;
                case 2:
                    if (g_m.cmd_on) return;
                    send(5, file_read(rec(0xb0), 8));
                    g_m.step = 3;
                    return;
                case 3:
                    if (bc == 8) {
                        g_m.sync = false;
                        g_m.step = 4;
                        return;
                    }
                    short_io(bc);
                    return;
                case 4: {  // the game's block (a summary: from the slot's .r1s header, nothing read)
                    if (summary) {
                        if (g_m.cmd_on) return;
                        send(5, lw(rec(0xb0)));
                        g_m.step = 5;
                        return;
                    }
                    const int32_t n = static_cast<int32_t>(lwu(rec(0xb0)));
                    if (!(n < 0x1801)) debug_trap();
                    if (g_m.cmd_on) return;
                    send(5, file_read(GAME_BLOCK, n));
                    g_m.step = 5;
                    return;
                }
                case 5:
                    if (summary) {
                        const int32_t n = lw(rec(0x18));
                        const SlotSummary m = slot_summary(g_m.slots[static_cast<size_t>(n)]);
                        const uint32_t r = S + static_cast<uint32_t>(n * 0x1c + lw(S + 0xc4) * 0xb8);
                        sw(r + 0x38, m.bad ? 1u : 0u);
                        sw(r + 0x20, static_cast<uint32_t>(m.level));
                        sw(r + 0x24, m.bolts);
                        sw(r + 0x28, m.challenge);
                        sw(r + 0x2c, m.play_time);
                        for (uint32_t i = 0; i < 8; ++i) sb(r + 0x30 + i, m.clock[i]);
                        g_m.step = 8;
                        g_m.sync = false;
                        return;
                    }
                    if (bc == static_cast<int32_t>(lwu(rec(0xb0)))) {
                        sw(rec(0xac), static_cast<uint32_t>(save_block_read(GAME_BLOCK, 0, OV(0x001845c0))));
                        g_m.step = 6;
                        g_m.sync = false;
                        return;
                    }
                    short_io(bc);
                    return;
                case 6: {  // a level's block
                    const int32_t n = static_cast<int32_t>(lwu(rec(0xb4)));
                    if (!(n < 0x1001)) debug_trap();
                    if (g_m.cmd_on) return;
                    send(5, file_read(LEVEL_BLOCK, n));
                    g_m.step = 7;
                    return;
                }
                case 7:
                    if (bc == static_cast<int32_t>(lwu(rec(0xb4)))) {
                        const int32_t bad = save_block_read(LEVEL_BLOCK, lw(S + 0xc8), OV(0x001848c0));
                        sw(rec(0xac), lwu(rec(0xac)) + static_cast<uint32_t>(bad));
                        const int32_t n = lw(S + 0xc8) + 1;
                        sw(S + 0xc8, static_cast<uint32_t>(n));
                        g_m.step = n < 0x14 ? 6u : 8u;
                        g_m.sync = false;
                        return;
                    }
                    short_io(bc);
                    return;
                case 8:
                    if (g_m.cmd_on) return;
                    send(3, file_close());
                    if (!summary) {
                        advanced_save_loaded(slot_of());  // enhancement: the port's items of this save
                        sw(S + 0xc4, 0);
                        sw(S + 0xd4, 0);
                        return;
                    }
                    g_m.sync = false;
                    sw(S + 0xd4, 0x16);
                    return;
            }
            return;
        }
        case 0xf:  // the game saved into its slot (+0x14), when its save is sound
            if (lw(rec(0xac)) != 0) {
                g_m.sync = false;
                sw(S + 0xe4, 0x2717);
                sw(S + 0xd4, 0);
                sw(S + 0xc4, 0);
                return;
            }
            if (slot_of() < 0) {
                g_m.sync = false;
                sw(S + 0xe4, 0x1d);
                sw(S + 0xd4, 0);
                sw(S + 0xc4, 0);
                return;
            }
            g_m.step = 0;
            sw(S + 0xd4, 0x10);
            d8 = 0;
            [[fallthrough]];
        case 0x10:
            switch (d8) {
                case 0:
                    if (g_m.cmd_on) return;
                    send(2, file_open(slot_of()));
                    g_m.step = 1;
                    return;
                case 1:
                    g_m.step = 2;
                    g_m.sync = false;
                    return;
                case 2:  // past the two sizes
                    if (g_m.cmd_on) return;
                    send(4, file_seek(8, 0));
                    g_m.step = 3;
                    return;
                case 3:
                    g_m.step = 4;
                    return;
                case 4:  // the game's block
                    if (g_m.cmd_on) return;
                    send(6, file_write(GAME_BLOCK, static_cast<int32_t>(save_list_size(OV(0x001845c0)))));
                    g_m.step = 5;
                    return;
                case 5:
                    g_m.step = 6;
                    return;
                case 6:  // to the level's place (+0xc8)
                    if (lw(S + 0xc8) == 0) {
                        g_m.step = 8;
                        return;
                    }
                    if (g_m.cmd_on) return;
                    send(4, file_seek(lw(S + 0xc8) * static_cast<int32_t>(save_list_size(OV(0x001848c0))), 1));
                    g_m.step = 7;
                    return;
                case 7:
                    g_m.step = 8;
                    return;
                case 8:  // the level's block
                    if (g_m.cmd_on) return;
                    send(6, file_write(LEVEL_BLOCK, static_cast<int32_t>(save_list_size(OV(0x001848c0)))));
                    g_m.step = 9;
                    return;
                case 9:
                    g_m.step = 0xa;
                    return;
                case 0xa: {
                    if (g_m.cmd_on) return;
                    const int32_t slot = g_m.file;
                    send(3, file_close());
                    if (slot >= 0 && !save_written(slot)) {  // (the save not stored: as the card's close failing)
                        sw(S + 0xe4, 0x2c);
                        sw(S + 0xe8, lwu(S + 0xc4));
                    }
                    sw(S + 0xc4, 0);
                    sw(S + 0xd4, 0);
                    return;
                }
            }
            return;
        case 0x11: {  // save_game.bin read (its step 0x12), as the card machine does it
            level_buffer_room(lwu(TOC + 0x14) << 11, sp + 0x50, sp + 0x54);
            stream_disc_read(lwu(sp + 0x50), lwu(TOC + 0x10), lwu(TOC + 0x14));
            g_m.step = 0x12;
            g_m.sync = false;
            return;
        }
        case 0x12:
            if (lh(0x001516d8) != 0) {
                g_m.sync = false;
                return;
            }
            level_buffer_room(lwu(TOC + 0x14) << 11, sp + 0x58, sp + 0x5c);
            g_m.step = 0x13;
            sw(S + 0xec, lwu(sp + 0x58) + lwu(lwu(sp + 0x58) + 0x10));
            g_m.sync = false;
            return;
        case 0x13:  // a save image (+0xec) written to the slot +0x14
            if (lw(rec(0xac)) != 0) {
                g_m.sync = false;
                sw(S + 0xe4, 0x2718);
                sw(S + 0xd4, 0);
                sw(S + 0xc4, 0);
                return;
            }
            if (slot_of() < 0) {
                g_m.sync = false;
                sw(S + 0xe4, 0x27);
                sw(S + 0xd4, 0);
                sw(S + 0xc4, 0);
                return;
            }
            sw(S + 0xc8, 0);
            sw(S + 0xd4, 0x14);
            g_m.step = 0;
            d8 = 0;
            [[fallthrough]];
        case 0x14:
            if (d8 == 0) {
                if (g_m.cmd_on) return;
                send(2, file_open(slot_of()));
                g_m.step = 1;
                return;
            }
            if (d8 == 1) {
                if (g_m.cmd_on) return;
                const int32_t size = static_cast<int32_t>(save_list_size(OV(0x001845c0)) + save_list_size(OV(0x001848c0)) * 0x14 + 8);
                send(6, file_write(lwu(S + 0xec), size));
                g_m.step = 2;
                return;
            }
            if (d8 == 2) {
                if (g_m.cmd_on) return;
                const int32_t slot = g_m.file;
                send(3, file_close());
                g_m.step = 3;
                g_m.store = slot;
                return;
            }
            if (d8 == 3) {
                const int32_t slot = g_m.store;
                if (slot >= 0 && !save_written(slot)) fail(0x2c);
                else stop();
            }
            return;
        case 0x15:  // the slots' summaries: from slot 0
            sw(S + 0xd4, 0x16);
            sw(rec(0x18), 0xffffffffu);
            sw(S + 0xc8, 0);
            return;
        case 0x16: {  // the next slot (5)
            const int32_t n = lw(rec(0x18)) + 1;
            sw(rec(0x18), static_cast<uint32_t>(n));
            if (n < 5) {
                g_m.step = 0;
                sw(S + 0xd4, 0x17);
                return;
            }
            stop();
            return;
        }
    }
}
}  // namespace

LocalNotice take_local_notice() { return notice.exchange(LocalNotice::None); }

// orig: (host) see save_system.h
void online_begin(bool host) {
    if (offline) return;
    session_host = host;
    own_slot = undecided;
    following = false;
    own_dir = ee_text(DIR);
    if (!own_dir.empty() && own_dir.front() == '/') own_dir.erase(0, 1);
    for (size_t i = 0; i < before_join.size(); ++i) before_join[i] = lwu(S + i * 4);
    for (int i = 0; i < kSlots; ++i) personal_slots[i] = personal_summary(i);
    offline = g_m;
    mc_net_isolate();
}

bool session_export(uint32_t image, uint32_t size) {
    if (session_slot() < 0) return false;
    SlotFiles f;
    f.bin = f.pc = true;
    f.time = std::time(nullptr);
    f.bin_bytes.resize(size);
    ee_copy_out(f.bin_bytes.data(), image, size);
    f.pc_bytes = items_make().pc_bytes();
    return recover(own_slot, std::move(f));
}

void session_slot_summaries() {
    if (!choosing_slot()) return;
    sw(S + 8, 2);
    sw(S + 0xd4, 0);
#if defined(__WIIU__)
    sw(S + 0xc4, 0);  // (the first step's port: idle, the machine counts to 31 there, and that many records past the block are others' memory)
#endif
    sw(S + 0xdc, 0xffffffffu);
    sw(0x15eeb0, 1);
    sw(0x15ee34, 0);
    for (unsigned i = 0; i < kSlots; ++i) {
        const auto& m = personal_slots[i];
        const auto r = S + i * 0x1c;
        sw(r + 0x20, static_cast<uint32_t>(m.level));
        sw(r + 0x24, m.bolts);
        sw(r + 0x28, m.challenge);
        sw(r + 0x2c, m.play_time);
        for (unsigned j = 0; j < m.clock.size(); ++j) sb(r + 0x30 + j, m.clock[j]);
        sw(r + 0x38, m.bad);
    }
}

bool choosing_slot() { return offline && own_slot == undecided; }
int session_slot() { return offline && own_slot >= 0 ? own_slot : -1; }
bool choose_slot(int slot) {
    if (!choosing_slot() || slot < -1 || slot >= kSlots) return false;
    own_slot = slot;
    std::printf("[saves] local session destination %d\n", slot);
    return true;
}

void online_follow(bool value) {
    if (!session_host || !offline || following == value) return;
    following = value;
    if (following) {
        for (size_t i = 0; i < before_join.size(); ++i) before_join[i] = lwu(S + i * 4);
    } else {
        // Resume the host's card and controller after a guest-led room.
        for (size_t i = 0; i < before_join.size(); ++i) sw(S + i * 4, before_join[i]);
        g_m = *offline;
        mc_net_unmount();
        mc_net_isolate();
    }
}

void online_end(bool continuing) {
    if (!offline) return;
    online_follow(false);
    for (size_t i = 0; i < before_join.size(); ++i) sw(S + i * 4, before_join[i]);
    g_m = std::move(*offline);
    offline.reset();
    const int dest = own_slot;
    own_slot = -1;
    const bool selected = continuing && dest != undecided;
    mc_net_unmount(selected);
    if (!selected) return;

    // Discard the virtual command and the old port's polling position.
    // A failed join never reaches here and retains the old solo choice.
    g_m.sync = g_m.cmd_on = false;
    g_m.file = g_m.store = -1;
    for (auto off : {0x1c, 0xac, 0xc4, 0xcc, 0xd4, 0xd8, 0xe4, 0xec}) sw(S + off, 0);
    sw(S + 0xdc, 0xffffffffu);
    sw(S + 0xe0, 0xffffffffu);
    sw(S + 0xc0, dest < 0 ? 0xffffffffu : 0);
    sw(S + 0x14, static_cast<uint32_t>(dest));
    sw(S + 0xf4, dest >= 0);
    sb(S + 0x108, 1);
    sw(0x0015eeb0, 1);
    sw(0x0015eeb4, 0);
    resume_slot = dest;
    if (dest < 0) notice = LocalNotice::AutosaveOff;
    std::printf("[saves] solo autosave destination %d\n", dest);
}

bool resume_baseline(int slot) {
    if (offline || resume_slot < 0) return true;
    const int dest = resume_slot;
    resume_slot = -1;
    if (slot != dest || normal) return true;  // another game has been loaded

    // A fresh slot may be absent, or belong to an entirely different
    // campaign. Seed all planets once, then resume normal two-block saves.
    // Use the regular work buffers while the level-save filters are active.
    SlotFiles f;
    f.bin = f.pc = true;
    f.time = std::time(nullptr);
    f.pc_bytes = items_make().pc_bytes();
    const uint32_t game = OV(0x001845c0), level = OV(0x001848c0);
    const auto a = save_list_size(game), b = save_list_size(level);
    f.bin_bytes.resize(8 + a + 20 * b);
    for (int i = 0; i < 4; ++i) {
        f.bin_bytes[i] = static_cast<uint8_t>(a >> (8 * i));
        f.bin_bytes[4 + i] = static_cast<uint8_t>(b >> (8 * i));
    }
    save_block_write(GAME_BLOCK, 0, game);
    ee_copy_out(f.bin_bytes.data() + 8, GAME_BLOCK, a);
    for (int i = 0; i < 20; ++i) {
        save_block_write(LEVEL_BLOCK, i, level);
        ee_copy_out(f.bin_bytes.data() + 8 + a + i * b, LEVEL_BLOCK, b);
    }
    const bool ok = format() == Format::R1s ? slot_store(saves_dir(), own_dir, dest, f)
                                           : mc_card_store_slot(own_dir, dest, f.bin_bytes, f.pc_bytes);
    if (ok) g_m.slots[dest] = std::move(f);
    else {
        notice = LocalNotice::SaveFailed;
        sw(S + 0xc0, 0xffffffffu);
        sw(S + 0xf4, 0);
        sw(0x0015eeb4, lwu(0x0015eeb4) & ~0x200u);
    }
    return ok;
}

bool items_write(int slot, const std::vector<uint8_t>& bytes) {
    if (format() != Format::R1s) {
        const auto path = items_path(slot);
        if (!mc_card_file_write(path, bytes)) return false;
        if (offline) {
            SlotFiles f;
            f.bin = mc_card_file_read(path.substr(0, path.size() - 3) + ".bin", f.bin_bytes);
            f.pc = true;
            f.pc_bytes = bytes;
            recover(slot, f);
        }
        return true;
    }
    if (slot < 0 || slot >= kSlots || !g_m.inserted) return false;
    SlotFiles& f = g_m.slots[static_cast<size_t>(slot)];
    if (!f.bin) return false;
    f.pc = true;
    f.pc_bytes = bytes;
    return store_slot(slot);
}

// orig: (host) see save_system.h
bool items_read(int slot, std::vector<uint8_t>& out) {
    if (!normal && format() != Format::R1s) return mc_card_file_read(items_path(slot), out);
    if (slot < 0 || slot >= kSlots || !g_m.inserted) return false;
    const SlotFiles& f = g_m.slots[static_cast<size_t>(slot)];
    if (!f.bin || !f.pc) return false;
    out = f.pc_bytes;
    return true;
}

// orig: (host) see save_system.h
void item_owners_init() {
    static bool done = false;
    if (done) return;
    done = true;
    advanced_items_owner_add();
    level_slots_items_owner_add();
    mod_code_items_owner_add();
    quick_rings_items_owner_add();
}

// orig: (host) see save_system.h
bool items_write(int slot, const ItemList& items) { return items_write(slot, items.pc_bytes()); }

// orig: (host) see save_system.h
bool items_read(int slot, ItemList& out) {
    std::vector<uint8_t> d;
    return items_read(slot, d) && ItemList::from_pc(d, out);
}

// orig: (host) see save_system.h
bool items_read(int slot, ItemChunk chunk, std::vector<save_r1s::Item>& out) {
    ItemList all;
    if (!items_read(slot, all)) return false;
    out = all.chunk(chunk);
    return true;
}

// orig: (host) see save_system.h
bool menus_on() { return normal || format() == Format::R1s; }

bool has_recovery(int slot) {
    if (offline || normal || slot < 0 || slot >= kSlots) return false;
    const auto path = slot_path(saves_dir() / "multiplayer-recovery", slot);
    std::error_code ec;
    for (const char* suffix : {"", ".bak", ".tmp"}) {
        auto file = path;
        file += suffix;
        if (fs::is_regular_file(file, ec)) return true;
    }
    return false;
}

// Borrow the normal load operation (including all item owners) for one
// read. No imports from the card, and no new autosave destination.
bool recovery_begin(int slot) {
    if (!has_recovery(slot) || lw(S + 0xdc) >= 0 || lw(S + 0xd4) >= 3) return false;
    Menus recovery;
    recovery.game_dir = ee_text(DIR);
    if (!recovery.game_dir.empty() && recovery.game_dir.front() == '/') recovery.game_dir.erase(0, 1);
    card_slots(saves_dir() / "multiplayer-recovery", recovery.game_dir, {}, {}, recovery.slots);
    if (!recovery.slots[slot].bin) return false;
    recovery.inserted = true;
    normal = std::move(g_m);
    g_m = std::move(recovery);
    sw(S + 0xc0, 0);
    sw(S + 0x14, slot);
    sw(S + 0xe0, 0);
    sw(S + 0xdc, 0xd);
    std::printf("[saves] loading multiplayer recovery slot %d\n", slot);
    return true;
}

bool recovery_end() {
    if (!normal) return false;
    g_m = std::move(*normal);
    normal.reset();
    sw(S + 0xc0, 0xffffffffu);
    sw(S + 0xf4, 0);
    return true;
}

// orig: (host) see save_system.h
void menus_insert(const std::string& card_dir) {
    g_m.inserted = false;
    g_m.slots = Slots{};
    g_m.game_dir = ee_text(DIR);
    if (!g_m.game_dir.empty() && g_m.game_dir[0] == '/') g_m.game_dir.erase(0, 1);
    if (g_m.game_dir.empty() || g_m.game_dir.find('/') != std::string::npos) {
        std::printf("[saves] RAC1_SAVE_FORMAT=r1s: the game's card directory is not known, no saves\n");
        g_m.game_dir.clear();
        return;
    }
    Slots card{};  // the card folder's saves of the game directory (an older version's), for the import
    const fs::path root(card_dir);
    for (int n = 0; n < kSlots; ++n) {
        SlotFiles& f = card[static_cast<size_t>(n)];
        const fs::path base = root / g_m.game_dir / ("save" + std::to_string(n));
        std::error_code ec;
        for (const bool pc : {false, true}) {
            fs::path p = base;
            p += pc ? ".pc" : ".bin";
            if (!fs::is_regular_file(p, ec)) continue;
            std::ifstream in(p, std::ios::binary);
            std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (pc) {
                f.pc = true;
                f.pc_bytes = std::move(d);
            } else {
                f.bin = true;
                f.bin_bytes = std::move(d);
                f.time = std::time(nullptr);
            }
        }
    }
    const fs::path saves = saves_dir();
    const LoadReport rep = card_slots(saves, g_m.game_dir, root, card, g_m.slots);
    g_m.inserted = true;
    std::printf("[saves] the saves: %s (save<N>.r1s; %d read, %d from a .bak or .tmp, %d imported, %d not imported, %d unreadable)\n",
                saves.generic_string().c_str(), rep.from_r1s, rep.from_backup, rep.imported, rep.refused, rep.unreadable);
}

// The card machine's call, the r1s form: the answer to the command sent (its sync), else the state's step (as
// card_machine 0x24b690 does it, memory_card_ops.cpp).
// orig: (host) see save_system.h
void menus_step() {
    static bool said = false;
    if (!said) {
        said = true;
        std::printf("[saves] the save system answers the card's calls (RAC1_SAVE_FORMAT=r1s: the card machine does not run)\n");
        g_m.sync = lw(S + 0xcc) != 0;  // (the machine's word as the game starts with it: set, the first call is an answer)
    }
    if (g_m.sync) {
        if (g_m.cmd_on) {
            sw(S + 0xb8, static_cast<uint32_t>(g_m.cmd));
            sw(S + 0xbc, static_cast<uint32_t>(g_m.result));
            g_m.cmd_on = false;
        }
        g_m.sync = false;
        return;
    }
    const uint32_t st = lwu(S + 0xd4);
    g_m.sync = true;
    if (!(st < 0x18)) return;
    const uint32_t sp = ee_stack_alloc(0x60);
    step(st, sp);
    ee_stack_free(0x60);
}

}  // namespace rac1::save_system
