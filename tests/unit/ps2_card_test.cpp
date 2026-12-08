// The PS2 memory card library (src/formats/ps2_card/): its code against a real card image when one is given, and its
// writes on blank cards it formats itself.
//
//   ps2_card_test [--card <a COPY of a raw card image>] [--listing <the listing of the same image>] [--tmp <folder>]
//
// Four parts:
//   (a) with --card and --listing: the image listed through the library, in the listing's text form, equals the listing
//       made by an independent reader of the same image (line by line after its first, which names the file);
//   (b) with --card: every page whose spare bytes are not all 0xff carries the code ecc.h computes from its data (the
//       superblock's cluster is reported, not required: the library never writes it on an image it opened); a page
//       whose spare bytes are all 0xff has all-0xff data (erased);
//   (c) with --card, in memory and on copies in --tmp: a save file replaced and others created and removed in the
//       game's directory, read back, the image saved, reopened and listed again; every page the writes changed lies in
//       the FAT, the game directory's clusters, its files' clusters or the root's cluster holding its entry, and carries
//       its code; every other directory's entries, clusters and spare bytes are byte-identical;
//   (d) always: a blank card formatted, files and directories written, replaced, removed, read back, saved and opened
//       again; a full card refused without a change; the same calls on a product directory in --tmp, and a copy from
//       one card to the other;
//   (e) always: a folder card formatted in --tmp: its superblock file, the same calls, its index read back (written by
//       the library, and hand-written in both YAML styles), the times against independently computed values, the
//       names and places it refuses, a full card, and copies to and from a card image.
// The output gives counts only: no names or bytes from the card.
#include <formats/ps2_card/card.h>
#include <formats/ps2_card/card_image.h>
#include <formats/ps2_card/ecc.h>
#include <formats/ps2_card/folder_card.h>
#include <formats/ps2_card/product_dir.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace pc = ps2_card;
namespace fs = std::filesystem;

namespace {

int g_checks = 0, g_failed = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        ++g_checks;                                                       \
        if (!(cond)) {                                                    \
            ++g_failed;                                                   \
            std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

#define CHECK_OK(expr)                                                                                       \
    do {                                                                                                     \
        const pc::Status s_ = (expr);                                                                        \
        ++g_checks;                                                                                          \
        if (s_ != pc::Status::Ok) {                                                                          \
            ++g_failed;                                                                                      \
            std::printf("  FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, #expr, pc::status_name(s_));           \
        }                                                                                                    \
    } while (0)

#define CHECK_STATUS(expr, st)                                                                                    \
    do {                                                                                                          \
        const pc::Status s_ = (expr);                                                                             \
        ++g_checks;                                                                                               \
        if (s_ != (st)) {                                                                                         \
            ++g_failed;                                                                                           \
            std::printf("  FAIL %s:%d: %s: %s, expected %s\n", __FILE__, __LINE__, #expr, pc::status_name(s_),   \
                        pc::status_name(st));                                                                     \
        }                                                                                                         \
    } while (0)

constexpr uint32_t kRecord = 528;  // a page with its spare bytes

uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

std::vector<uint8_t> pattern(std::size_t n, uint32_t seed) {
    std::vector<uint8_t> v(n);
    uint32_t x = seed * 2654435761u + 1;
    for (auto& b : v) {
        x = x * 1103515245u + 12345u;
        b = static_cast<uint8_t>(x >> 16);
    }
    return v;
}

// ---- (b) the spare bytes' code ----

struct EccCount {
    uint32_t erased = 0, erased_data_not_ff = 0, coded = 0, equal = 0, differ = 0, differ_outside_cluster0 = 0;
    std::vector<uint32_t> differing;
};

EccCount count_ecc(const std::vector<uint8_t>& raw) {
    EccCount c;
    const uint32_t pages = static_cast<uint32_t>(raw.size() / kRecord);
    for (uint32_t p = 0; p < pages; ++p) {
        const uint8_t* d = &raw[static_cast<std::size_t>(p) * kRecord];
        const uint8_t* s = d + 512;
        if (std::all_of(s, s + 16, [](uint8_t b) { return b == 0xff; })) {
            ++c.erased;
            if (!std::all_of(d, d + 512, [](uint8_t b) { return b == 0xff; })) ++c.erased_data_not_ff;
            continue;
        }
        ++c.coded;
        if (pc::ecc_page_matches(d, s)) {
            ++c.equal;
        } else {
            ++c.differ;
            if (p >= 2) ++c.differ_outside_cluster0;
            if (c.differing.size() < 16) c.differing.push_back(p);
        }
    }
    return c;
}

void print_ecc(const char* what, const EccCount& c) {
    std::printf("  %s: %u pages with spare bytes all 0xff (data all 0xff too: %u), %u coded: %u equal, %u differ",
                what, c.erased, c.erased - c.erased_data_not_ff, c.coded, c.equal, c.differ);
    if (!c.differing.empty()) {
        std::printf(" (pages");
        for (uint32_t p : c.differing) std::printf(" %u", p);
        std::printf(")");
    }
    std::printf("\n");
}

void ecc_vectors() {
    // Codes of three chunks, computed by an independent implementation of the same rule (Python, checked on the image).
    uint8_t chunk[128] = {}, out[3];
    chunk[5] = 1;
    pc::ecc_chunk(chunk, out);
    CHECK(out[0] == 0x70 && out[1] == 0x05 && out[2] == 0x7a);
    for (int i = 0; i < 128; ++i) chunk[i] = static_cast<uint8_t>(i);
    pc::ecc_chunk(chunk, out);
    CHECK(out[0] == 0x77 && out[1] == 0x7f && out[2] == 0x7f);
    for (int i = 0; i < 128; ++i) chunk[i] = static_cast<uint8_t>(i * 37 + 11);
    pc::ecc_chunk(chunk, out);
    CHECK(out[0] == 0x07 && out[1] == 0x5e && out[2] == 0x21);
    uint8_t page[512], spare[16];
    std::memset(page, 0, sizeof page);
    pc::ecc_page_spare(page, spare);
    const uint8_t zero_spare[16] = {0x77, 0x7f, 0x7f, 0x77, 0x7f, 0x7f, 0x77, 0x7f, 0x7f, 0x77, 0x7f, 0x7f, 0, 0, 0, 0};
    CHECK(std::memcmp(spare, zero_spare, 16) == 0);
}

// ---- (a) the listing ----

// The game's save checksum (CRC-16, polynomial 0x1f45, register 0xedb88320), as the independent reader computes it.
uint32_t crc16(const uint8_t* b, std::size_t n) {
    uint32_t c = 0xedb88320u;
    for (std::size_t i = 0; i < n; ++i) {
        c ^= static_cast<uint32_t>(b[i]) << 8;
        for (int k = 0; k < 8; ++k) c = (c & 0x8000) ? ((c << 1) ^ 0x1f45u) : (c << 1);
    }
    return c & 0xffff;
}

bool game_dir(const std::string& name) {
    return name.size() >= 12 && name.compare(name.size() - 7, 7, "RATCHET") == 0 &&
           (name.compare(0, 12, "BASCUS-97199") == 0 || name.compare(0, 12, "BESCES-50916") == 0);
}

std::vector<std::string> listing_of(const pc::CardImage& img) {
    std::vector<std::string> lines;
    const auto& g = img.geometry();
    char buf[512];
    std::snprintf(buf, sizeof buf, "page %u (+%u spare), %u pages/cluster, %u clusters, alloc %u..%u, root %u", g.page_size,
                  g.spare ? 16u : 0u, g.pages_per_cluster, g.clusters, g.alloc_first, g.alloc_count, g.root_cluster);
    lines.push_back(buf);
    std::vector<pc::Entry> root;
    CHECK_OK(img.list("", root));
    for (const pc::Entry& d : root) {
        if (!d.is_dir) {
            lines.push_back(d.name + "\tfile\t" + std::to_string(d.size) + " bytes");
            continue;
        }
        std::vector<pc::Entry> files;
        CHECK_OK(img.list(d.name, files));
        std::string l = d.name + "/\t" + std::to_string(files.size()) + " files\t";
        for (std::size_t i = 0; i < files.size(); ++i) l += (i ? ", " : "") + files[i].name + " " + std::to_string(files[i].size);
        lines.push_back(l);
        if (!game_dir(d.name)) continue;
        for (const pc::Entry& f : files) {
            if (f.name.size() < 8 || f.name.compare(0, 4, "save") != 0 || f.name.compare(f.name.size() - 4, 4, ".bin") != 0) continue;
            std::vector<uint8_t> b;
            CHECK_OK(img.read_file(d.name + "/" + f.name, b));
            if (b.size() < 8) continue;
            std::size_t at = 8;
            int ok = 0, nb = 0;
            while (at + 8 <= b.size() && nb < 21) {
                const uint32_t ln = rd32(&b[at]), cs = rd32(&b[at + 4]);
                const std::size_t end = std::min<std::size_t>(b.size(), at + 8 + static_cast<std::size_t>(ln));
                ok += crc16(&b[at + 8], end - (at + 8)) == cs;
                ++nb;
                at += 8 + static_cast<std::size_t>(ln);
            }
            std::snprintf(buf, sizeof buf, "\t%s/%s\t%zu bytes, header %u / %u, %d blocks, %d checksums ok", d.name.c_str(),
                          f.name.c_str(), b.size(), rd32(&b[0]), rd32(&b[4]), nb, ok);
            lines.push_back(buf);
        }
    }
    return lines;
}

void part_a(const pc::CardImage& img, const std::string& listing_path) {
    std::printf("(a) the listing\n");
    std::ifstream in(listing_path, std::ios::binary);
    CHECK(in.good());
    std::vector<std::string> want;
    std::string line;
    while (std::getline(in, line)) want.push_back(line);
    while (!want.empty() && want.back().empty()) want.pop_back();
    CHECK(!want.empty());
    if (want.empty()) return;
    // The reader's first line: "# <file>: <geometry>".
    const std::size_t colon = want[0].find(": ");
    CHECK(colon != std::string::npos);
    want[0] = colon == std::string::npos ? std::string() : want[0].substr(colon + 2);
    const std::vector<std::string> got = listing_of(img);
    int equal = 0, differ = 0;
    for (std::size_t i = 0; i < std::max(want.size(), got.size()); ++i) {
        if (i < want.size() && i < got.size() && want[i] == got[i]) {
            ++equal;
        } else {
            ++differ;
            std::printf("  line %zu differs\n", i + 1);
        }
    }
    std::printf("  %zu lines from the reader, %zu from the library: %d equal, %d differ\n", want.size(), got.size(), equal, differ);
    CHECK(differ == 0 && want.size() == got.size());
}

// ---- (c) writes on a copy of the image ----

struct Superblock {
    uint32_t alloc_first = 0, root = 0;
    std::vector<uint32_t> fat_clusters, system;  // the FAT's clusters; the indirect ones
};

Superblock superblock_of(const std::vector<uint8_t>& raw) {
    Superblock s;
    const uint8_t* sb = raw.data();
    s.alloc_first = rd32(sb + 0x34);
    s.root = rd32(sb + 0x3c);
    const uint32_t ifc0 = rd32(sb + 0x50);
    s.system.push_back(ifc0);
    for (uint32_t i = 0; i < 256; ++i) {
        const uint32_t page = ifc0 * 2 + i / 128;
        const uint32_t c = rd32(&raw[static_cast<std::size_t>(page) * kRecord + (i % 128) * 4]);
        if (c == 0xffffffffu) break;
        s.fat_clusters.push_back(c);
    }
    return s;
}

bool cluster_equal(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t c) {
    const std::size_t off = static_cast<std::size_t>(c) * 2 * kRecord;
    return std::memcmp(&a[off], &b[off], 2 * kRecord) == 0;
}

void part_c(const pc::CardImage& original, const fs::path& tmp) {
    std::printf("(c) writes on a copy\n");
    pc::CardImage img = original;
    const std::vector<uint8_t> before = original.bytes();
    std::vector<pc::Entry> root;
    CHECK_OK(img.list("", root));
    std::string dir;
    for (const char* want : {"BASCUS-97199RATCHET", "BESCES-50916RATCHET"}) {
        for (const pc::Entry& e : root) {
            if (dir.empty() && e.is_dir && e.name == want) dir = e.name;
        }
    }
    CHECK(!dir.empty());
    if (dir.empty()) return;
    std::vector<pc::Entry> files_before;
    CHECK_OK(img.list(dir, files_before));
    const uint32_t free_before = img.free_clusters();

    // The clusters the writes may change: the FAT's, the directory's and its files' (before and after), the root's
    // cluster holding the directory's entry.
    std::set<uint32_t> allowed;
    const Superblock sb = superblock_of(before);
    allowed.insert(sb.fat_clusters.begin(), sb.fat_clusters.end());
    auto add_chain = [&](const pc::CardImage& im, const std::string& path) {
        std::vector<uint32_t> cl;
        if (im.clusters_of(path, cl) == pc::Status::Ok) allowed.insert(cl.begin(), cl.end());
    };
    add_chain(img, dir);
    for (const pc::Entry& f : files_before) add_chain(img, dir + "/" + f.name);
    std::size_t dir_index = 0;
    for (std::size_t i = 0; i < root.size(); ++i) {
        if (root[i].name == dir) dir_index = i + 2;  // the root's own "." and ".." come first
    }
    std::vector<uint32_t> root_chain;
    CHECK_OK(img.clusters_of("", root_chain));
    CHECK(dir_index * 512 / 1024 < root_chain.size());
    if (dir_index * 512 / 1024 < root_chain.size()) allowed.insert(root_chain[dir_index * 512 / 1024]);

    // The writes: save0.bin replaced, save9.bin created (the directory grows when its clusters are full), read back,
    // removed, save8.bin created in its place.
    pc::Time t;
    t.year = 2026;
    t.month = 11;
    t.day = 30;
    t.hour = 12;
    img.set_clock(t);
    std::size_t save_size = 59912;
    for (const pc::Entry& f : files_before) {
        if (f.name == "save0.bin") save_size = f.size;
    }
    const std::vector<uint8_t> a = pattern(save_size, 1), b = pattern(save_size, 2), c = pattern(5000, 3);
    pc::Entry old0;
    CHECK_OK(img.stat(dir + "/save0.bin", old0));
    CHECK_OK(img.write_file(dir + "/save0.bin", a));
    CHECK_OK(img.write_file(dir + "/save9.bin", b));
    std::vector<uint8_t> back;
    CHECK_OK(img.read_file(dir + "/save0.bin", back));
    CHECK(back == a);
    CHECK_OK(img.read_file(dir + "/save9.bin", back));
    CHECK(back == b);
    add_chain(img, dir);
    add_chain(img, dir + "/save0.bin");
    add_chain(img, dir + "/save9.bin");
    CHECK_OK(img.remove(dir + "/save9.bin"));
    CHECK_STATUS(img.read_file(dir + "/save9.bin", back), pc::Status::NotFound);
    CHECK_OK(img.write_file(dir + "/save8.bin", c));
    add_chain(img, dir + "/save8.bin");
    CHECK_OK(img.read_file(dir + "/save8.bin", back));
    CHECK(back == c);
    pc::Entry e0, d0;
    CHECK_OK(img.stat(dir + "/save0.bin", e0));
    CHECK(e0.size == a.size() && e0.created == old0.created && e0.modified == t && e0.mode == old0.mode);
    CHECK_OK(img.stat(dir, d0));
    CHECK(d0.modified == t);
    const uint32_t c8 = static_cast<uint32_t>((c.size() + 1023) / 1024);
    std::vector<pc::Entry> files_after;
    CHECK_OK(img.list(dir, files_after));
    CHECK(files_after.size() == files_before.size() + 1);
    // the directory: its entries as before (save0.bin's size and time aside), then save8.bin
    bool same = files_after.size() == files_before.size() + 1;
    for (std::size_t i = 0; same && i < files_before.size(); ++i) {
        const pc::Entry& x = files_before[i];
        const pc::Entry& y = files_after[i];
        same = x.name == y.name && x.mode == y.mode && x.created == y.created &&
               (x.name == "save0.bin" || (x.size == y.size && x.modified == y.modified));
    }
    CHECK(same);
    CHECK(files_after.back().name == "save8.bin" && files_after.back().size == c.size());
    std::vector<uint32_t> dir_chain;
    CHECK_OK(img.clusters_of(dir, dir_chain));
    const uint32_t grew = static_cast<uint32_t>(dir_chain.size()) - static_cast<uint32_t>(
        (static_cast<std::size_t>(files_before.size() + 2) * 512 + 1023) / 1024);
    CHECK(img.free_clusters() == free_before - c8 - grew);

    // Saved, saved again (the first kept as .bak), opened again.
    const fs::path out = tmp / "card_c.ps2";
    CHECK_OK(img.save(out));
    CHECK_OK(img.save(out));
    CHECK(fs::exists(tmp / "card_c.ps2.bak") && !fs::exists(tmp / "card_c.ps2.tmp"));
    pc::CardImage again;
    CHECK_OK(again.open(out));
    CHECK(again.bytes() == img.bytes());
    CHECK_OK(again.read_file(dir + "/save8.bin", back));
    CHECK(back == c);
    const std::vector<uint8_t>& after = again.bytes();

    // Every changed page in the allowed clusters, with its code; the superblock's cluster and the backup blocks unchanged.
    uint32_t changed = 0, changed_outside = 0, changed_bad_code = 0;
    for (uint32_t p = 0; p < before.size() / kRecord; ++p) {
        const std::size_t off = static_cast<std::size_t>(p) * kRecord;
        if (std::memcmp(&before[off], &after[off], kRecord) == 0) continue;
        ++changed;
        if (allowed.count(p / 2) == 0) ++changed_outside;
        if (!pc::ecc_page_matches(&after[off], &after[off + 512])) ++changed_bad_code;
    }
    std::printf("  %u pages changed: %u outside the allowed clusters, %u without their code\n", changed, changed_outside,
                changed_bad_code);
    CHECK(changed > 0 && changed_outside == 0 && changed_bad_code == 0);
    CHECK(cluster_equal(before, after, 0));
    for (uint32_t cl = 8176; cl < 8192; ++cl) CHECK(cluster_equal(before, after, cl));

    // The other directories: their root entries, their own clusters and their files' clusters byte for byte.
    std::vector<pc::Entry> root_after;
    CHECK_OK(again.list("", root_after));
    CHECK(root_after.size() == root.size());
    uint32_t dirs = 0, entries_same = 0, clusters = 0, clusters_same = 0, file_count = 0;
    for (std::size_t i = 0; i < root.size(); ++i) {
        const std::string& name = root[i].name;
        if (name == dir) continue;
        ++dirs;
        // the root entry's 512 bytes
        const std::size_t k = i + 2, byte = k * 512;
        if (byte / 1024 < root_chain.size()) {
            const std::size_t off = static_cast<std::size_t>(root_chain[byte / 1024]) * 2 * kRecord + (byte % 1024 / 512) * kRecord;
            entries_same += std::memcmp(&before[off], &after[off], kRecord) == 0;
        }
        std::vector<std::string> paths = {name};
        if (root[i].is_dir) {
            std::vector<pc::Entry> fb, fa;
            CHECK_OK(original.list(name, fb));
            CHECK_OK(again.list(name, fa));
            CHECK(fb.size() == fa.size());
            for (std::size_t j = 0; j < fb.size() && j < fa.size(); ++j) {
                CHECK(fb[j].name == fa[j].name && fb[j].size == fa[j].size && fb[j].mode == fa[j].mode &&
                      fb[j].created == fa[j].created && fb[j].modified == fa[j].modified);
                paths.push_back(name + "/" + fb[j].name);
            }
        }
        for (const std::string& p : paths) {
            if (p != name) ++file_count;
            std::vector<uint32_t> cb, ca;
            CHECK_OK(original.clusters_of(p, cb));
            CHECK_OK(again.clusters_of(p, ca));
            CHECK(cb == ca);
            for (uint32_t cl : cb) {
                ++clusters;
                clusters_same += cluster_equal(before, after, cl);
            }
        }
    }
    std::printf("  %u other directories (%u files): %u of %u root entries identical, %u of %u clusters identical\n", dirs,
                file_count, entries_same, dirs, clusters_same, clusters);
    CHECK(entries_same == dirs && clusters_same == clusters && clusters > 0);
    const EccCount ec = count_ecc(after);
    print_ecc("the written image's pages", ec);
    CHECK(ec.differ_outside_cluster0 == 0 && ec.erased_data_not_ff == 0);

    // The game's directory copied to a product directory and back onto the image: the same files.
    pc::ProductDir pd;
    fs::create_directories(tmp / "product_c");
    CHECK_OK(pd.open(tmp / "product_c"));
    CHECK_OK(pd.make_dir(dir));
    uint32_t copied = 0, copied_same = 0;
    for (const pc::Entry& f : files_after) {
        std::vector<uint8_t> x, y;
        CHECK_OK(again.read_file(dir + "/" + f.name, x));
        CHECK_OK(pd.write_file(dir + "/" + f.name, x));
        CHECK_OK(pd.read_file(dir + "/" + f.name, y));
        ++copied;
        copied_same += x == y;
    }
    std::vector<pc::Entry> pl;
    CHECK_OK(pd.list(dir, pl));
    CHECK(pl.size() == files_after.size());
    std::printf("  %u files copied to a product directory: %u read back identical\n", copied, copied_same);
    CHECK(copied_same == copied);
}

// ---- (d) blank cards ----

void common_calls(pc::Card& card, const char* what) {
    // the same calls on any card
    CHECK_OK(card.make_dir("TEST-00000DIR"));
    CHECK_STATUS(card.make_dir("TEST-00000DIR"), pc::Status::Exists);
    CHECK_STATUS(card.make_dir("NO/SUCH"), pc::Status::NotFound);
    CHECK_STATUS(card.write_file("NO/file", {1}), pc::Status::NotFound);
    CHECK_STATUS(card.write_file("TEST-00000DIR/" + std::string(32, 'x'), {1}), pc::Status::BadName);
    CHECK_STATUS(card.write_file("TEST-00000DIR/..", {1}), pc::Status::BadName);
    CHECK_STATUS(card.write_file("TEST-00000DIR", {1}), pc::Status::IsADirectory);
    const std::size_t sizes[] = {0, 1, 511, 512, 1023, 1024, 1025, 59912, 131072};
    int k = 0;
    for (std::size_t n : sizes) {
        CHECK_OK(card.write_file("TEST-00000DIR/f" + std::to_string(k), pattern(n, static_cast<uint32_t>(10 + k))));
        ++k;
    }
    k = 0;
    int same = 0;
    for (std::size_t n : sizes) {
        std::vector<uint8_t> back;
        CHECK_OK(card.read_file("TEST-00000DIR/f" + std::to_string(k), back));
        same += back == pattern(n, static_cast<uint32_t>(10 + k));
        ++k;
    }
    CHECK(same == k);
    std::vector<pc::Entry> l;
    CHECK_OK(card.list("TEST-00000DIR", l));
    CHECK(l.size() == sizeof sizes / sizeof sizes[0]);
    // replaced bigger and smaller, removed, a removed name written again
    CHECK_OK(card.write_file("TEST-00000DIR/f1", pattern(70000, 99)));
    CHECK_OK(card.write_file("TEST-00000DIR/f7", pattern(10, 98)));
    std::vector<uint8_t> back;
    CHECK_OK(card.read_file("TEST-00000DIR/f1", back));
    CHECK(back == pattern(70000, 99));
    CHECK_OK(card.read_file("TEST-00000DIR/f7", back));
    CHECK(back == pattern(10, 98));
    CHECK_OK(card.remove("TEST-00000DIR/f3"));
    CHECK_STATUS(card.remove("TEST-00000DIR/f3"), pc::Status::NotFound);
    CHECK_STATUS(card.remove("TEST-00000DIR"), pc::Status::NotEmpty);
    CHECK_OK(card.write_file("TEST-00000DIR/f3", pattern(3000, 97)));
    CHECK_OK(card.read_file("TEST-00000DIR/f3", back));
    CHECK(back == pattern(3000, 97));
    CHECK_STATUS(card.read_file("TEST-00000DIR", back), pc::Status::IsADirectory);
    CHECK_STATUS(card.list("TEST-00000DIR/f3", l), pc::Status::NotADirectory);
    // a nested directory, and an empty one removed
    CHECK_OK(card.make_dir("TEST-00000DIR/sub"));
    CHECK_OK(card.write_file("TEST-00000DIR/sub/g", pattern(2048, 96)));
    CHECK_OK(card.read_file("TEST-00000DIR/sub/g", back));
    CHECK(back == pattern(2048, 96));
    CHECK_OK(card.remove("TEST-00000DIR/sub/g"));
    CHECK_OK(card.remove("TEST-00000DIR/sub"));
    CHECK_OK(card.make_dir("TEST-00001DIR"));
    CHECK_OK(card.remove("TEST-00001DIR"));
    pc::Entry root;
    CHECK_OK(card.stat("", root));
    CHECK(root.is_dir);
    CHECK_OK(card.list("", l));
    CHECK(l.size() == 1 && l[0].name == "TEST-00000DIR" && l[0].is_dir);
    std::printf("  %s: the common calls done\n", what);
}

void part_d(const fs::path& tmp) {
    std::printf("(d) blank cards\n");
    pc::CardImage img;
    pc::Time t;
    t.year = 2026;
    t.month = 11;
    t.day = 30;
    img.set_clock(t);
    CHECK_OK(img.format());
    CHECK(img.bytes().size() == pc::CardImage::kImageSize);
    const uint32_t free0 = img.free_clusters();
    CHECK(free0 == 8134);
    std::vector<pc::Entry> l;
    CHECK_OK(img.list("", l));
    CHECK(l.empty());
    EccCount ec = count_ecc(img.bytes());
    print_ecc("formatted", ec);
    CHECK(ec.differ == 0 && ec.erased_data_not_ff == 0 && ec.coded == 84);  // clusters 0..41 written

    common_calls(img, "image");
    ec = count_ecc(img.bytes());
    print_ecc("after the calls", ec);
    CHECK(ec.differ == 0 && ec.erased_data_not_ff == 0);

    // the root grows past its first cluster
    for (int i = 0; i < 5; ++i) CHECK_OK(img.make_dir("R" + std::to_string(i)));
    std::vector<uint32_t> rc;
    CHECK_OK(img.clusters_of("", rc));
    CHECK(rc.size() == 4);  // 2 + 1 + 5 entries
    CHECK_OK(img.list("", l));
    CHECK(l.size() == 6);

    // a full card: refused, nothing changed; then filled exactly
    const std::vector<uint8_t> snapshot = img.bytes();
    const uint32_t fr = img.free_clusters();
    CHECK_STATUS(img.write_file("R0/big", pattern(static_cast<std::size_t>(fr + 1) * 1024, 5)), pc::Status::NoRoom);
    CHECK(img.bytes() == snapshot);
    // (R0 holds "." and "..": its new entry takes one more cluster)
    const std::vector<uint8_t> big = pattern(static_cast<std::size_t>(fr - 1) * 1024 - 7, 5);
    CHECK_OK(img.write_file("R0/big", big));
    CHECK(img.free_clusters() == 0);
    CHECK_STATUS(img.write_file("R0/more", {1}), pc::Status::NoRoom);
    CHECK_STATUS(img.make_dir("R9"), pc::Status::NoRoom);
    std::vector<uint8_t> back;
    CHECK_OK(img.read_file("R0/big", back));
    CHECK(back == big);
    CHECK_OK(img.remove("R0/big"));
    CHECK(img.free_clusters() == fr - 1);

    // saved and opened again; damaged copies refused
    const fs::path out = tmp / "card_d.ps2";
    CHECK_OK(img.save(out));
    pc::CardImage again;
    CHECK_OK(again.open(out));
    CHECK(again.bytes() == img.bytes());
    CHECK_OK(again.read_file("TEST-00000DIR/f8", back));
    CHECK(back == pattern(131072, 18));
    std::vector<uint8_t> bad = img.bytes();
    bad.resize(bad.size() - 1);
    pc::CardImage broken;
    CHECK_STATUS(broken.open_bytes(bad), pc::Status::Corrupt);
    bad = img.bytes();
    bad[0] = 'X';
    CHECK_STATUS(broken.open_bytes(bad), pc::Status::Corrupt);
    CHECK_STATUS(broken.list("", l), pc::Status::NotFound);
    CHECK_STATUS(broken.open(tmp / "no_such.ps2"), pc::Status::NotFound);
    // an image without spare bytes: the same card
    std::vector<uint8_t> plain;
    for (std::size_t p = 0; p < img.bytes().size() / kRecord; ++p)
        plain.insert(plain.end(), img.bytes().begin() + static_cast<std::ptrdiff_t>(p * kRecord),
                     img.bytes().begin() + static_cast<std::ptrdiff_t>(p * kRecord + 512));
    pc::CardImage nospare;
    CHECK_OK(nospare.open_bytes(plain));
    CHECK(!nospare.geometry().spare);
    CHECK_OK(nospare.read_file("TEST-00000DIR/f8", back));
    CHECK(back == pattern(131072, 18));
    CHECK_OK(nospare.write_file("TEST-00000DIR/f9", pattern(4000, 6)));
    CHECK_OK(nospare.read_file("TEST-00000DIR/f9", back));
    CHECK(back == pattern(4000, 6));
    CHECK(nospare.bytes().size() == plain.size());

    // a product directory
    const fs::path folder = tmp / "product_d";
    std::error_code ec2;
    fs::remove_all(folder, ec2);
    fs::create_directories(folder);
    pc::ProductDir pd;
    CHECK_STATUS(pd.list("", l), pc::Status::NotFound);
    CHECK_OK(pd.open(folder));
    common_calls(pd, "product directory");
    CHECK(!fs::exists(folder / "TEST-00000DIR" / "f1.tmp"));

    // one card copied onto the other: every file, both ways
    pc::CardImage copy;
    CHECK_OK(copy.format());
    std::vector<pc::Entry> files;
    CHECK_OK(pd.list("TEST-00000DIR", files));
    CHECK_OK(copy.make_dir("TEST-00000DIR"));
    int same = 0;
    for (const pc::Entry& f : files) {
        std::vector<uint8_t> x, y;
        CHECK_OK(pd.read_file("TEST-00000DIR/" + f.name, x));
        CHECK_OK(copy.write_file("TEST-00000DIR/" + f.name, x));
        CHECK_OK(copy.read_file("TEST-00000DIR/" + f.name, y));
        same += x == y;
    }
    CHECK(same == static_cast<int>(files.size()));
    std::vector<pc::Entry> files2;
    CHECK_OK(copy.list("TEST-00000DIR", files2));
    CHECK(files2.size() == files.size());
    std::printf("  %zu files copied from the product directory to a new image: %d identical\n", files.size(), same);
    std::printf("  free clusters: %u after formatting, %u on the copy\n", free0, copy.free_clusters());
}


// ---- (e) a folder card ----

void write_text(const fs::path& p, const std::string& text) {
    std::ofstream f(p, std::ios::binary);
    f << text;
}

std::string read_text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

void part_e(const fs::path& tmp) {
    std::printf("(e) a folder card\n");
    // the times: card dates against seconds since 1970 as UTC (values from Python's calendar.timegm)
    struct Vec {
        uint16_t y;
        uint8_t mo, d, h, mi, s;
        int64_t secs;
    };
    const Vec vecs[] = {{2026, 11, 30, 12, 34, 56, 1796042096}, {2000, 2, 29, 0, 0, 0, 951782400}, {1970, 1, 1, 0, 0, 0, 0},
                        {2099, 12, 31, 23, 59, 59, 4102444799}, {1999, 3, 1, 1, 2, 3, 920250123}};
    int times_same = 0;
    for (const Vec& v : vecs) {
        pc::Time t;
        t.year = v.y, t.month = v.mo, t.day = v.d, t.hour = v.h, t.min = v.mi, t.sec = v.s;
        times_same += pc::FolderCard::seconds_of(t) == v.secs && pc::FolderCard::time_of(v.secs) == t;
    }
    CHECK(times_same == 5);
    std::printf("  times: %d of 5 equal both ways\n", times_same);

    const fs::path folder = tmp / "folder_e";
    std::error_code ec;
    fs::remove_all(folder, ec);
    pc::FolderCard fc;
    CHECK_STATUS(fc.open(folder), pc::Status::NotFound);
    fs::create_directories(folder);
    CHECK_STATUS(fc.open(folder), pc::Status::Corrupt);  // not formatted
    write_text(folder / "x", "y");
    CHECK_STATUS(fc.format(folder), pc::Status::NotEmpty);
    fs::remove(folder / "x");
    pc::Time t;
    t.year = 2026, t.month = 11, t.day = 30, t.hour = 12, t.min = 34, t.sec = 56;
    fc.set_clock(t);
    CHECK_OK(fc.format(folder));
    // the superblock file: a formatted image's first erase block without its spare bytes
    pc::CardImage img;
    CHECK_OK(img.format());
    const std::string sb = read_text(folder / pc::FolderCard::kSuperblockFile);
    CHECK(sb.size() == pc::FolderCard::kSuperblockSize);
    CHECK(sb.compare(0, 28, "Sony PS2 Memory Card Format ") == 0 && static_cast<uint8_t>(sb[0x16]) == 0x6f);
    CHECK(std::memcmp(sb.data(), img.bytes().data(), 512) == 0);
    CHECK(pc::FolderCard::looks_like(folder));
    CHECK(fc.free_clusters() == img.free_clusters());
    std::vector<pc::Entry> l;
    CHECK_OK(fc.list("", l));
    CHECK(l.empty());

    common_calls(fc, "folder card");
    CHECK(!fs::exists(folder / "TEST-00000DIR" / "f1.tmp"));
    // the index the library wrote: the files' orders and times, the directory's own times
    const std::string idx = read_text(folder / "TEST-00000DIR" / pc::FolderCard::kIndexFile);
    CHECK(idx.find("$ROOT:\n  timeCreated: 1796042096\n  timeModified: 1796042096\n") == 0);
    CHECK(idx.find("f0:\n  order: 1\n  timeCreated: 1796042096\n  timeModified: 1796042096\n") != std::string::npos);
    CHECK(idx.find("f3:") != std::string::npos && idx.find("sub:") == std::string::npos);
    CHECK_OK(fc.list("TEST-00000DIR", l));
    // f3 was removed and written again: it is now last
    CHECK(l.size() == 9 && l.back().name == "f3" && l.front().name == "f0");
    CHECK(l.front().created == t && l.front().modified == t && l.front().mode == pc::kModeNewFile);
    pc::Entry de;
    CHECK_OK(fc.stat("TEST-00000DIR", de));
    CHECK(de.is_dir && de.size == 11 && de.created == t && de.mode == pc::kModeNewDir);
    // the names and places it refuses
    CHECK_STATUS(fc.write_file("rootfile", {1}), pc::Status::BadName);
    CHECK_STATUS(fc.write_file("TEST-00000DIR/_pcsx2_index", {1}), pc::Status::BadName);
    CHECK_STATUS(fc.write_file("TEST-00000DIR/a:b", {1}), pc::Status::BadName);
    CHECK_STATUS(fc.write_file("TEST-00000DIR/trail.", {1}), pc::Status::BadName);
    CHECK_STATUS(fc.make_dir("_pcsx2_x"), pc::Status::BadName);
    // a file left in the root and the metadata are never listed
    write_text(folder / "stray", "z");
    CHECK_OK(fc.list("", l));
    CHECK(l.size() == 1 && l[0].name == "TEST-00000DIR");
    fs::remove(folder / "stray");

    // a hand-written index, block style with quoted keys and comments, then flow style: the order and times it gives
    CHECK_OK(fc.make_dir("HAND-00000DIR"));
    for (const char* n : {"a", "b", "c", "d"}) CHECK_OK(fc.write_file(std::string("HAND-00000DIR/") + n, {1, 2, 3}));
    write_text(folder / "HAND-00000DIR" / pc::FolderCard::kIndexFile,
               "# hand made\n$ROOT:\n  timeCreated: 951782400\n  timeModified: 920250123\n'c':\n  order: 1\n"
               "  timeCreated: 0\n  timeModified: 4102444799\n\"a\":\n  order: 3\nb:\n  order: 2  # second\n");
    CHECK_OK(fc.list("HAND-00000DIR", l));
    CHECK(l.size() == 4 && l[0].name == "d" && l[1].name == "c" && l[2].name == "b" && l[3].name == "a");
    pc::Time t0, t1;
    t0.year = 1970, t1.year = 2099, t1.month = 12, t1.day = 31, t1.hour = 23, t1.min = 59, t1.sec = 59;
    CHECK(l[1].created == t0 && l[1].modified == t1);
    CHECK_OK(fc.stat("HAND-00000DIR", de));
    CHECK(pc::FolderCard::seconds_of(de.created) == 951782400 && pc::FolderCard::seconds_of(de.modified) == 920250123);
    write_text(folder / "HAND-00000DIR" / pc::FolderCard::kIndexFile,
               "{$ROOT: {timeCreated: 0, timeModified: 0}, a: {order: 1, timeCreated: 5, timeModified: 6},\n"
               " 'b': {order: 4}, c: {order: 2}, d: {order: 3}}\n");
    CHECK_OK(fc.list("HAND-00000DIR", l));
    CHECK(l.size() == 4 && l[0].name == "a" && l[1].name == "c" && l[2].name == "d" && l[3].name == "b");
    CHECK(pc::FolderCard::seconds_of(l[0].modified) == 6);
    // a new file after them; the index rewritten keeps the others' lines
    CHECK_OK(fc.write_file("HAND-00000DIR/e", {4}));
    CHECK_OK(fc.list("HAND-00000DIR", l));
    CHECK(l.size() == 5 && l[4].name == "e" && l[0].name == "a" && pc::FolderCard::seconds_of(l[0].created) == 5);
    // an index it cannot read: listed in name order, not written
    write_text(folder / "HAND-00000DIR" / pc::FolderCard::kIndexFile, "{a: [1, 2\n");
    CHECK_OK(fc.list("HAND-00000DIR", l));
    CHECK(l.size() == 5 && l[0].name == "a");
    CHECK_STATUS(fc.write_file("HAND-00000DIR/f", {1}), pc::Status::Corrupt);
    CHECK_STATUS(fc.remove("HAND-00000DIR/a"), pc::Status::Corrupt);
    fs::remove(folder / "HAND-00000DIR" / pc::FolderCard::kIndexFile);
    for (const char* n : {"a", "b", "c", "d", "e"}) CHECK_OK(fc.remove(std::string("HAND-00000DIR/") + n));
    CHECK_OK(fc.remove("HAND-00000DIR"));
    CHECK(!fs::exists(folder / "HAND-00000DIR"));

    // opened again: the same listing; a full card refused without a change
    pc::FolderCard again;
    CHECK_OK(again.open(folder));
    std::vector<pc::Entry> l2;
    CHECK_OK(fc.list("TEST-00000DIR", l));
    CHECK_OK(again.list("TEST-00000DIR", l2));
    CHECK(l.size() == l2.size() && std::equal(l.begin(), l.end(), l2.begin(), [](const pc::Entry& a, const pc::Entry& b) {
              return a.name == b.name && a.size == b.size && a.created == b.created && a.modified == b.modified;
          }));
    const uint32_t fr = again.free_clusters();
    CHECK_STATUS(again.write_file("TEST-00000DIR/big", pattern(static_cast<std::size_t>(fr) * 1024 + 1, 5)), pc::Status::NoRoom);
    CHECK(!fs::exists(folder / "TEST-00000DIR" / "big"));
    // (the directory's 12th entry fits in its 6th cluster: no growth)
    CHECK_OK(again.write_file("TEST-00000DIR/big", pattern(static_cast<std::size_t>(fr) * 1024, 5)));
    CHECK(again.free_clusters() == 0);
    CHECK_STATUS(again.make_dir("FULL"), pc::Status::NoRoom);
    CHECK_OK(again.remove("TEST-00000DIR/big"));
    CHECK(again.free_clusters() == fr);

    // copied onto a card image and back onto a new folder card: the same files, the same free clusters
    pc::CardImage copy;
    CHECK_OK(copy.format());
    std::vector<pc::Entry> files;
    CHECK_OK(again.list("TEST-00000DIR", files));
    CHECK_OK(copy.make_dir("TEST-00000DIR"));
    int same = 0;
    for (const pc::Entry& f : files) {
        std::vector<uint8_t> x, y;
        CHECK_OK(again.read_file("TEST-00000DIR/" + f.name, x));
        CHECK_OK(copy.write_file("TEST-00000DIR/" + f.name, x));
        CHECK_OK(copy.read_file("TEST-00000DIR/" + f.name, y));
        same += x == y;
    }
    CHECK(same == static_cast<int>(files.size()));
    CHECK(copy.free_clusters() == again.free_clusters());
    const fs::path folder2 = tmp / "folder_e2";
    fs::remove_all(folder2, ec);
    pc::FolderCard back;
    CHECK_OK(back.format(folder2));
    CHECK_OK(back.make_dir("TEST-00000DIR"));
    std::vector<pc::Entry> files2;
    CHECK_OK(copy.list("TEST-00000DIR", files2));
    int same2 = 0;
    for (const pc::Entry& f : files2) {
        std::vector<uint8_t> x, y;
        CHECK_OK(copy.read_file("TEST-00000DIR/" + f.name, x));
        CHECK_OK(back.write_file("TEST-00000DIR/" + f.name, x));
        CHECK_OK(back.read_file("TEST-00000DIR/" + f.name, y));
        same2 += x == y;
    }
    std::vector<pc::Entry> files3;
    CHECK_OK(back.list("TEST-00000DIR", files3));
    CHECK(same2 == static_cast<int>(files2.size()) && files3.size() == files2.size());
    for (std::size_t i = 0; i < files3.size() && i < files2.size(); ++i) CHECK(files3[i].name == files2[i].name);
    CHECK(back.free_clusters() == copy.free_clusters());
    std::printf("  %zu files copied to an image: %d identical; back to a new folder card: %d identical, in the same order\n",
                files.size(), same, same2);
    std::printf("  free clusters: %u (folder card), %u (image), %u (the second folder card)\n", again.free_clusters(),
                copy.free_clusters(), back.free_clusters());
}

}  // namespace

int main(int argc, char** argv) {
    std::string card_path, listing_path;
    fs::path tmp;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string k = argv[i];
        if (k == "--card") card_path = argv[i + 1];
        else if (k == "--listing") listing_path = argv[i + 1];
        else if (k == "--tmp") tmp = argv[i + 1];
    }
    if (tmp.empty()) tmp = fs::temp_directory_path() / "ps2_card_test";
    fs::create_directories(tmp);

    std::printf("ECC vectors\n");
    ecc_vectors();
    if (!card_path.empty()) {
        pc::CardImage img;
        const pc::Status s = img.open(card_path);
        CHECK_OK(s);
        if (s == pc::Status::Ok) {
            if (!listing_path.empty()) part_a(img, listing_path);
            else std::printf("(a) skipped: no --listing\n");
            std::printf("(b) the spare bytes' code\n");
            const EccCount ec = count_ecc(img.bytes());
            print_ecc("the image", ec);
            std::printf("  outside the superblock's cluster: %u differ\n", ec.differ_outside_cluster0);
            CHECK(ec.differ_outside_cluster0 == 0 && ec.erased_data_not_ff == 0);
            part_c(img, tmp);
        }
    } else {
        std::printf("(a), (b), (c) skipped: no --card\n");
    }
    part_d(tmp);
    part_e(tmp);
    // the test's own files removed (the folder kept)
    std::error_code ec;
    for (const char* name : {"card_c.ps2", "card_c.ps2.bak", "card_d.ps2", "product_c", "product_d", "folder_e", "folder_e2"}) fs::remove_all(tmp / name, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
