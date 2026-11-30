#include <formats/ps2_card/card_image.h>

#include <formats/ps2_card/ecc.h>
#include <platform/platform.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <system_error>

namespace ps2_card {

namespace {

constexpr std::size_t kEntrySize = 512;
constexpr char kMagic[] = "Sony PS2 Memory Card Format ";  // 28 bytes, no terminator on the card
constexpr std::size_t kMagicSize = 28;
constexpr uint16_t kModeRootParent = 0xa426;  // the root's ".." entry
constexpr uint32_t kNoCluster = 0xffffffffu;   // an empty file's first cluster

// The format's fixed layout as format() writes it: the indirect FAT cluster, the FAT's clusters after it.
constexpr uint32_t kFormatIndirect = 8, kFormatFatFirst = 9, kFormatFatCount = 32;
constexpr uint32_t kFormatAllocFirst = 41, kFormatAllocCount = 8135;
constexpr uint32_t kFormatBackup1 = 1023, kFormatBackup2 = 1022;
constexpr uint8_t kCardType = 2, kCardFlags = 0x2b;
// The superblock's words after the card's flags, as a formatted card holds them (+0x154: 0x400, +0x158: 0x100,
// +0x15c: 8, +0x160: 0xffffffff, +0x170: 0x1f41, +0x17c: 0xffffffff; the others zero), then 0xff from +0x184.
struct SuperWord {
    uint32_t offset, value;
};
constexpr SuperWord kSuperTail[] = {{0x154, 0x400}, {0x158, 0x100}, {0x15c, 8}, {0x160, 0xffffffffu},
                                    {0x170, 0x1f41}, {0x17c, 0xffffffffu}};
constexpr uint32_t kSuperTailEnd = 0x184;

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
void wr16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}
void wr32(uint8_t* p, uint32_t v) {
    for (int k = 0; k < 4; ++k) p[k] = static_cast<uint8_t>(v >> (8 * k));
}
Time rd_time(const uint8_t* p) {
    Time t;
    t.sec = p[1];
    t.min = p[2];
    t.hour = p[3];
    t.day = p[4];
    t.month = p[5];
    t.year = rd16(p + 6);
    return t;
}
void wr_time(uint8_t* p, const Time& t) {
    p[0] = 0;
    p[1] = t.sec;
    p[2] = t.min;
    p[3] = t.hour;
    p[4] = t.day;
    p[5] = t.month;
    wr16(p + 6, t.year);
}

// Entry fields.
uint16_t e_mode(const std::vector<uint8_t>& e) { return rd16(&e[0x00]); }
uint32_t e_size(const std::vector<uint8_t>& e) { return rd32(&e[0x04]); }
uint32_t e_cluster(const std::vector<uint8_t>& e) { return rd32(&e[0x10]); }
std::string e_name(const std::vector<uint8_t>& e) {
    std::size_t n = 0;
    while (n < 32 && e[0x40 + n] != 0) ++n;
    return std::string(reinterpret_cast<const char*>(&e[0x40]), n);
}
bool e_exists(const std::vector<uint8_t>& e) { return (e_mode(e) & kModeExists) != 0; }
bool e_is_dir(const std::vector<uint8_t>& e) { return (e_mode(e) & kModeDir) != 0; }

std::vector<uint8_t> make_entry(uint16_t mode, uint32_t size, uint32_t cluster, uint32_t index_field,
                                const Time& created, const Time& modified, const std::string& name) {
    std::vector<uint8_t> e(kEntrySize, 0);
    wr16(&e[0x00], mode);
    wr32(&e[0x04], size);
    wr_time(&e[0x08], created);
    wr32(&e[0x10], cluster);
    wr32(&e[0x14], index_field);
    wr_time(&e[0x18], modified);
    std::memcpy(&e[0x40], name.data(), std::min<std::size_t>(name.size(), 31));
    return e;
}

Entry to_entry(const std::vector<uint8_t>& e) {
    Entry out;
    out.name = e_name(e);
    out.mode = e_mode(e);
    out.is_dir = (out.mode & kModeDir) != 0;
    out.size = e_size(e);
    out.created = rd_time(&e[0x08]);
    out.modified = rd_time(&e[0x18]);
    return out;
}

}  // namespace

// ---- Pages, clusters, the FAT ----

std::size_t CardImage::page_offset(uint32_t page) const {
    return static_cast<std::size_t>(page) * (geo_.page_size + (geo_.spare ? kSpareSize : 0));
}

uint32_t CardImage::cluster_word(uint32_t abs, uint32_t index) const {
    const uint32_t byte = index * 4;
    const uint32_t page = abs * geo_.pages_per_cluster + byte / geo_.page_size;
    return rd32(&raw_[page_offset(page) + byte % geo_.page_size]);
}

void CardImage::read_cluster(uint32_t abs, uint8_t* out) const {
    for (uint32_t k = 0; k < geo_.pages_per_cluster; ++k)
        std::memcpy(out + k * geo_.page_size, &raw_[page_offset(abs * geo_.pages_per_cluster + k)], geo_.page_size);
}

void CardImage::write_cluster(uint32_t abs, const uint8_t* data) {
    for (uint32_t k = 0; k < geo_.pages_per_cluster; ++k) {
        uint8_t* page = &raw_[page_offset(abs * geo_.pages_per_cluster + k)];
        std::memcpy(page, data + k * geo_.page_size, geo_.page_size);
        if (geo_.spare) ecc_page_spare(page, page + geo_.page_size);
    }
}

bool CardImage::fat_get(uint32_t n, uint32_t& value) const {
    if (n >= geo_.alloc_count) return false;
    const uint32_t per = geo_.cluster_size() / 4;
    const uint32_t fat_cluster = cluster_word(ifc_[n / (per * per)], (n / per) % per);
    value = cluster_word(fat_cluster, n % per);
    return true;
}

bool CardImage::fat_set(uint32_t n, uint32_t value) {
    uint32_t old = 0;
    if (!fat_get(n, old)) return false;
    if (old == value) return true;
    const uint32_t per = geo_.cluster_size() / 4;
    const uint32_t fat_cluster = cluster_word(ifc_[n / (per * per)], (n / per) % per);
    std::vector<uint8_t> buf(geo_.cluster_size());
    read_cluster(fat_cluster, buf.data());
    wr32(&buf[(n % per) * 4], value);
    write_cluster(fat_cluster, buf.data());
    return true;
}

bool CardImage::chain(uint32_t first, std::vector<uint32_t>& out) const {
    out.clear();
    uint32_t c = first;
    for (;;) {
        if (c >= geo_.alloc_count || out.size() >= geo_.alloc_count) return false;
        out.push_back(c);
        uint32_t v = 0;
        if (!fat_get(c, v) || (v & kFatInUse) == 0) return false;
        if ((v & kFatFree) == kFatFree) return true;
        c = v & kFatFree;
    }
}

uint32_t CardImage::free_clusters() const {
    uint32_t n = 0;
    for (uint32_t c = 0; c < geo_.alloc_count; ++c) {
        uint32_t v = 0;
        if (fat_get(c, v) && (v & kFatInUse) == 0) ++n;
    }
    return n;
}

bool CardImage::allocate(uint32_t count, std::vector<uint32_t>& out) const {
    out.clear();
    for (uint32_t c = 0; c < geo_.alloc_count && out.size() < count; ++c) {
        uint32_t v = 0;
        if (fat_get(c, v) && (v & kFatInUse) == 0) out.push_back(c);
    }
    return out.size() == count;
}

bool CardImage::link(const std::vector<uint32_t>& clusters) {
    for (std::size_t k = 0; k < clusters.size(); ++k) {
        const uint32_t v = k + 1 < clusters.size() ? (kFatInUse | clusters[k + 1]) : kFatEnd;
        if (!fat_set(clusters[k], v)) return false;
    }
    return true;
}

bool CardImage::release(const std::vector<uint32_t>& clusters) {
    for (uint32_t c : clusters) {
        if (!fat_set(c, kFatFree)) return false;
    }
    return true;
}

// ---- Directories ----

bool CardImage::read_entry(uint32_t dir_first, uint32_t index, std::vector<uint8_t>& out) const {
    std::vector<uint32_t> cl;
    if (!chain(dir_first, cl)) return false;
    const std::size_t byte = static_cast<std::size_t>(index) * kEntrySize;
    const std::size_t k = byte / geo_.cluster_size();
    if (k >= cl.size()) return false;
    std::vector<uint8_t> buf(geo_.cluster_size());
    read_cluster(cl[k] + geo_.alloc_first, buf.data());
    const std::size_t off = byte % geo_.cluster_size();
    out.assign(buf.begin() + static_cast<std::ptrdiff_t>(off), buf.begin() + static_cast<std::ptrdiff_t>(off + kEntrySize));
    return true;
}

bool CardImage::write_entry(uint32_t dir_first, uint32_t index, const std::vector<uint8_t>& entry) {
    std::vector<uint32_t> cl;
    if (!chain(dir_first, cl)) return false;
    const std::size_t byte = static_cast<std::size_t>(index) * kEntrySize;
    const std::size_t k = byte / geo_.cluster_size();
    if (k >= cl.size()) return false;
    std::vector<uint8_t> buf(geo_.cluster_size());
    read_cluster(cl[k] + geo_.alloc_first, buf.data());
    std::memcpy(&buf[byte % geo_.cluster_size()], entry.data(), kEntrySize);
    write_cluster(cl[k] + geo_.alloc_first, buf.data());
    return true;
}

CardImage::Dir CardImage::root_dir() const {
    Dir d;
    d.first = d.meta_dir = geo_.root_cluster;
    d.meta_index = 0;
    return d;
}

bool CardImage::dir_count(const Dir& d, uint32_t& count) const {
    std::vector<uint8_t> e;
    if (!read_entry(d.meta_dir, d.meta_index, e)) return false;
    count = e_size(e);
    std::vector<uint32_t> cl;
    if (!chain(d.first, cl)) return false;
    return count >= 2 && static_cast<std::size_t>(count) * kEntrySize <= cl.size() * geo_.cluster_size();
}

Status CardImage::find_dir(const std::vector<std::string>& names, std::size_t n, Dir& out) const {
    Dir d = root_dir();
    for (std::size_t i = 0; i < n; ++i) {
        uint32_t count = 0;
        if (!dir_count(d, count)) return Status::Corrupt;
        bool found = false;
        for (uint32_t k = 0; k < count && !found; ++k) {
            std::vector<uint8_t> e;
            if (!read_entry(d.first, k, e)) return Status::Corrupt;
            if (!e_exists(e) || e_name(e) != names[i]) continue;
            if (!e_is_dir(e)) return Status::NotADirectory;
            Dir sub;
            sub.first = e_cluster(e);
            sub.meta_dir = d.first;
            sub.meta_index = k;
            d = sub;
            found = true;
        }
        if (!found) return Status::NotFound;
    }
    out = d;
    return Status::Ok;
}

Status CardImage::find(const std::vector<std::string>& names, Found& out) const {
    Dir parent;
    const Status s = find_dir(names, names.size() - 1, parent);
    if (s != Status::Ok) return s;
    uint32_t count = 0;
    if (!dir_count(parent, count)) return Status::Corrupt;
    for (uint32_t k = 0; k < count; ++k) {
        std::vector<uint8_t> e;
        if (!read_entry(parent.first, k, e)) return Status::Corrupt;
        if (e_exists(e) && e_name(e) == names.back()) {
            out.parent = parent;
            out.index = k;
            out.entry = std::move(e);
            return Status::Ok;
        }
    }
    return Status::NotFound;
}

Status CardImage::find_slot(const Dir& d, uint32_t& index, bool& grows) const {
    uint32_t count = 0;
    if (!dir_count(d, count)) return Status::Corrupt;
    for (uint32_t k = 2; k < count; ++k) {
        std::vector<uint8_t> e;
        if (!read_entry(d.first, k, e)) return Status::Corrupt;
        if (!e_exists(e)) {
            index = k;
            grows = false;
            return Status::Ok;
        }
    }
    std::vector<uint32_t> cl;
    if (!chain(d.first, cl)) return Status::Corrupt;
    index = count;
    grows = static_cast<std::size_t>(count + 1) * kEntrySize > cl.size() * geo_.cluster_size();
    return Status::Ok;
}

Status CardImage::add_entry(const Dir& d, uint32_t index, bool grows, const std::vector<uint8_t>& entry,
                            uint32_t grow_cluster) {
    if (grows) {
        std::vector<uint32_t> cl;
        if (!chain(d.first, cl)) return Status::Corrupt;
        std::vector<uint8_t> blank(geo_.cluster_size(), 0xff);
        write_cluster(grow_cluster + geo_.alloc_first, blank.data());
        cl.push_back(grow_cluster);
        if (!link(cl)) return Status::Corrupt;
    }
    if (!write_entry(d.first, index, entry)) return Status::Corrupt;
    return Status::Ok;
}

bool CardImage::touch(const Dir& d, int count_delta) {
    std::vector<uint8_t> e;
    if (!read_entry(d.meta_dir, d.meta_index, e)) return false;
    wr32(&e[0x04], static_cast<uint32_t>(static_cast<int64_t>(e_size(e)) + count_delta));
    wr_time(&e[0x18], now());
    return write_entry(d.meta_dir, d.meta_index, e);
}

// ---- The card's interface ----

Status CardImage::list(const std::string& dir, std::vector<Entry>& out) const {
    out.clear();
    if (raw_.empty()) return Status::NotFound;
    std::vector<std::string> names;
    if (!split_path(dir, names)) return Status::BadName;
    Dir d;
    const Status s = find_dir(names, names.size(), d);
    if (s != Status::Ok) return s;
    uint32_t count = 0;
    if (!dir_count(d, count)) return Status::Corrupt;
    for (uint32_t k = 0; k < count; ++k) {
        std::vector<uint8_t> e;
        if (!read_entry(d.first, k, e)) return Status::Corrupt;
        const std::string name = e_name(e);
        if (!e_exists(e) || name == "." || name == "..") continue;
        out.push_back(to_entry(e));
    }
    return Status::Ok;
}

Status CardImage::stat(const std::string& path, Entry& out) const {
    if (raw_.empty()) return Status::NotFound;
    std::vector<std::string> names;
    if (!split_path(path, names)) return Status::BadName;
    if (names.empty()) {
        std::vector<uint8_t> e;
        if (!read_entry(geo_.root_cluster, 0, e)) return Status::Corrupt;
        out = to_entry(e);
        out.name.clear();
        return Status::Ok;
    }
    Found f;
    const Status s = find(names, f);
    if (s != Status::Ok) return s;
    out = to_entry(f.entry);
    return Status::Ok;
}

Status CardImage::clusters_of(const std::string& path, std::vector<uint32_t>& out) const {
    out.clear();
    if (raw_.empty()) return Status::NotFound;
    std::vector<std::string> names;
    if (!split_path(path, names)) return Status::BadName;
    uint32_t first = geo_.root_cluster;
    if (!names.empty()) {
        Found f;
        const Status s = find(names, f);
        if (s != Status::Ok) return s;
        first = e_cluster(f.entry);
        if (!e_is_dir(f.entry) && e_size(f.entry) == 0 && first == kNoCluster) return Status::Ok;
    }
    if (!chain(first, out)) return Status::Corrupt;
    for (uint32_t& c : out) c += geo_.alloc_first;
    return Status::Ok;
}

Status CardImage::read_file(const std::string& path, std::vector<uint8_t>& out) const {
    out.clear();
    if (raw_.empty()) return Status::NotFound;
    std::vector<std::string> names;
    if (!split_path(path, names)) return Status::BadName;
    if (names.empty()) return Status::IsADirectory;
    Found f;
    const Status s = find(names, f);
    if (s != Status::Ok) return s;
    if (e_is_dir(f.entry)) return Status::IsADirectory;
    const uint32_t size = e_size(f.entry);
    if (size == 0) return Status::Ok;
    std::vector<uint32_t> cl;
    if (!chain(e_cluster(f.entry), cl)) return Status::Corrupt;
    const std::size_t cs = geo_.cluster_size();
    if (cl.size() * cs < size) return Status::Corrupt;
    out.resize(cl.size() * cs);
    for (std::size_t k = 0; k < cl.size(); ++k) read_cluster(cl[k] + geo_.alloc_first, &out[k * cs]);
    out.resize(size);
    return Status::Ok;
}

Status CardImage::write_file(const std::string& path, const std::vector<uint8_t>& data) {
    if (raw_.empty()) return Status::NotFound;
    std::vector<std::string> names;
    if (!split_path(path, names)) return Status::BadName;
    if (names.empty()) return Status::IsADirectory;
    if (data.size() > static_cast<std::size_t>(geo_.alloc_count) * geo_.cluster_size()) return Status::NoRoom;
    Dir parent;
    Status s = find_dir(names, names.size() - 1, parent);
    if (s != Status::Ok) return s;

    Found f;
    s = find(names, f);
    if (s != Status::Ok && s != Status::NotFound) return s;
    const bool exists = s == Status::Ok;
    std::vector<uint32_t> old;
    if (exists) {
        if (e_is_dir(f.entry)) return Status::IsADirectory;
        const bool empty = e_size(f.entry) == 0 && e_cluster(f.entry) == kNoCluster;
        if (!empty && !chain(e_cluster(f.entry), old)) return Status::Corrupt;
    }
    uint32_t index = 0;
    bool grows = false;
    uint32_t count = 0;
    if (!exists) {
        s = find_slot(parent, index, grows);
        if (s != Status::Ok) return s;
        if (!dir_count(parent, count)) return Status::Corrupt;
    }

    // Room first: nothing changes when the card is too full.
    const std::size_t cs = geo_.cluster_size();
    const uint32_t need = static_cast<uint32_t>((data.size() + cs - 1) / cs);
    const uint32_t kept = std::min<uint32_t>(need, static_cast<uint32_t>(old.size()));
    const uint32_t extra = need - kept + (grows ? 1u : 0u);
    std::vector<uint32_t> fresh;
    if (extra > 0 && !allocate(extra, fresh)) return Status::NoRoom;
    uint32_t grow_cluster = 0;
    if (grows) {
        grow_cluster = fresh.back();
        fresh.pop_back();
    }

    std::vector<uint32_t> clusters(old.begin(), old.begin() + kept);
    clusters.insert(clusters.end(), fresh.begin(), fresh.end());
    std::vector<uint8_t> buf(cs);
    for (std::size_t k = 0; k < clusters.size(); ++k) {
        std::fill(buf.begin(), buf.end(), static_cast<uint8_t>(0xff));
        const std::size_t at = k * cs, n = std::min(cs, data.size() - at);
        std::memcpy(buf.data(), data.data() + at, n);
        write_cluster(clusters[k] + geo_.alloc_first, buf.data());
    }
    if (!link(clusters)) return Status::Corrupt;
    if (!release(std::vector<uint32_t>(old.begin() + kept, old.end()))) return Status::Corrupt;

    const uint32_t first = clusters.empty() ? kNoCluster : clusters[0];
    const Time t = now();
    if (exists) {
        std::vector<uint8_t> e = f.entry;
        wr32(&e[0x04], static_cast<uint32_t>(data.size()));
        wr32(&e[0x10], first);
        wr_time(&e[0x18], t);
        if (!write_entry(f.parent.first, f.index, e)) return Status::Corrupt;
        return touch(parent, 0) ? Status::Ok : Status::Corrupt;
    }
    const std::vector<uint8_t> e = make_entry(kModeNewFile, static_cast<uint32_t>(data.size()), first, 0, t, t, names.back());
    s = add_entry(parent, index, grows, e, grow_cluster);
    if (s != Status::Ok) return s;
    return touch(parent, index == count ? 1 : 0) ? Status::Ok : Status::Corrupt;
}

Status CardImage::make_dir(const std::string& path) {
    if (raw_.empty()) return Status::NotFound;
    std::vector<std::string> names;
    if (!split_path(path, names)) return Status::BadName;
    if (names.empty()) return Status::Exists;
    Dir parent;
    Status s = find_dir(names, names.size() - 1, parent);
    if (s != Status::Ok) return s;
    Found f;
    s = find(names, f);
    if (s == Status::Ok) return Status::Exists;
    if (s != Status::NotFound) return s;

    uint32_t index = 0, count = 0;
    bool grows = false;
    s = find_slot(parent, index, grows);
    if (s != Status::Ok) return s;
    if (!dir_count(parent, count)) return Status::Corrupt;
    const std::size_t cs = geo_.cluster_size();
    const uint32_t dir_clusters = static_cast<uint32_t>((2 * kEntrySize + cs - 1) / cs);
    std::vector<uint32_t> fresh;
    if (!allocate(dir_clusters + (grows ? 1u : 0u), fresh)) return Status::NoRoom;
    uint32_t grow_cluster = 0;
    if (grows) {
        grow_cluster = fresh.back();
        fresh.pop_back();
    }

    std::vector<uint8_t> root_self;
    if (!read_entry(geo_.root_cluster, 0, root_self)) return Status::Corrupt;
    const Time root_created = rd_time(&root_self[0x08]);
    const Time t = now();
    std::vector<uint8_t> body(fresh.size() * cs, 0xff);
    const std::vector<uint8_t> self = make_entry(kModeNewDir, 0, parent.first, index, t, t, ".");
    const std::vector<uint8_t> up = make_entry(kModeNewDir, 0, 0, 0, root_created, root_created, "..");
    std::memcpy(&body[0], self.data(), kEntrySize);
    std::memcpy(&body[kEntrySize], up.data(), kEntrySize);
    for (std::size_t k = 0; k < fresh.size(); ++k) write_cluster(fresh[k] + geo_.alloc_first, &body[k * cs]);
    if (!link(fresh)) return Status::Corrupt;

    const std::vector<uint8_t> e = make_entry(kModeNewDir, 2, fresh[0], 0, t, t, names.back());
    s = add_entry(parent, index, grows, e, grow_cluster);
    if (s != Status::Ok) return s;
    return touch(parent, index == count ? 1 : 0) ? Status::Ok : Status::Corrupt;
}

Status CardImage::remove(const std::string& path) {
    if (raw_.empty()) return Status::NotFound;
    std::vector<std::string> names;
    if (!split_path(path, names)) return Status::BadName;
    if (names.empty()) return Status::NotEmpty;
    Found f;
    Status s = find(names, f);
    if (s != Status::Ok) return s;
    std::vector<uint32_t> cl;
    if (e_is_dir(f.entry)) {
        Dir d;
        d.first = e_cluster(f.entry);
        d.meta_dir = f.parent.first;
        d.meta_index = f.index;
        uint32_t count = 0;
        if (!dir_count(d, count)) return Status::Corrupt;
        for (uint32_t k = 2; k < count; ++k) {
            std::vector<uint8_t> e;
            if (!read_entry(d.first, k, e)) return Status::Corrupt;
            if (e_exists(e)) return Status::NotEmpty;
        }
        if (!chain(d.first, cl)) return Status::Corrupt;
    } else if (!(e_size(f.entry) == 0 && e_cluster(f.entry) == kNoCluster)) {
        if (!chain(e_cluster(f.entry), cl)) return Status::Corrupt;
    }
    if (!release(cl)) return Status::Corrupt;
    std::vector<uint8_t> e = f.entry;
    wr16(&e[0x00], static_cast<uint16_t>(e_mode(e) & ~kModeExists));
    if (!write_entry(f.parent.first, f.index, e)) return Status::Corrupt;
    return touch(f.parent, 0) ? Status::Ok : Status::Corrupt;
}

// ---- Opening, formatting, saving ----

Status CardImage::check() const {
    if (raw_.size() < kPageSize || std::memcmp(raw_.data(), kMagic, kMagicSize) != 0) return Status::Corrupt;
    const Geometry& g = geo_;
    if (g.page_size != kPageSize || g.pages_per_cluster == 0 || g.pages_per_cluster > 16 || g.clusters == 0) return Status::Corrupt;
    if (static_cast<uint64_t>(g.alloc_first) + g.alloc_count > g.clusters || g.root_cluster >= g.alloc_count) return Status::Corrupt;
    const uint64_t record = g.page_size + (g.spare ? kSpareSize : 0);
    if (raw_.size() != static_cast<uint64_t>(g.clusters) * g.pages_per_cluster * record) return Status::Corrupt;
    // The FAT's clusters and the indirect clusters naming them lie in the system area, before the allocatable one.
    const uint32_t per = g.cluster_size() / 4;
    const uint32_t fat_clusters = (g.alloc_count + per - 1) / per;
    const uint32_t indirect = (fat_clusters + per - 1) / per;
    if (indirect > 32) return Status::Corrupt;
    for (uint32_t i = 0; i < indirect; ++i) {
        if (ifc_[i] == 0 || ifc_[i] >= g.alloc_first) return Status::Corrupt;
    }
    for (uint32_t j = 0; j < fat_clusters; ++j) {
        const uint32_t c = cluster_word(ifc_[j / per], j % per);
        if (c == 0 || c >= g.alloc_first) return Status::Corrupt;
    }
    return Status::Ok;
}

Status CardImage::open_bytes(std::vector<uint8_t> bytes) {
    raw_ = std::move(bytes);
    geo_ = Geometry();
    if (raw_.size() < kPageSize) {
        raw_.clear();
        return Status::Corrupt;
    }
    const uint8_t* sb = raw_.data();
    geo_.page_size = rd16(sb + 0x28);
    geo_.pages_per_cluster = rd16(sb + 0x2a);
    geo_.pages_per_block = rd16(sb + 0x2c);
    geo_.clusters = rd32(sb + 0x30);
    geo_.alloc_first = rd32(sb + 0x34);
    geo_.alloc_count = rd32(sb + 0x38);
    geo_.root_cluster = rd32(sb + 0x3c);
    geo_.backup_block1 = rd32(sb + 0x40);
    geo_.backup_block2 = rd32(sb + 0x44);
    for (int i = 0; i < 32; ++i) ifc_[i] = rd32(sb + 0x50 + 4 * i);
    const uint64_t pages = static_cast<uint64_t>(geo_.clusters) * geo_.pages_per_cluster;
    geo_.spare = raw_.size() == pages * (geo_.page_size + kSpareSize);
    Status s = check();
    if (s == Status::Ok) {
        std::vector<uint8_t> root;
        uint32_t count = 0;
        if (!read_entry(geo_.root_cluster, 0, root) || !dir_count(root_dir(), count)) s = Status::Corrupt;
    }
    if (s != Status::Ok) {
        raw_.clear();
        geo_ = Geometry();
    }
    return s;
}

Status CardImage::open(const std::filesystem::path& path) {
    raw_.clear();
    std::FILE* f = rac1::platform::open_file(path, "rb");
    if (f == nullptr) return Status::NotFound;
    std::vector<uint8_t> bytes;
    uint8_t buf[65536];
    for (;;) {
        const std::size_t n = std::fread(buf, 1, sizeof buf, f);
        bytes.insert(bytes.end(), buf, buf + n);
        if (n < sizeof buf) break;
        if (bytes.size() > 4 * kImageSize) break;  // far larger than any card: refused below
    }
    const bool failed = std::ferror(f) != 0;
    std::fclose(f);
    if (failed) return Status::Io;
    return open_bytes(std::move(bytes));
}

Status CardImage::format() {
    raw_.assign(kImageSize, 0xff);
    geo_ = Geometry();
    geo_.page_size = kPageSize;
    geo_.pages_per_cluster = kPagesPerCluster;
    geo_.pages_per_block = kPagesPerBlock;
    geo_.clusters = kClusters;
    geo_.alloc_first = kFormatAllocFirst;
    geo_.alloc_count = kFormatAllocCount;
    geo_.root_cluster = 0;
    geo_.backup_block1 = kFormatBackup1;
    geo_.backup_block2 = kFormatBackup2;
    geo_.spare = true;
    std::memset(ifc_, 0, sizeof ifc_);
    ifc_[0] = kFormatIndirect;

    const uint32_t cs = geo_.cluster_size();
    std::vector<uint8_t> c(cs, 0xff);
    // The superblock (page 0; page 1 0xff).
    std::fill(c.begin(), c.begin() + kPageSize, static_cast<uint8_t>(0));
    std::memcpy(&c[0], kMagic, kMagicSize);
    std::memcpy(&c[0x1c], "1.2.0.0", 7);
    wr16(&c[0x28], static_cast<uint16_t>(kPageSize));
    wr16(&c[0x2a], static_cast<uint16_t>(kPagesPerCluster));
    wr16(&c[0x2c], static_cast<uint16_t>(kPagesPerBlock));
    wr16(&c[0x2e], 0xff00);
    wr32(&c[0x30], kClusters);
    wr32(&c[0x34], kFormatAllocFirst);
    wr32(&c[0x38], kFormatAllocCount);
    wr32(&c[0x3c], 0);
    wr32(&c[0x40], kFormatBackup1);
    wr32(&c[0x44], kFormatBackup2);
    wr32(&c[0x50], kFormatIndirect);
    for (int i = 0; i < 32; ++i) wr32(&c[0xd0 + 4 * i], 0xffffffffu);
    c[0x150] = kCardType;
    c[0x151] = kCardFlags;
    for (const SuperWord& w : kSuperTail) wr32(&c[w.offset], w.value);
    std::fill(c.begin() + kSuperTailEnd, c.begin() + kPageSize, static_cast<uint8_t>(0xff));
    write_cluster(0, c.data());
    // The system clusters before the indirect one: 0xff, written.
    std::fill(c.begin(), c.end(), static_cast<uint8_t>(0xff));
    for (uint32_t k = 1; k < kFormatIndirect; ++k) write_cluster(k, c.data());
    // The indirect cluster: the FAT's clusters, then 0xffffffff.
    for (uint32_t i = 0; i < kFormatFatCount; ++i) wr32(&c[4 * i], kFormatFatFirst + i);
    write_cluster(kFormatIndirect, c.data());
    // The FAT: the root's one cluster in use, the allocatable area free, the entries past it 0xffffffff.
    const uint32_t per = cs / 4;
    for (uint32_t k = 0; k < kFormatFatCount; ++k) {
        for (uint32_t i = 0; i < per; ++i) {
            const uint32_t n = k * per + i;
            wr32(&c[4 * i], n == 0 ? kFatEnd : (n < kFormatAllocCount ? kFatFree : 0xffffffffu));
        }
        write_cluster(kFormatFatFirst + k, c.data());
    }
    // The root: "." (its entry count, 2) and "..".
    const Time t = now();
    std::fill(c.begin(), c.end(), static_cast<uint8_t>(0xff));
    const std::vector<uint8_t> self = make_entry(kModeNewDir, 2, 0, 0, t, t, ".");
    const std::vector<uint8_t> up = make_entry(kModeRootParent, 0, 0, 0, t, t, "..");
    std::memcpy(&c[0], self.data(), kEntrySize);
    std::memcpy(&c[kEntrySize], up.data(), kEntrySize);
    write_cluster(kFormatAllocFirst, c.data());
    return check();
}

Status CardImage::save(const std::filesystem::path& path) const {
    if (raw_.empty()) return Status::NotFound;
    std::filesystem::path tmp = path, bak = path;
    tmp += ".tmp";
    bak += ".bak";
    std::FILE* f = rac1::platform::open_file(tmp, "wb");
    if (f == nullptr) return Status::Io;
    const bool wrote = std::fwrite(raw_.data(), 1, raw_.size(), f) == raw_.size();
    std::error_code ec;
    if (std::fclose(f) != 0 || !wrote) {
        std::filesystem::remove(tmp, ec);
        return Status::Io;
    }
    const bool had = std::filesystem::exists(path, ec);
    if (had) {
        std::filesystem::rename(path, bak, ec);  // replaces an older .bak (on Windows too)
        if (ec) {
            std::error_code ec2;
            std::filesystem::remove(tmp, ec2);
            return Status::Io;
        }
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::error_code ec2;
        if (had) std::filesystem::rename(bak, path, ec2);
        std::filesystem::remove(tmp, ec2);
        return Status::Io;
    }
    return Status::Ok;
}

}  // namespace ps2_card
