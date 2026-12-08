// The save converter's command line (src/setup/save_cli.cpp), called in this process as the program calls it.
//
//   save_cli_test [--tmp <folder>] [--host <a COPY of the port's card folder>] [--image <a COPY of a card image>]
//
// Always (what ctest runs): synthetic saves on the three kinds of card (the port's card folder, a card image, a folder
// card the library formats), each listed, imported and exported again; the refusals (a damaged save, an existing .r1s,
// both regions on a card, a card without the game's directory, another region's disc, usage errors).
// With --host: every save of the folder imported and exported back into a copy: each save<N>.bin byte-identical, each
// save<N>.pc's items equal as a set. With --image: the same on a copy of the image (records identical; every page the
// export did not change keeps its bytes, every page it wrote carries its code; the other directories' clusters
// untouched), a save exported into another slot and imported back, and the game's directories copied onto a folder
// card the library formats, then the same round trip there.
// The output gives counts only: no names or bytes from the cards.
#include <setup/save_cli.h>

#include <formats/ps2_card/card_image.h>
#include <formats/ps2_card/ecc.h>
#include <formats/ps2_card/folder_card.h>
#include <formats/ps2_card/product_dir.h>
#include <formats/save_r1s.h>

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

namespace fs = std::filesystem;
namespace pc = ps2_card;
namespace r1s = rac1::save_r1s;
namespace cli = rac1::save_cli;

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

constexpr const char* kNtsc = "BASCUS-97199RATCHET";
constexpr const char* kPal = "BESCES-50916RATCHET";
constexpr const char* kOther = "BXOTHER-00000DATA";  // another product's directory (made up)
constexpr uint32_t kRecord = 528;

struct Run {
    int status = 0;
    std::string out, err;
    int lines() const { return static_cast<int>(std::count(out.begin(), out.end(), '\n')); }
    int count(const std::string& s) const {
        int n = 0;
        for (std::size_t i = out.find(s); i != std::string::npos; i = out.find(s, i + 1)) ++n;
        return n;
    }
};

Run cli_run(const std::vector<std::string>& args, const fs::path& disc = fs::path()) {
    std::ostringstream o, e;
    cli::Context ctx;
    if (!disc.empty()) ctx.disc_dir = [disc] { return disc; };
    Run r;
    r.status = cli::run(args, o, e, ctx);
    r.out = o.str();
    r.err = e.str();
    return r;
}

std::vector<uint8_t> read_host(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
void write_host(const fs::path& p, const std::vector<uint8_t>& b) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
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

r1s::Record record(uint32_t id, std::vector<uint8_t> bytes) {
    r1s::Record r;
    r.id = id;
    r.bytes = std::move(bytes);
    return r;
}
std::vector<uint8_t> word(uint32_t v) { return {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}; }

// A made-up save: the summary's records (level, bolts, challenge, play time, clock), a few others, 20 level blocks
r1s::Save synthetic(uint32_t seed, bool items, std::size_t extra_size = 37) {
    r1s::Save s;
    s.career.push_back(record(0, word(3 + seed % 10)));
    s.career.push_back(record(1, word(1000 * seed + 7)));
    s.career.push_back(record(2, word(seed % 2)));
    s.career.push_back(record(3, word(36000 + seed)));
    s.career.push_back(record(4, {0x00, 0x53, 0x26, 0x09, 0x00, 0x14, 0x03, 0x25}));  // 2025-03-14 09:26:53
    s.career.push_back(record(5, pattern(extra_size, seed)));
    s.career.back().pad = {0x11, 0x22, 0x33};
    for (int l = 0; l < r1s::kLevels; ++l) {
        s.planets[l].push_back(record(0x100 + l, pattern(12, seed + l)));
        s.planets[l].push_back(record(0x200, pattern(5, seed * 3 + l)));
    }
    if (items) {
        r1s::Item it;
        it.id = 1;
        it.bytes = pattern(8, seed);
        s.settings.push_back(it);
        it.id = 0x400;
        it.bytes = pattern(18, seed + 1);
        s.quick_rings.push_back(it);
    }
    return s;
}

std::vector<uint8_t> bin_of(const r1s::Save& s) {
    std::vector<uint8_t> b;
    CHECK(r1s::encode_bin(s, b));
    return b;
}
std::vector<uint8_t> pc_of(const r1s::Save& s) {
    std::vector<uint8_t> b;
    CHECK(r1s::encode_pc(s, b));
    return b;
}

// The items of a save<N>.pc as a set of (id, bytes)
std::multiset<std::pair<uint16_t, std::vector<uint8_t>>> item_set(const std::vector<uint8_t>& pc_bytes) {
    r1s::Save s;
    std::multiset<std::pair<uint16_t, std::vector<uint8_t>>> out;
    if (!r1s::decode_pc(pc_bytes, s, "pc")) return out;
    for (const r1s::Item& i : r1s::all_items(s)) out.insert({i.id, i.bytes});
    return out;
}

// The saves' files of a card's game directory into a card (made when missing)
void put_dir(pc::Card& card, const std::string& dir, const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files) {
    pc::Entry e;
    if (card.stat(dir, e) != pc::Status::Ok) CHECK(card.make_dir(dir) == pc::Status::Ok);
    for (const auto& [name, bytes] : files) CHECK(card.write_file(dir + "/" + name, bytes) == pc::Status::Ok);
}

std::vector<std::pair<std::string, std::vector<uint8_t>>> synthetic_dir(uint32_t seed) {
    return {{"icon.sys", pattern(964, seed)},
            {"save0.bin", bin_of(synthetic(seed, false))},
            {"save1.bin", bin_of(synthetic(seed + 1, true))},
            {"save1.pc", pc_of(synthetic(seed + 1, true))}};
}

// ---- Synthetic: the port's card folder ----

void part_host(const fs::path& tmp) {
    std::printf("(1) the port's card folder, synthetic\n");
    const fs::path host = tmp / "host", saves = tmp / "saves_host";
    pc::ProductDir pd;
    fs::create_directories(host);
    CHECK(pd.open(host) == pc::Status::Ok);
    put_dir(pd, kNtsc, synthetic_dir(10));
    std::vector<uint8_t> bad = bin_of(synthetic(12, false));
    bad[40] ^= 1;
    CHECK(pd.write_file(std::string(kNtsc) + "/save2.bin", bad) == pc::Status::Ok);

    Run r = cli_run({"--save-list", host.string()});
    CHECK(r.status == 0 && r.lines() == 3 && r.count("\"checksums\":\"good\"") == 2 && r.count("\"checksums\":\"bad\"") == 1);
    CHECK(r.count("\"clock\":\"2025-03-14 09:26:53\"") == 2 && r.count("\"bolts\":11007") == 1 && r.count("\"level\":3") == 1);
    std::printf("  list: %d lines, %d good, %d bad\n", r.lines(), r.count("\"checksums\":\"good\""), r.count("\"checksums\":\"bad\""));
    // the game directory itself as the card
    r = cli_run({"--save-list", (host / kNtsc).string()});
    CHECK(r.status == 0 && r.lines() == 3);

    // a damaged save imports nothing, also with --all
    r = cli_run({"--save-import", host.string(), "--slot", "2", "--saves-dir", saves.string()});
    CHECK(r.status == 1 && r.out.empty() && r.err.find("nothing imported") != std::string::npos);
    r = cli_run({"--save-import", host.string(), "--all", "--saves-dir", saves.string()});
    CHECK(r.status == 1 && r.out.empty() && !fs::exists(saves / "save0.r1s") && !fs::exists(saves / "save1.r1s"));
    CHECK(pd.remove(std::string(kNtsc) + "/save2.bin") == pc::Status::Ok);
    r = cli_run({"--save-import", host.string(), "--all", "--saves-dir", saves.string()});
    CHECK(r.status == 0 && r.lines() == 2 && fs::exists(saves / "save0.r1s") && fs::exists(saves / "save1.r1s"));
    // an existing .r1s is kept without --force
    const std::vector<uint8_t> before = read_host(saves / "save1.r1s");
    r = cli_run({"--save-import", host.string(), "--slot", "1", "--saves-dir", saves.string()});
    CHECK(r.status == 1 && r.out.empty() && read_host(saves / "save1.r1s") == before && !fs::exists(saves / "save1.r1s.bak"));
    r = cli_run({"--save-import", host.string(), "--slot", "1", "--saves-dir", saves.string(), "--force"});
    CHECK(r.status == 0 && r.lines() == 1 && fs::exists(saves / "save1.r1s.bak"));
    r1s::Save s;
    CHECK(r1s::read_file(saves / "save1.r1s", s));
    CHECK(s.serial == "SCUS-97199" && s.region == r1s::Region::NtscU && (s.summary.flags & r1s::Summary::kImported) != 0);
    CHECK(s.summary.level == 4 && s.summary.bolts == 11007 && r1s::all_items(s).size() == 2);
    // the saves' folder listed
    r = cli_run({"--save-list", saves.string()});
    CHECK(r.status == 0 && r.lines() == 2 && r.count("\"card\":\"saves\"") == 2 && r.count("\"items\":2") == 1);

    // exported back into a copy: the same bytes; a save without items removes the slot's older .pc
    const fs::path host2 = tmp / "host2";
    fs::copy(host, host2, fs::copy_options::recursive);
    r = cli_run({"--save-export", "1", "--card", host2.string(), "--saves-dir", saves.string()});
    CHECK(r.status == 0 && r.lines() == 1);
    CHECK(read_host(host2 / kNtsc / "save1.bin") == read_host(host / kNtsc / "save1.bin"));
    CHECK(item_set(read_host(host2 / kNtsc / "save1.pc")) == item_set(read_host(host / kNtsc / "save1.pc")));
    r = cli_run({"--save-export", (saves / "save0.r1s").string(), "--card", host2.string(), "--slot", "1"});
    CHECK(r.status == 0 && read_host(host2 / kNtsc / "save1.bin") == read_host(host / kNtsc / "save0.bin"));
    CHECK(!fs::exists(host2 / kNtsc / "save1.pc") && !fs::exists(host2 / kNtsc / "save1.bin.tmp"));

    // both regions: an import needs --region
    put_dir(pd, kPal, synthetic_dir(20));
    r = cli_run({"--save-import", host.string(), "--all", "--saves-dir", (tmp / "saves_two").string()});
    CHECK(r.status == 1 && r.out.empty() && !fs::exists(tmp / "saves_two"));
    r = cli_run({"--save-import", host.string(), "--all", "--region", "pal", "--saves-dir", (tmp / "saves_two").string()});
    CHECK(r.status == 0 && r.lines() == 2 && r.count("\"region\":\"pal\"") == 2);
    std::printf("  import, the refusals, export back: done\n");
}

// ---- Synthetic: a card image ----

void part_image(const fs::path& tmp) {
    std::printf("(2) a card image, synthetic\n");
    pc::CardImage img;
    CHECK(img.format() == pc::Status::Ok);
    put_dir(img, kNtsc, synthetic_dir(30));
    put_dir(img, kOther, {{"data", pattern(5000, 3)}});
    const fs::path card = tmp / "card.ps2", saves = tmp / "saves_image";
    CHECK(img.save(card) == pc::Status::Ok);
    Run r = cli_run({"--save-list", card.string()});
    CHECK(r.status == 0 && r.lines() == 2 && r.count("\"card\":\"image\"") == 2);
    r = cli_run({"--save-import", card.string(), "--all", "--saves-dir", saves.string()});
    CHECK(r.status == 0 && r.lines() == 2);
    // slot 1's save into slot 3: written, the old image kept as .bak, read back identical
    const std::vector<uint8_t> old = read_host(card);
    r = cli_run({"--save-export", (saves / "save1.r1s").string(), "--card", card.string(), "--slot", "3"});
    CHECK(r.status == 0 && r.lines() == 1 && fs::exists(card.string() + ".bak") && !fs::exists(card.string() + ".tmp"));
    CHECK(read_host(card.string() + ".bak") == old);
    pc::CardImage again;
    CHECK(again.open(card) == pc::Status::Ok);
    std::vector<uint8_t> b, o;
    CHECK(again.read_file(std::string(kNtsc) + "/save3.bin", b) == pc::Status::Ok);
    CHECK(again.read_file(std::string(kNtsc) + "/save1.bin", o) == pc::Status::Ok && b == o);
    CHECK(again.read_file(std::string(kOther) + "/data", b) == pc::Status::Ok && b == pattern(5000, 3));
    CHECK(again.read_file(std::string(kNtsc) + "/save3.pc", b) != pc::Status::Ok);
    // a card without the game's directory: refused, the image unchanged
    pc::CardImage blank;
    CHECK(blank.format() == pc::Status::Ok);
    const fs::path blank_path = tmp / "blank.ps2";
    CHECK(blank.save(blank_path) == pc::Status::Ok);
    r = cli_run({"--save-export", (saves / "save1.r1s").string(), "--card", blank_path.string()});
    CHECK(r.status == 1 && r.out.empty() && !fs::exists(blank_path.string() + ".bak") && read_host(blank_path) == blank.bytes());
    std::printf("  list, import, export into another slot, the refusal on a blank card: done\n");
}

// ---- Synthetic: a folder card ----

void part_folder(const fs::path& tmp) {
    std::printf("(3) a folder card, synthetic\n");
    const fs::path folder = tmp / "folder", saves = tmp / "saves_folder";
    pc::FolderCard fc;
    CHECK(fc.format(folder) == pc::Status::Ok);
    put_dir(fc, kPal, synthetic_dir(40));
    put_dir(fc, kOther, {{"data", pattern(3000, 4)}});
    Run r = cli_run({"--save-list", folder.string()});
    CHECK(r.status == 0 && r.lines() == 2 && r.count("\"card\":\"folder\"") == 2 && r.count("\"region\":\"pal\"") == 2);
    r = cli_run({"--save-import", folder.string(), "--all", "--saves-dir", saves.string()});
    CHECK(r.status == 0 && r.lines() == 2);
    r = cli_run({"--save-export", (saves / "save1.r1s").string(), "--card", folder.string(), "--slot", "4"});
    CHECK(r.status == 0 && r.lines() == 1);
    CHECK(read_host(folder / kPal / "save4.bin") == read_host(folder / kPal / "save1.bin"));
    CHECK(!fs::exists(folder / kPal / "save4.pc"));  // (only the port's card folder keeps .pc files)
    pc::FolderCard back;
    CHECK(back.open(folder) == pc::Status::Ok);
    std::vector<pc::Entry> l;
    CHECK(back.list(kPal, l) == pc::Status::Ok && l.size() == 5 && l.back().name == "save4.bin");
    std::printf("  list, import, export into another slot: done\n");
}

// ---- Synthetic: another region's disc, usage ----

void part_regions(const fs::path& tmp) {
    std::printf("(4) another region, usage\n");
    const fs::path saves = tmp / "saves_region";
    fs::create_directories(saves);
    CHECK(r1s::write_file(saves / "save0.r1s", [] {
        r1s::Save s = synthetic(50, false);
        s.serial = "SCUS-97199";
        s.region = r1s::Region::NtscU;
        r1s::summary_update(s);
        return s;
    }()));
    // a card with the PAL directory
    const fs::path host = tmp / "host_region";
    fs::create_directories(host);
    pc::ProductDir pd;
    CHECK(pd.open(host) == pc::Status::Ok);
    put_dir(pd, kPal, synthetic_dir(60));
    const std::vector<uint8_t> pal0 = read_host(host / kPal / "save0.bin");
    Run r = cli_run({"--save-export", "0", "--card", host.string(), "--region", "pal", "--saves-dir", saves.string()});
    CHECK(r.status == 1 && r.out.empty() && r.err.find("--disc") != std::string::npos);
    // a disc folder as the setup extracts it: SYSTEM.CNF, toc.bin (+0x10 the default save's sector, +0x14 its count),
    // layout.txt naming the file at that sector
    auto make_disc = [&](const fs::path& d, const char* cnf, const r1s::Save& def) {
        write_host(d / "files" / "SYSTEM.CNF", std::vector<uint8_t>(cnf, cnf + std::strlen(cnf)));
        std::vector<uint8_t> toc(0x18, 0);
        const std::vector<uint8_t> bin = bin_of(def);
        std::vector<uint8_t> file(0x20, 0);
        file[0x10] = 0x20;
        file.insert(file.end(), bin.begin(), bin.end());
        const uint32_t count = static_cast<uint32_t>((file.size() + 2047) / 2048);
        toc[0x10] = 7;
        toc[0x14] = static_cast<uint8_t>(count);
        write_host(d / "toc.bin", toc);
        write_host(d / "toc" / "row_0010.bin", file);
        const std::string layout = "rac1-native disc layout 1\n# comment\n3800 " + std::to_string(file.size()) +
                                   " 0 0000000000000000000000000000000000000000 toc/row_0010.bin\n";
        write_host(d / "layout.txt", std::vector<uint8_t>(layout.begin(), layout.end()));
    };
    const fs::path pal_disc = tmp / "disc_pal", ntsc_disc = tmp / "disc_ntsc", other_disc = tmp / "disc_other";
    make_disc(pal_disc, "BOOT2 = cdrom0:\\SCES_509.16;1\nVER = 1.00\n", synthetic(70, false));
    make_disc(ntsc_disc, "BOOT2 = cdrom0:\\SCUS_971.99;1\n", synthetic(70, false));
    make_disc(other_disc, "BOOT2 = cdrom0:\\SCES_509.16;1\n", synthetic(70, false, 41));  // another record size
    r = cli_run({"--save-export", "0", "--card", host.string(), "--region", "pal", "--saves-dir", saves.string(), "--disc",
                 ntsc_disc.string()});
    CHECK(r.status == 1 && r.out.empty());
    r = cli_run({"--save-export", "0", "--card", host.string(), "--region", "pal", "--saves-dir", saves.string(), "--disc",
                 other_disc.string()});
    CHECK(r.status == 1 && r.out.empty() && read_host(host / kPal / "save0.bin") == pal0);
    r = cli_run({"--save-export", "0", "--card", host.string(), "--region", "pal", "--saves-dir", saves.string()}, pal_disc);
    CHECK(r.status == 0 && r.count("\"region\":\"pal\"") == 1);
    CHECK(read_host(host / kPal / "save0.bin") == bin_of(synthetic(50, false)));
    // usage
    CHECK(cli_run({}).status == 2);
    CHECK(cli_run({"--save-list"}).status == 2);
    CHECK(cli_run({"--save-import", host.string()}).status == 2);
    CHECK(cli_run({"--save-import", host.string(), "--slot", "5"}).status == 2);
    CHECK(cli_run({"--save-list", host.string(), "--bogus"}).status == 2);
    CHECK(cli_run({"--save-export", "0"}).status == 2);
    r = cli_run({"--save-list", (tmp / "no_such").string()});
    CHECK(r.status == 1 && r.out.empty() && std::count(r.err.begin(), r.err.end(), '\n') == 1);
    r = cli_run({"--save-list", "--help"});
    CHECK(r.status == 0 && r.out.find("--save-export") != std::string::npos);
    std::printf("  another region with and without its disc, usage errors: done\n");
}

// ---- On copies of the player's cards ----

// Every save of `card`'s game directories imported (per region) and exported back into `target` (a copy of `card`); the
// saves' files of `orig_card` compared with the target's. Counts into `same`, `total`.
void round_trip(const fs::path& card, const fs::path& target, const fs::path& saves_root, pc::Card& orig,
                pc::Card& (*reopen)(const fs::path&), int& same, int& total, int& pc_same, int& pc_total) {
    for (const char* dir : {kNtsc, kPal}) {
        pc::Entry e;
        if (orig.stat(dir, e) != pc::Status::Ok) continue;
        const std::string region = dir == std::string(kNtsc) ? "ntsc-u" : "pal";
        const fs::path saves = saves_root / region;
        Run r = cli_run({"--save-import", card.string(), "--all", "--region", region, "--saves-dir", saves.string()});
        CHECK(r.status == 0);
        for (int slot = 0; slot < 5; ++slot) {
            if (!fs::exists(saves / ("save" + std::to_string(slot) + ".r1s"))) continue;
            r = cli_run({"--save-export", std::to_string(slot), "--card", target.string(), "--saves-dir", saves.string()});
            CHECK(r.status == 0);
        }
        pc::Card& out = reopen(target);
        for (int slot = 0; slot < 5; ++slot) {
            const std::string base = std::string(dir) + "/save" + std::to_string(slot);
            std::vector<uint8_t> a, b;
            if (orig.read_file(base + ".bin", a) != pc::Status::Ok) continue;
            ++total;
            same += out.read_file(base + ".bin", b) == pc::Status::Ok && a == b;
            if (orig.read_file(base + ".pc", a) == pc::Status::Ok) {
                ++pc_total;
                pc_same += out.read_file(base + ".pc", b) == pc::Status::Ok && item_set(a) == item_set(b) && !item_set(a).empty();
            }
        }
    }
}

pc::ProductDir g_pd;
pc::CardImage g_img;
pc::FolderCard g_fc;
pc::Card& reopen_host(const fs::path& p) {
    g_pd.open(p);
    return g_pd;
}
pc::Card& reopen_image(const fs::path& p) {
    g_img.open(p);
    return g_img;
}
pc::Card& reopen_folder(const fs::path& p) {
    g_fc.open(p);
    return g_fc;
}

void part_real_host(const fs::path& given, const fs::path& tmp) {
    std::printf("(5) a copy of the port's card folder\n");
    const fs::path card = tmp / "real_host", target = tmp / "real_host_out";
    fs::copy(given, card, fs::copy_options::recursive);
    fs::copy(given, target, fs::copy_options::recursive);
    pc::ProductDir orig;
    CHECK(orig.open(card) == pc::Status::Ok);
    Run r = cli_run({"--save-list", card.string()});
    CHECK(r.status == 0 && r.count("\"checksums\":\"bad\"") == 0);
    std::printf("  list: %d saves, %d with good checksums\n", r.lines(), r.count("\"checksums\":\"good\""));
    int same = 0, total = 0, pc_same = 0, pc_total = 0;
    round_trip(card, target, tmp / "real_host_saves", orig, reopen_host, same, total, pc_same, pc_total);
    std::printf("  %d saves through .r1s and back: %d save<N>.bin byte-identical; %d save<N>.pc: %d with equal items\n", total,
                same, pc_total, pc_same);
    CHECK(total == r.lines() && same == total && pc_same == pc_total);
}

void part_real_image(const fs::path& given, const fs::path& tmp) {
    std::printf("(6) a copy of a card image\n");
    const fs::path card = tmp / "real.ps2", target = tmp / "real_out.ps2";
    fs::copy_file(given, card, fs::copy_options::overwrite_existing);
    fs::copy_file(given, target, fs::copy_options::overwrite_existing);
    pc::CardImage orig;
    CHECK(orig.open(card) == pc::Status::Ok);
    Run r = cli_run({"--save-list", card.string()});
    CHECK(r.status == 0 && r.count("\"checksums\":\"bad\"") == 0);
    std::printf("  list: %d saves, %d with good checksums\n", r.lines(), r.count("\"checksums\":\"good\""));
    int same = 0, total = 0, pc_same = 0, pc_total = 0;
    round_trip(card, target, tmp / "real_image_saves", orig, reopen_image, same, total, pc_same, pc_total);
    std::printf("  %d saves through .r1s and back: %d save<N>.bin byte-identical\n", total, same);
    CHECK(total == r.lines() && same == total && total > 0);

    // the pages: the export's own against the original
    pc::CardImage out;
    CHECK(out.open(target) == pc::Status::Ok);
    const std::vector<uint8_t>& a = orig.bytes();
    const std::vector<uint8_t>& b = out.bytes();
    CHECK(a.size() == b.size());
    // the pages a save's export may change: the game directories' and their files', the root's (the directories'
    // entries) and the system area's below the allocatable clusters (the FAT), the superblock's cluster excepted
    std::set<uint32_t> game_pages;
    {
        std::vector<uint32_t> cl;
        orig.clusters_of("", cl);
        for (uint32_t c = 1; c < orig.geometry().alloc_first; ++c) cl.push_back(c);
        for (uint32_t c : cl) game_pages.insert(c * 2), game_pages.insert(c * 2 + 1);
    }
    for (const char* dir : {kNtsc, kPal}) {
        std::vector<pc::Entry> files;
        if (orig.list(dir, files) != pc::Status::Ok) continue;
        std::vector<uint32_t> cl;
        orig.clusters_of(dir, cl);
        for (const pc::Entry& f : files) {
            std::vector<uint32_t> fcl;
            orig.clusters_of(std::string(dir) + "/" + f.name, fcl);
            cl.insert(cl.end(), fcl.begin(), fcl.end());
        }
        for (uint32_t c : cl) game_pages.insert(c * 2), game_pages.insert(c * 2 + 1);
    }
    uint32_t changed = 0, changed_outside = 0, changed_uncoded = 0;
    const uint32_t pages = static_cast<uint32_t>(std::min(a.size(), b.size()) / kRecord);
    for (uint32_t p = 0; p < pages; ++p) {
        if (std::memcmp(a.data() + p * kRecord, b.data() + p * kRecord, kRecord) == 0) continue;
        ++changed;
        changed_outside += game_pages.count(p) == 0;
        changed_uncoded += !pc::ecc_page_matches(b.data() + p * kRecord, b.data() + p * kRecord + 512);
    }
    std::printf("  %u pages changed: %u outside the game directories' and their files' clusters, %u without their code\n",
                changed, changed_outside, changed_uncoded);
    CHECK(changed_outside == 0 && changed_uncoded == 0);
    // the other directories, entry and clusters
    std::vector<pc::Entry> root;
    CHECK(orig.list("", root) == pc::Status::Ok);
    uint32_t dirs = 0, dirs_same = 0, clusters = 0, clusters_same = 0;
    for (const pc::Entry& d : root) {
        if (d.name == kNtsc || d.name == kPal) continue;
        ++dirs;
        pc::Entry e2;
        dirs_same += out.stat(d.name, e2) == pc::Status::Ok && e2.size == d.size && e2.modified == d.modified;
        std::vector<uint32_t> cl;
        orig.clusters_of(d.name, cl);
        std::vector<pc::Entry> files;
        if (d.is_dir) orig.list(d.name, files);
        for (const pc::Entry& f : files) {
            std::vector<uint32_t> fcl;
            orig.clusters_of(d.name + "/" + f.name, fcl);
            cl.insert(cl.end(), fcl.begin(), fcl.end());
        }
        for (uint32_t c : cl) {
            ++clusters;
            clusters_same += std::memcmp(a.data() + c * 2 * kRecord, b.data() + c * 2 * kRecord, 2 * kRecord) == 0;
        }
    }
    std::printf("  %u other directories: %u with the same entry, %u of %u clusters identical\n", dirs, dirs_same, clusters_same,
                clusters);
    CHECK(dirs_same == dirs && clusters_same == clusters);

    // a save into another slot of its directory, imported back: the same records
    const fs::path saves = tmp / "real_image_saves" / "ntsc-u";
    if (fs::exists(saves / "save0.r1s")) {
        r = cli_run({"--save-export", (saves / "save0.r1s").string(), "--card", target.string(), "--slot", "3"});
        CHECK(r.status == 0);
        r = cli_run({"--save-import", target.string(), "--slot", "3", "--region", "ntsc-u", "--saves-dir",
                     (tmp / "real_image_back").string()});
        CHECK(r.status == 0);
        r1s::Save x, y;
        CHECK(r1s::read_file(saves / "save0.r1s", x) && r1s::read_file(tmp / "real_image_back" / "save3.r1s", y));
        CHECK(bin_of(x) == bin_of(y));
        std::printf("  a save exported into another slot and imported back: records %s\n", bin_of(x) == bin_of(y) ? "identical" : "differ");
    }

    // the game's directories copied onto a folder card the library formats, and the same round trip there
    const fs::path folder = tmp / "real_folder", folder_out = tmp / "real_folder_out";
    pc::FolderCard fc;
    CHECK(fc.format(folder) == pc::Status::Ok);
    uint32_t copied = 0;
    for (const char* dir : {kNtsc, kPal}) {
        std::vector<pc::Entry> files;
        if (orig.list(dir, files) != pc::Status::Ok) continue;
        CHECK(fc.make_dir(dir) == pc::Status::Ok);
        for (const pc::Entry& f : files) {
            std::vector<uint8_t> x;
            CHECK(orig.read_file(std::string(dir) + "/" + f.name, x) == pc::Status::Ok);
            CHECK(fc.write_file(std::string(dir) + "/" + f.name, x) == pc::Status::Ok);
            ++copied;
        }
    }
    fs::copy(folder, folder_out, fs::copy_options::recursive);
    same = total = pc_same = pc_total = 0;
    round_trip(folder, folder_out, tmp / "real_folder_saves", orig, reopen_folder, same, total, pc_same, pc_total);
    std::printf("  folder card: %u files copied from the image; %d saves through .r1s and back: %d byte-identical\n", copied,
                total, same);
    CHECK(total > 0 && same == total);
    // the folder card copied back onto a blank image: the same files
    pc::CardImage blank;
    CHECK(blank.format() == pc::Status::Ok);
    pc::FolderCard fo;
    CHECK(fo.open(folder_out) == pc::Status::Ok);
    uint32_t back = 0, back_same = 0;
    for (const char* dir : {kNtsc, kPal}) {
        std::vector<pc::Entry> files;
        if (fo.list(dir, files) != pc::Status::Ok) continue;
        CHECK(blank.make_dir(dir) == pc::Status::Ok);
        for (const pc::Entry& f : files) {
            std::vector<uint8_t> x, y;
            fo.read_file(std::string(dir) + "/" + f.name, x);
            CHECK(blank.write_file(std::string(dir) + "/" + f.name, x) == pc::Status::Ok);
            blank.read_file(std::string(dir) + "/" + f.name, y);
            ++back;
            back_same += x == y;
        }
    }
    std::printf("  folder card copied onto a blank image: %u files, %u identical; free clusters %u (folder) %u (image)\n",
                back, back_same, fo.free_clusters(), blank.free_clusters());
    CHECK(back == copied && back_same == back && fo.free_clusters() == blank.free_clusters());
}

}  // namespace

int main(int argc, char** argv) {
    fs::path tmp, host, image;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string k = argv[i];
        if (k == "--tmp") tmp = argv[i + 1];
        else if (k == "--host") host = argv[i + 1];
        else if (k == "--image") image = argv[i + 1];
    }
    // (the test's own folder inside the one given: only that is removed)
    tmp = (tmp.empty() ? fs::temp_directory_path() : tmp) / "save_cli_test";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp);
    part_host(tmp);
    part_image(tmp);
    part_folder(tmp);
    part_regions(tmp);
    if (!host.empty()) part_real_host(host, tmp);
    else std::printf("(5) skipped: no --host\n");
    if (!image.empty()) part_real_image(image, tmp);
    else std::printf("(6) skipped: no --image\n");
    fs::remove_all(tmp, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
