// See save_r1s.h (the saves' file and the codecs of the game's and the port's save files), docs/formats/README.md
// ("The saves (`.r1s`)").
#include <formats/save_r1s.h>

#include <platform/platform.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <system_error>

namespace rac1::save_r1s {

namespace {

using level_cache::crc32;
using level_cache::fourcc_name;
using level_cache::rd_le16;
using level_cache::rd_le32;

constexpr uint32_t kEndId = 0xffffffffu;      // a block's end record's id
constexpr uint32_t kChecksumLimit = 0x1800;   // the game's checksum covers at most this many bytes
constexpr uint64_t kMaxFile = 64ull << 20;    // (a save is some 60 KB: a bigger file is not one)
constexpr uint32_t kPcMagic = fourcc("R1PC");
constexpr uint16_t kPcVersion = 1;

std::string num(uint64_t v) { return std::to_string(v); }
std::string hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%x", v);
    return b;
}
constexpr uint64_t align4(uint64_t v) { return (v + 3u) & ~uint64_t{3}; }
constexpr uint64_t align16(uint64_t v) { return (v + 15u) & ~uint64_t{15}; }
constexpr uint32_t pad_of(uint64_t size) { return static_cast<uint32_t>((4u - size % 4u) % 4u); }

Result fail(Status s, const std::string& name, const std::string& text) { return {s, name + ": " + text}; }

// Little-endian fields appended byte by byte
struct Out {
    std::vector<uint8_t>& d;
    void u16(uint32_t v) {
        d.push_back(static_cast<uint8_t>(v));
        d.push_back(static_cast<uint8_t>(v >> 8));
    }
    void u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
    void bytes(std::span<const uint8_t> b) { d.insert(d.end(), b.begin(), b.end()); }
    void zeros(size_t n) { d.insert(d.end(), n, uint8_t{0}); }
    void put32(size_t at, uint32_t v) { level_cache::wr_le32(d.data() + at, v); }
};

// A record (u32 id, u32 size, the bytes, the kept padding)
void put_record(Out& o, const Record& r) {
    o.u32(r.id);
    o.u32(static_cast<uint32_t>(r.bytes.size()));
    o.bytes(r.bytes);
    o.bytes(std::span<const uint8_t>(r.pad.data(), pad_of(r.bytes.size())));
}

// An item of a chunk (u32 id, u32 size, the bytes, zeros to a multiple of 4)
void put_item(Out& o, const Item& it) {
    o.u32(it.id);
    o.u32(static_cast<uint32_t>(it.bytes.size()));
    o.bytes(it.bytes);
    o.zeros(pad_of(it.bytes.size()));
}

// A record read at `p` of `b` (at most `limit`, the bytes it may use): false when it does not fit
bool get_record(std::span<const uint8_t> b, size_t& p, size_t limit, Record& r) {
    if (limit > b.size() || p + 8 > limit) return false;
    r.id = rd_le32(&b[p]);
    const uint64_t size = rd_le32(&b[p + 4]);
    const uint32_t pad = pad_of(size);
    if (p + 8 + size + pad > limit) return false;
    r.bytes.assign(b.begin() + static_cast<std::ptrdiff_t>(p + 8), b.begin() + static_cast<std::ptrdiff_t>(p + 8 + size));
    r.pad = {};
    for (uint32_t i = 0; i < pad; ++i) r.pad[i] = b[p + 8 + size + i];
    p += 8 + size + pad;
    return true;
}

// An item of a chunk read at `p`: false when it does not fit or its id or size do not fit a save<N>.pc's u16 fields
bool get_item(std::span<const uint8_t> b, size_t& p, Item& it) {
    if (p + 8 > b.size()) return false;
    const uint32_t id = rd_le32(&b[p]);
    const uint64_t size = rd_le32(&b[p + 4]);
    if (id > 0xffff || size > 0xffff || p + 8 + align4(size) > b.size()) return false;
    it.id = static_cast<uint16_t>(id);
    it.bytes.assign(b.begin() + static_cast<std::ptrdiff_t>(p + 8), b.begin() + static_cast<std::ptrdiff_t>(p + 8 + size));
    p += 8 + align4(size);
    return true;
}

// The list of `save` an item of id `id` belongs in
std::vector<Item>& list_of(Save& save, uint16_t id) {
    switch (id) {
        case kItemLevelMod: return save.level_mods;
        case kItemSession: return save.sessions;
        case kItemPlugin: return save.plugins;
        case kItemQuickRings: return save.quick_rings;
        default: return save.settings;
    }
}

// The known chunks other than CARR and PLNT, with their lists
struct ItemChunk {
    uint32_t id;
    std::vector<Item> Save::*list;
};
constexpr ItemChunk kItemChunks[] = {
    {kSettings, &Save::settings}, {kLevelMods, &Save::level_mods}, {kPlugins, &Save::plugins},
    {kSessions, &Save::sessions}, {kQuickRings, &Save::quick_rings},
};

bool known_chunk(uint32_t id) {
    if (id == kCareer || id == kPlanets) return true;
    for (const ItemChunk& c : kItemChunks)
        if (c.id == id) return true;
    return false;
}

// A block (8-byte header, the records, the end record) appended; its length and checksum filled
void put_block(Out& o, std::span<const Record> records) {
    const size_t start = o.d.size();
    o.zeros(8);
    for (const Record& r : records) put_record(o, r);
    o.u32(kEndId);
    o.u32(0);
    const size_t len = o.d.size() - start - 8;
    o.put32(start, static_cast<uint32_t>(len));
    o.put32(start + 4, block_checksum(std::span<const uint8_t>(o.d).subspan(start + 8, len)));
}

}  // namespace

// orig: (host) see save_r1s.h
const char* status_name(Status s) {
    switch (s) {
        case Status::Ok: return "Ok";
        case Status::Missing: return "Missing";
        case Status::Unreadable: return "Unreadable";
        case Status::Truncated: return "Truncated";
        case Status::BadMagic: return "BadMagic";
        case Status::OldVersion: return "OldVersion";
        case Status::NewerVersion: return "NewerVersion";
        case Status::UnknownFlags: return "UnknownFlags";
        case Status::BadTable: return "BadTable";
        case Status::ChunkPastEnd: return "ChunkPastEnd";
        case Status::HeaderCrc: return "HeaderCrc";
        case Status::ChunkCrc: return "ChunkCrc";
        case Status::NoChunk: return "NoChunk";
        case Status::ChunkVersion: return "ChunkVersion";
        case Status::BadChunk: return "BadChunk";
        case Status::BadBlock: return "BadBlock";
        case Status::BadChecksum: return "BadChecksum";
        case Status::BadArgument: return "BadArgument";
        case Status::WriteFailed: return "WriteFailed";
    }
    return "?";
}

// ---- The summary ----

// orig: (host) see save_r1s.h
uint32_t level_mod_hash(const std::string& level_id) {
    if (level_id.empty()) return 0;
    const uint32_t h = crc32(0, level_id.data(), level_id.size());
    return h != 0 ? h : 1u;  // (0 means none)
}

// orig: (host) see save_r1s.h
bool level_mod_item(const Item& item, std::string& level_id, bool& made_on_it) {
    // u32 version 1, u32 made on it, u32 the level flown from, u32 the id's length, the id, u32 the records' size, the records
    const std::vector<uint8_t>& b = item.bytes;
    if (item.id != kItemLevelMod || b.size() < 16 || rd_le32(&b[0]) != 1) return false;
    const uint64_t n = rd_le32(&b[12]);
    if (16 + n + 4 > b.size()) return false;
    const uint64_t records = rd_le32(&b[16 + n]);
    if (20 + n + records > b.size()) return false;
    level_id.assign(reinterpret_cast<const char*>(&b[16]), static_cast<size_t>(n));
    made_on_it = rd_le32(&b[4]) != 0;
    return true;
}

// orig: (host) see save_r1s.h
std::string plugin_name(const Item& item) {
    // u32 version 1, u32 the folder name's length, the name, the plugin's bytes
    const std::vector<uint8_t>& b = item.bytes;
    if (item.id != kItemPlugin || b.size() < 8 || rd_le32(&b[0]) != 1) return {};
    const uint64_t n = rd_le32(&b[4]);
    if (8 + n > b.size()) return {};
    return std::string(reinterpret_cast<const char*>(&b[8]), static_cast<size_t>(n));
}

// orig: (host) see save_r1s.h
void summary_update(Save& save) {
    Summary& s = save.summary;
    const uint32_t imported = s.flags & Summary::kImported;
    s = Summary{};
    s.flags = imported;
    for (const Record& r : save.career) {
        const uint32_t w = r.bytes.size() >= 4 ? rd_le32(r.bytes.data()) : 0;
        switch (r.id) {
            case kRecordLevel: s.level = static_cast<int32_t>(w); break;
            case kRecordBolts: s.bolts = w; break;
            case kRecordChallenge: s.challenge = w; break;
            case kRecordPlayTime: s.play_time = w; break;
            case kRecordClock: std::copy_n(r.bytes.begin(), std::min<size_t>(r.bytes.size(), 8), s.clock.begin()); break;
            default: break;
        }
    }
    for (const Item& it : save.level_mods) {
        std::string id;
        bool on = false;
        if (level_mod_item(it, id, on) && on) {
            s.level_mod = level_mod_hash(id);
            s.flags |= Summary::kLevelMod;
            break;
        }
    }
}

// ---- The game's save<N>.bin ----

// orig: (host) see save_r1s.h (the game's save_checksum, src/game/ovl/level_change.cpp)
uint32_t block_checksum(std::span<const uint8_t> bytes) {
    if (bytes.size() > kChecksumLimit) return 0;
    uint32_t c = 0xedb88320u;
    for (const uint8_t x : bytes) {
        c ^= static_cast<uint32_t>(x) << 8;
        for (int k = 0; k < 8; ++k) c = (c & 0x8000u) != 0 ? (c << 1) ^ 0x1f45u : c << 1;
    }
    return c & 0xffffu;
}

// orig: (host) see save_r1s.h (the game's save_list_size, src/game/ovl/memory_card.cpp)
uint32_t block_size(std::span<const Record> records) {
    uint64_t n = 8;
    for (const Record& r : records) n = align4(n + 8 + r.bytes.size());
    return static_cast<uint32_t>(n + 8);
}

// orig: (host) see save_r1s.h
Result decode_bin(std::span<const uint8_t> b, Save& out, const std::string& name, bool exact) {
    if (b.size() < 8) return fail(Status::Truncated, name, num(b.size()) + " bytes: not even the two block sizes");
    const uint32_t sizes[2] = {rd_le32(&b[0]), rd_le32(&b[4])};
    std::vector<Record> blocks[1 + kLevels];
    size_t at = 8;
    for (int k = 0; k <= kLevels; ++k) {
        const std::string which = k == 0 ? std::string("the game block") : "level block " + num(k - 1);
        const uint32_t want = sizes[k == 0 ? 0 : 1];
        if (at + 8 > b.size()) return fail(Status::Truncated, name, which + " is missing (the file ends at " + num(b.size()) + ")");
        const uint64_t len = rd_le32(&b[at]);
        const uint32_t sum = rd_le32(&b[at + 4]);
        if (len + 8 != want)
            return fail(Status::BadBlock, name, which + " is " + num(len + 8) + " bytes, the file's header says " + num(want));
        if (len < 8) return fail(Status::BadBlock, name, which + " has no room for its end record");
        if (at + 8 + len > b.size())
            return fail(Status::Truncated, name, which + " (" + num(len + 8) + " bytes at " + num(at) + ") runs past the file's end");
        const std::span<const uint8_t> body = b.subspan(at + 8, static_cast<size_t>(len));
        if (sum == 0) return fail(Status::BadChecksum, name, which + " has no checksum (0): the game refuses it");
        const uint32_t got = block_checksum(body);
        if (got != sum)
            return fail(Status::BadChecksum, name, which + "'s checksum is " + hex(sum) + ", its bytes give " + hex(got) +
                                                       ": the game refuses it");
        size_t p = 0;
        for (;;) {
            if (p + 8 > body.size()) return fail(Status::BadBlock, name, which + " has no end record");
            if (rd_le32(&body[p]) == kEndId) {
                if (rd_le32(&body[p + 4]) != 0 || p + 8 != body.size())
                    return fail(Status::BadBlock, name, which + "'s end record is not (-1, 0) at its end");
                break;
            }
            Record r;
            if (!get_record(body, p, body.size() - 8, r))
                return fail(Status::BadBlock, name, which + ": the record at " + num(p) + " runs past the block's end");
            blocks[k].push_back(std::move(r));
        }
        at += 8 + static_cast<size_t>(len);
    }
    if (exact && at != b.size())
        return fail(Status::BadBlock, name, num(b.size() - at) + " bytes after the last block");
    out.career = std::move(blocks[0]);
    for (int k = 0; k < kLevels; ++k) out.planets[k] = std::move(blocks[k + 1]);
    return {};
}

// orig: (host) see save_r1s.h
Result encode_bin(const Save& save, std::vector<uint8_t>& out) {
    out.clear();
    auto too_big = [](std::span<const Record> rs) {
        for (const Record& r : rs)
            if (r.bytes.size() > 0xffff0000u) return true;
        return false;
    };
    if (too_big(save.career)) return {Status::BadArgument, "a game record is too large"};
    const uint32_t g = block_size(save.career), l = block_size(save.planets[0]);
    for (int k = 0; k < kLevels; ++k) {
        if (too_big(save.planets[k])) return {Status::BadArgument, "a level record is too large"};
        if (block_size(save.planets[k]) != l)
            return {Status::BadArgument, "level block " + num(k) + " is " + num(block_size(save.planets[k])) +
                                             " bytes, level block 0 " + num(l) + ": the game reads them all of one size"};
    }
    if (g - 8 > kChecksumLimit || l - 8 > kChecksumLimit)
        return {Status::BadArgument, "a block is longer than the game's checksum covers (" + num(kChecksumLimit) + " bytes)"};
    Out o{out};
    o.u32(g);
    o.u32(l);
    put_block(o, save.career);
    for (int k = 0; k < kLevels; ++k) put_block(o, save.planets[k]);
    return {};
}

// ---- The port's save<N>.pc ----

// orig: (host) see save_r1s.h (advanced.cpp's save_file_make / save_file_apply)
Result decode_pc(std::span<const uint8_t> b, Save& out, const std::string& name) {
    if (b.size() < 8) return fail(Status::Truncated, name, num(b.size()) + " bytes: shorter than its 8-byte header");
    if (rd_le32(&b[0]) != kPcMagic) return fail(Status::BadMagic, name, "not a settings file (no \"R1PC\" magic)");
    const uint16_t version = rd_le16(&b[4]);
    if (version < kPcVersion) return fail(Status::OldVersion, name, "version " + num(version) + ", this build reads 1");
    if (version > kPcVersion) return fail(Status::NewerVersion, name, "version " + num(version) + ", this build reads 1");
    const uint32_t count = rd_le16(&b[6]);
    Save got;
    size_t at = 8;
    for (uint32_t i = 0; i < count; ++i) {
        if (at + 4 > b.size()) return fail(Status::Truncated, name, "item " + num(i) + " of " + num(count) + " is missing");
        Item it;
        it.id = rd_le16(&b[at]);
        const size_t size = rd_le16(&b[at + 2]);
        if (at + 4 + size > b.size())
            return fail(Status::Truncated, name, "item " + num(i) + " (" + num(size) + " bytes) runs past the file's end");
        it.bytes.assign(b.begin() + static_cast<std::ptrdiff_t>(at + 4), b.begin() + static_cast<std::ptrdiff_t>(at + 4 + size));
        list_of(got, it.id).push_back(std::move(it));
        at += 4 + size;
    }
    if (at != b.size()) return fail(Status::BadBlock, name, num(b.size() - at) + " bytes after the last item");
    for (const ItemChunk& c : kItemChunks) out.*c.list = std::move(got.*c.list);
    return {};
}

// orig: (host) see save_r1s.h
std::vector<Item> all_items(const Save& save) {
    std::vector<Item> all;
    for (const std::vector<Item>* l : {&save.settings, &save.level_mods, &save.sessions, &save.plugins, &save.quick_rings})
        all.insert(all.end(), l->begin(), l->end());
    return all;
}

// orig: (host) see save_r1s.h
bool has_items(const Save& save) {
    for (const ItemChunk& c : kItemChunks)
        if (!(save.*c.list).empty()) return true;
    return false;
}

// orig: (host) see save_r1s.h
Result encode_pc(const Save& save, std::vector<uint8_t>& out) {
    out.clear();
    const std::vector<Item> all = all_items(save);
    if (all.size() > 0xffff) return {Status::BadArgument, num(all.size()) + " items, more than a settings file holds"};
    for (const Item& it : all)
        if (it.bytes.size() > 0xffff) return {Status::BadArgument, "item " + hex(it.id) + " is over 65535 bytes"};
    Out o{out};
    o.u32(kPcMagic);
    o.u16(kPcVersion);
    o.u16(static_cast<uint32_t>(all.size()));
    for (const Item& it : all) {
        o.u16(it.id);
        o.u16(static_cast<uint32_t>(it.bytes.size()));
        o.bytes(it.bytes);
    }
    return {};
}

// ---- The `.r1s` file ----

// orig: (host) see save_r1s.h
Result build(const Save& save, std::vector<uint8_t>& out) {
    out.clear();
    if (save.serial.size() > kSerialSize) return {Status::BadArgument, "the serial \"" + save.serial + "\" is too long"};
    struct Body {
        uint32_t id;
        uint16_t version;
        std::vector<uint8_t> bytes;
    };
    std::vector<Body> chunks;
    {
        Body c{kCareer, kChunkVersion, {}};
        Out o{c.bytes};
        for (const Record& r : save.career) put_record(o, r);
        chunks.push_back(std::move(c));
    }
    {
        Body c{kPlanets, kChunkVersion, {}};
        Out o{c.bytes};
        for (int k = 0; k < kLevels; ++k) {
            o.u32(static_cast<uint32_t>(k));
            o.u32(static_cast<uint32_t>(save.planets[k].size()));
            for (const Record& r : save.planets[k]) put_record(o, r);
        }
        chunks.push_back(std::move(c));
    }
    for (const ItemChunk& ic : kItemChunks) {
        const std::vector<Item>& items = save.*ic.list;
        if (items.empty()) continue;
        Body c{ic.id, kChunkVersion, {}};
        Out o{c.bytes};
        for (const Item& it : items) {
            if (ic.id == kPlugins) {
                const std::string n = plugin_name(it);
                o.u32(static_cast<uint32_t>(n.size()));
                o.bytes(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(n.data()), n.size()));
                o.zeros(pad_of(n.size()));
            }
            put_item(o, it);
        }
        chunks.push_back(std::move(c));
    }
    for (const Extra& e : save.extra) {
        for (const Body& c : chunks)
            if (c.id == e.id)
                return {Status::BadArgument, "the kept chunk " + fourcc_name(e.id) + " is also one this build writes, or there twice"};
        chunks.push_back(Body{e.id, e.version, e.bytes});
    }
    if (chunks.size() > kMaxChunks) return {Status::BadArgument, num(chunks.size()) + " chunks, more than " + num(kMaxChunks)};

    const size_t n = chunks.size();
    uint64_t at = align16(kHeaderSize + kEntrySize * n);
    std::vector<uint64_t> offsets(n);
    for (size_t i = 0; i < n; ++i) {
        offsets[i] = at;
        at = align16(at + chunks[i].bytes.size());
    }
    const uint64_t size = n == 0 ? kHeaderSize : offsets[n - 1] + chunks[n - 1].bytes.size();
    if (size > 0xffffffffu) return {Status::BadArgument, "the file would be over 4 GB"};
    out.assign(static_cast<size_t>(size), 0);
    Out o{out};
    o.put32(0x00, kMagic);
    level_cache::wr_le16(&out[0x04], kFormatVersion);
    level_cache::wr_le16(&out[0x06], 0);
    std::memcpy(&out[0x08], save.serial.data(), save.serial.size());
    out[0x18] = static_cast<uint8_t>(save.region);
    const Summary& s = save.summary;
    uint8_t* m = &out[kSummaryOffset];
    level_cache::wr_le32(m + 0x00, static_cast<uint32_t>(s.level));
    level_cache::wr_le32(m + 0x04, s.bolts);
    level_cache::wr_le32(m + 0x08, s.play_time);
    level_cache::wr_le32(m + 0x0c, s.challenge);
    std::memcpy(m + 0x10, s.clock.data(), 8);
    level_cache::wr_le32(m + 0x18, s.level_mod);
    level_cache::wr_le32(m + 0x1c, s.flags);
    o.put32(0x40, static_cast<uint32_t>(n));
    o.put32(0x44, static_cast<uint32_t>(size));
    for (size_t i = 0; i < n; ++i) {
        uint8_t* e = &out[kHeaderSize + kEntrySize * i];
        level_cache::wr_le32(e + 0x00, chunks[i].id);
        level_cache::wr_le16(e + 0x04, chunks[i].version);
        level_cache::wr_le32(e + 0x08, static_cast<uint32_t>(offsets[i]));
        level_cache::wr_le32(e + 0x0c, static_cast<uint32_t>(chunks[i].bytes.size()));
        level_cache::wr_le32(e + 0x10, crc32(0, chunks[i].bytes.data(), chunks[i].bytes.size()));
        if (!chunks[i].bytes.empty()) std::memcpy(&out[static_cast<size_t>(offsets[i])], chunks[i].bytes.data(), chunks[i].bytes.size());
    }
    o.put32(0x4c, crc32(crc32(0, out.data(), 0x4c), out.data() + kHeaderSize, kEntrySize * n));
    return {};
}

// orig: (host) see save_r1s.h
Result parse(std::span<const uint8_t> b, Save& out, const std::string& name) {
    const uint64_t size = b.size();
    if (size < 4) return fail(Status::Truncated, name, num(size) + " bytes: not even a magic");
    if (rd_le32(&b[0]) != kMagic) return fail(Status::BadMagic, name, "not a save file (no \"R1SV\" magic)");
    if (size < 8) return fail(Status::Truncated, name, num(size) + " bytes: not even a format version");
    const uint16_t version = rd_le16(&b[4]);
    if (version < kFormatVersion)
        return fail(Status::OldVersion, name, "format version " + num(version) + ", this build reads " + num(kFormatVersion));
    if (version > kFormatVersion)
        return fail(Status::NewerVersion, name,
                    "format version " + num(version) + " (made by a newer build), this build reads " + num(kFormatVersion));
    if (size < kHeaderSize) return fail(Status::Truncated, name, num(size) + " bytes, shorter than the 80-byte header");
    const uint16_t flags = rd_le16(&b[6]);
    if ((flags & ~kKnownFlags) != 0) return fail(Status::UnknownFlags, name, "flags " + num(flags) + " this build does not know");
    const uint32_t count = rd_le32(&b[0x40]), stated = rd_le32(&b[0x44]);
    if (stated > size) return fail(Status::Truncated, name, num(size) + " bytes, the header says " + num(stated));
    if (stated < size) return fail(Status::BadTable, name, num(size) + " bytes, the header says " + num(stated) + " (bytes past its end)");
    if (count > kMaxChunks) return fail(Status::BadTable, name, num(count) + " chunks, more than " + num(kMaxChunks));
    const size_t table = kEntrySize * count;
    if (kHeaderSize + table > size)
        return fail(Status::BadTable, name, "its chunk table (" + num(count) + " chunks) runs past the file's end");
    if (crc32(crc32(0, b.data(), 0x4c), b.data() + kHeaderSize, table) != rd_le32(&b[0x4c]))
        return fail(Status::HeaderCrc, name, "its header or chunk table does not match their CRC");
    if (b[0x19] != 0 || b[0x1a] != 0 || b[0x1b] != 0 || rd_le32(&b[0x48]) != 0 || rd_le32(&b[kSummaryOffset + 0x20]) != 0)
        return fail(Status::BadTable, name, "reserved header bytes are not zero");

    Save s;
    size_t len = 0;
    while (len < kSerialSize && b[0x08 + len] != 0) ++len;
    for (size_t i = len; i < kSerialSize; ++i)
        if (b[0x08 + i] != 0) return fail(Status::BadTable, name, "the serial's padding is not zero");
    s.serial.assign(reinterpret_cast<const char*>(&b[0x08]), len);
    s.region = static_cast<Region>(b[0x18]);
    const uint8_t* m = &b[kSummaryOffset];
    s.summary.level = static_cast<int32_t>(rd_le32(m + 0x00));
    s.summary.bolts = rd_le32(m + 0x04);
    s.summary.play_time = rd_le32(m + 0x08);
    s.summary.challenge = rd_le32(m + 0x0c);
    std::copy_n(m + 0x10, 8, s.summary.clock.begin());
    s.summary.level_mod = rd_le32(m + 0x18);
    s.summary.flags = rd_le32(m + 0x1c);

    bool career = false, planets = false;
    uint64_t end = align16(kHeaderSize + table);
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* e = &b[kHeaderSize + kEntrySize * i];
        const uint32_t id = rd_le32(e + 0x00), off = rd_le32(e + 0x08), csize = rd_le32(e + 0x0c), crc = rd_le32(e + 0x10);
        const uint16_t cver = rd_le16(e + 0x04);
        const std::string which = "chunk " + num(i) + " (" + fourcc_name(id) + ")";
        if (rd_le16(e + 0x06) != 0) return fail(Status::BadTable, name, which + ": reserved bytes are not zero");
        if (off % kAlign != 0) return fail(Status::BadTable, name, which + ": at " + num(off) + ", not a multiple of 16");
        if (off < end) return fail(Status::BadTable, name, which + ": at " + num(off) + ", over the table or the chunk before it");
        if (static_cast<uint64_t>(off) + csize > size)
            return fail(Status::ChunkPastEnd, name, which + ": " + num(csize) + " bytes at " + num(off) + " run past the file's " + num(size));
        end = static_cast<uint64_t>(off) + csize;
        for (size_t k = 0; k < i; ++k)
            if (rd_le32(&b[kHeaderSize + kEntrySize * k]) == id) return fail(Status::BadTable, name, which + ": its id twice");
        const std::span<const uint8_t> c = b.subspan(off, csize);
        if (crc32(0, c.data(), c.size()) != crc) return fail(Status::ChunkCrc, name, which + ": its bytes do not match their CRC");

        if ((id == kCareer || id == kPlanets) && cver != kChunkVersion)
            return fail(Status::ChunkVersion, name, which + ": version " + num(cver) + ", this build reads " + num(kChunkVersion));
        if (!known_chunk(id) || cver != kChunkVersion) {
            s.extra.push_back(Extra{id, cver, std::vector<uint8_t>(c.begin(), c.end())});
            continue;
        }
        if (id == kCareer) {
            career = true;
            for (size_t p = 0; p < c.size();) {
                Record r;
                if (!get_record(c, p, c.size(), r)) return fail(Status::BadChunk, name, which + ": the record at " + num(p) + " runs past its end");
                s.career.push_back(std::move(r));
            }
        } else if (id == kPlanets) {
            planets = true;
            size_t p = 0;
            for (int k = 0; k < kLevels; ++k) {
                if (p + 8 > c.size()) return fail(Status::BadChunk, name, which + ": level " + num(k) + " is missing");
                if (rd_le32(&c[p]) != static_cast<uint32_t>(k))
                    return fail(Status::BadChunk, name, which + ": level " + num(rd_le32(&c[p])) + " where level " + num(k) + " was expected");
                const uint32_t n = rd_le32(&c[p + 4]);
                p += 8;
                for (uint32_t j = 0; j < n; ++j) {
                    Record r;
                    if (!get_record(c, p, c.size(), r))
                        return fail(Status::BadChunk, name, which + ": level " + num(k) + "'s record " + num(j) + " runs past its end");
                    s.planets[k].push_back(std::move(r));
                }
            }
            if (p != c.size()) return fail(Status::BadChunk, name, which + ": " + num(c.size() - p) + " bytes after level " + num(kLevels - 1));
        } else {
            std::vector<Item>* list = nullptr;
            for (const ItemChunk& ic : kItemChunks)
                if (ic.id == id) list = &(s.*ic.list);
            for (size_t p = 0; p < c.size();) {
                if (id == kPlugins) {
                    if (p + 4 > c.size()) return fail(Status::BadChunk, name, which + ": a plugin's name runs past its end");
                    const uint64_t nl = rd_le32(&c[p]);
                    if (p + 4 + align4(nl) > c.size()) return fail(Status::BadChunk, name, which + ": a plugin's name runs past its end");
                    p += 4 + static_cast<size_t>(align4(nl));
                }
                Item it;
                if (!get_item(c, p, it)) return fail(Status::BadChunk, name, which + ": the item at " + num(p) + " runs past its end or is too large");
                list->push_back(std::move(it));
            }
        }
    }
    if (!career) return fail(Status::NoChunk, name, "it has no game state (CARR chunk)");
    if (!planets) return fail(Status::NoChunk, name, "it has no levels' state (PLNT chunk)");
    out = std::move(s);
    return {};
}

// orig: (host) see save_r1s.h
Result write_file(const std::filesystem::path& path, const Save& save) {
    std::vector<uint8_t> image;
    if (Result r = build(save, image); !r) return r;
    const std::string name = path.string();
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path tmp = path, bak = path;
    tmp += ".tmp";
    bak += ".bak";
    std::FILE* f = platform::open_file(tmp, "wb");
    if (f == nullptr) return fail(Status::WriteFailed, name, "its temporary file cannot be made");
    const bool wrote = std::fwrite(image.data(), 1, image.size(), f) == image.size();
    if (std::fclose(f) != 0 || !wrote) {
        std::filesystem::remove(tmp, ec);
        return fail(Status::WriteFailed, name, "its temporary file cannot be written");
    }
    const bool had = std::filesystem::exists(path, ec);
    if (had) {
        std::filesystem::remove(bak, ec);
        std::filesystem::rename(path, bak, ec);
        if (ec) {
            std::error_code ec2;
            std::filesystem::remove(tmp, ec2);
            return fail(Status::WriteFailed, name, "the file before cannot be kept as .bak (" + ec.message() + ")");
        }
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::error_code ec2;
        if (had) std::filesystem::rename(bak, path, ec2);
        std::filesystem::remove(tmp, ec2);
        return fail(Status::WriteFailed, name, "the new file cannot take its name (" + ec.message() + ")");
    }
    return {};
}

// orig: (host) see save_r1s.h
Result read_file(const std::filesystem::path& path, Save& out) {
    const std::string name = path.string();
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return fail(Status::Missing, name, "there is no such file");
    std::FILE* f = platform::open_file(path, "rb");
    if (f == nullptr) return fail(Status::Unreadable, name, "it cannot be opened");
    std::vector<uint8_t> d;
    uint8_t buf[65536];
    size_t got;
    while ((got = std::fread(buf, 1, sizeof buf, f)) > 0) {
        d.insert(d.end(), buf, buf + got);
        if (d.size() > kMaxFile) {
            std::fclose(f);
            return fail(Status::BadTable, name, "over " + num(kMaxFile) + " bytes: not a save");
        }
    }
    const bool err = std::ferror(f) != 0;
    std::fclose(f);
    if (err) return fail(Status::Unreadable, name, "it cannot be read");
    return parse(d, out, name);
}

}  // namespace rac1::save_r1s
