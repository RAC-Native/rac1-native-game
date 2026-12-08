#include "save_cli.h"

#include <formats/ps2_card/card.h>
#include <formats/ps2_card/card_image.h>
#include <formats/ps2_card/folder_card.h>
#include <formats/ps2_card/product_dir.h>
#include <formats/save_r1s.h>
#include <platform/platform.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <ostream>
#include <sstream>
#include <system_error>

namespace rac1::save_cli {

namespace {

namespace fs = std::filesystem;
namespace r1s = rac1::save_r1s;
namespace pc = ps2_card;
using level_cache::Region;

constexpr int kSlots = 5;  // the game's save slots, save0.bin .. save4.bin

// The game's directories on a card, one per disc region (the directory name the game makes from its disc's serial)
struct GameDir {
    const char* dir;
    const char* serial;
    Region region;
    const char* region_name;
};
constexpr GameDir kGameDirs[] = {
    {"BASCUS-97199RATCHET", "SCUS-97199", Region::NtscU, "ntsc-u"},
    {"BESCES-50916RATCHET", "SCES-50916", Region::Pal, "pal"},
};

const GameDir* game_dir_of(Region r) {
    for (const GameDir& g : kGameDirs)
        if (g.region == r) return &g;
    return nullptr;
}
const GameDir* game_dir_named(const std::string& name) {
    for (const GameDir& g : kGameDirs)
        if (name == g.dir) return &g;
    return nullptr;
}
const GameDir* game_dir_of_serial(const std::string& serial) {
    for (const GameDir& g : kGameDirs)
        if (serial == g.serial) return &g;
    return nullptr;
}
bool region_named(const std::string& s, Region& out) {
    for (const GameDir& g : kGameDirs) {
        if (s == g.region_name) {
            out = g.region;
            return true;
        }
    }
    return false;
}

// A usage or run failure: one plain line on stderr
struct Failure {
    int status;
    std::string why;
};

// ---- JSON ----

std::string json_str(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            o += '\\';
            o += static_cast<char>(c);
        } else if (c < 0x20) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            o += b;
        } else {
            o += static_cast<char>(c);
        }
    }
    return o + "\"";
}

class Json {
public:
    Json& str(const char* k, const std::string& v) { return raw(k, json_str(v)); }
    Json& num(const char* k, long long v) { return raw(k, std::to_string(v)); }
    Json& boolean(const char* k, bool v) { return raw(k, v ? "true" : "false"); }
    Json& null(const char* k) { return raw(k, "null"); }
    Json& raw(const char* k, const std::string& v) {
        s_ += (s_.empty() ? "{" : ",") + json_str(k) + ":" + v;
        return *this;
    }
    std::string line() const { return (s_.empty() ? "{" : s_) + "}\n"; }

private:
    std::string s_;
};

// The clock as the game keeps it (8 BCD bytes: status, second, minute, hour, zero, day, month, year since 2000) as
// "YYYY-MM-DD hh:mm:ss"; "" when a byte is not BCD
std::string clock_text(const std::array<uint8_t, 8>& c) {
    auto bcd = [](uint8_t b, int& v) {
        if ((b & 0xf) > 9 || (b >> 4) > 9) return false;
        v = (b >> 4) * 10 + (b & 0xf);
        return true;
    };
    int sec, min, hour, day, month, year;
    if (!bcd(c[1], sec) || !bcd(c[2], min) || !bcd(c[3], hour) || !bcd(c[5], day) || !bcd(c[6], month) ||
        !bcd(c[7], year))
        return std::string();
    char b[32];
    std::snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d:%02d", 2000 + year, month, day, hour, min, sec);
    return b;
}

void summary_fields(Json& j, const r1s::Summary& s) {
    j.num("level", s.level).num("bolts", s.bolts).num("play_time", s.play_time).num("challenge", s.challenge);
    const std::string c = clock_text(s.clock);
    if (c.empty()) j.null("clock");
    else j.str("clock", c);
}
void summary_nulls(Json& j) { j.null("level").null("bolts").null("play_time").null("challenge").null("clock"); }

// ---- Arguments ----

bool slot_of(const std::string& s, int& out) {
    if (s.size() != 1 || s[0] < '0' || s[0] >= '0' + kSlots) return false;
    out = s[0] - '0';
    return true;
}

// "save<N>.<ext>" -> N (0..4), else -1
int slot_in_name(const std::string& name, const std::string& ext) {
    const std::string tail = "." + ext;
    if (name.size() != 5 + tail.size() || name.compare(0, 4, "save") != 0 || name.compare(5, tail.size(), tail) != 0)
        return -1;
    int n;
    return slot_of(name.substr(4, 1), n) ? n : -1;
}

std::string file_text(const fs::path& p) {
    try {
        return p.string();
    } catch (const std::exception&) {
        return "(a path with no narrow form)";
    }
}

// ---- Cards ----

enum class Kind { Image, Folder, Host, Saves };
const char* kind_name(Kind k) {
    switch (k) {
        case Kind::Image: return "image";
        case Kind::Folder: return "folder";
        case Kind::Host: return "host";
        case Kind::Saves: return "saves";
    }
    return "?";
}

struct OpenCard {
    Kind kind = Kind::Host;
    fs::path path;            // what was given
    fs::path root;            // the card's file or folder
    std::string only_dir;     // the game directory given itself (a product directory's own folder): only that one
    pc::CardImage image;
    pc::FolderCard folder;
    pc::ProductDir host;
    pc::Card* card = nullptr;
};

bool has_r1s(const fs::path& dir) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() == ".r1s") return true;
    }
    return false;
}

void open_card(const fs::path& path, OpenCard& c) {
    std::error_code ec;
    c.path = path;
    c.root = path;
    if (!fs::exists(path, ec)) throw Failure{1, file_text(path) + ": no such file or folder"};
    if (fs::is_regular_file(path, ec)) {
        if (path.extension() == ".r1s") {
            c.kind = Kind::Saves;
            return;
        }
        const pc::Status s = c.image.open(path);
        if (s != pc::Status::Ok) throw Failure{1, file_text(path) + ": not a memory card image (" + pc::status_name(s) + ")"};
        c.kind = Kind::Image;
        c.card = &c.image;
        return;
    }
    if (!fs::is_directory(path, ec)) throw Failure{1, file_text(path) + ": neither a file nor a folder"};
    if (pc::FolderCard::looks_like(path)) {
        const pc::Status s = c.folder.open(path);
        if (s != pc::Status::Ok)
            throw Failure{1, file_text(path) + ": not a usable folder memory card (" + pc::status_name(s) + ")"};
        c.kind = Kind::Folder;
        c.card = &c.folder;
        return;
    }
    if (has_r1s(path)) {
        c.kind = Kind::Saves;
        return;
    }
    // the game's own directory given: its parent is the card
    fs::path name = path.filename();
    if (name.empty()) name = path.parent_path().filename();
    if (const GameDir* g = game_dir_named(file_text(name))) {
        c.only_dir = g->dir;
        c.root = fs::absolute(path, ec).lexically_normal();
        if (c.root.filename().empty()) c.root = c.root.parent_path();
        c.root = c.root.parent_path();
    }
    c.host.open(c.root);
    c.kind = Kind::Host;
    c.card = &c.host;
}

// One save found on a card
struct Found {
    const GameDir* game = nullptr;
    int slot = 0;
    std::vector<uint8_t> bin, pc;
    bool has_pc = false;
};

// The game's directories present on the card (all, or the one asked for)
std::vector<const GameDir*> game_dirs_on(const OpenCard& c) {
    std::vector<const GameDir*> out;
    for (const GameDir& g : kGameDirs) {
        if (!c.only_dir.empty() && c.only_dir != g.dir) continue;
        pc::Entry e;
        if (c.card->stat(g.dir, e) == pc::Status::Ok && e.is_dir) out.push_back(&g);
    }
    return out;
}

std::vector<Found> saves_on(const OpenCard& c, const GameDir* g) {
    std::vector<Found> out;
    std::vector<pc::Entry> files;
    const pc::Status s = c.card->list(g->dir, files);
    if (s != pc::Status::Ok) throw Failure{1, std::string(g->dir) + ": cannot be listed (" + pc::status_name(s) + ")"};
    std::map<int, bool> pcs;
    for (const pc::Entry& e : files)
        if (!e.is_dir && slot_in_name(e.name, "pc") >= 0) pcs[slot_in_name(e.name, "pc")] = true;
    for (int slot = 0; slot < kSlots; ++slot) {
        bool there = false;
        for (const pc::Entry& e : files) there = there || (!e.is_dir && slot_in_name(e.name, "bin") == slot);
        if (!there) continue;
        Found f;
        f.game = g;
        f.slot = slot;
        const std::string base = std::string(g->dir) + "/save" + std::to_string(slot);
        pc::Status r = c.card->read_file(base + ".bin", f.bin);
        if (r != pc::Status::Ok) throw Failure{1, base + ".bin: cannot be read (" + pc::status_name(r) + ")"};
        if (pcs.count(slot) != 0) {
            r = c.card->read_file(base + ".pc", f.pc);
            if (r != pc::Status::Ok) throw Failure{1, base + ".pc: cannot be read (" + pc::status_name(r) + ")"};
            f.has_pc = true;
        }
        out.push_back(std::move(f));
    }
    return out;
}

// A save found on a card as a `.r1s` save; false (and `why`) when its blocks or its .pc are refused
bool save_of(const Found& f, r1s::Save& save, std::string& why) {
    save = r1s::Save();
    const std::string name = std::string(f.game->dir) + "/save" + std::to_string(f.slot);
    r1s::Result r = r1s::decode_bin(f.bin, save, name + ".bin");
    if (r && f.has_pc) r = r1s::decode_pc(f.pc, save, name + ".pc");
    if (!r) {
        why = r.why;
        return false;
    }
    save.serial = f.game->serial;
    save.region = f.game->region;
    r1s::summary_update(save);
    save.summary.flags |= r1s::Summary::kImported;
    return true;
}

std::size_t item_count(const r1s::Save& s) { return r1s::all_items(s).size(); }

// ---- The disc's default save (what the game copies into a new card directory, and its save lists) ----

struct DiscSave {
    const GameDir* game = nullptr;
    std::vector<uint8_t> file;  // save_game.bin: +0 icon.sys's offset, +8 / +0xc static.ico's offset and size,
                                // +0x10 the default save's offset
    r1s::Save save;             // the default save's records
};

bool read_whole(const fs::path& p, std::vector<uint8_t>& out) {
    out.clear();
    std::FILE* f = rac1::platform::open_file(p, "rb");
    if (f == nullptr) return false;
    uint8_t buf[65536];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    return ok;
}

uint32_t rd32(const std::vector<uint8_t>& b, std::size_t at) {
    return at + 4 > b.size() ? 0
                             : static_cast<uint32_t>(b[at]) | (static_cast<uint32_t>(b[at + 1]) << 8) |
                                   (static_cast<uint32_t>(b[at + 2]) << 16) | (static_cast<uint32_t>(b[at + 3]) << 24);
}

// The disc folder the setup extracted (files/SYSTEM.CNF, toc.bin, layout.txt and the files it names): the disc's
// serial, then save_game.bin as the game reads it (the table of contents' +0x10 sector, +0x14 sector count), found in
// the layout by its first byte
DiscSave read_disc(const fs::path& dir) {
    DiscSave d;
    std::vector<uint8_t> cnf, toc, layout;
    if (!read_whole(dir / "files" / "SYSTEM.CNF", cnf) || !read_whole(dir / "toc.bin", toc) ||
        !read_whole(dir / "layout.txt", layout))
        throw Failure{1, file_text(dir) + ": not the setup's disc folder (files/SYSTEM.CNF, toc.bin, layout.txt)"};
    // "BOOT2 = cdrom0:\SCUS_971.99;1" -> "SCUS-97199"
    const std::string c(cnf.begin(), cnf.end());
    const std::size_t at = c.find("cdrom0:\\");
    std::string serial;
    if (at != std::string::npos && at + 8 + 11 <= c.size()) {
        const std::string b = c.substr(at + 8, 11);  // "SCUS_971.99"
        if (b[4] == '_' && b[8] == '.') serial = b.substr(0, 4) + "-" + b.substr(5, 3) + b.substr(9, 2);
    }
    d.game = game_dir_of_serial(serial);
    if (d.game == nullptr) throw Failure{1, file_text(dir) + ": a disc this converter does not know (" + serial + ")"};
    const uint64_t first = static_cast<uint64_t>(rd32(toc, 0x10)) * 2048, size = static_cast<uint64_t>(rd32(toc, 0x14)) * 2048;
    if (size == 0 || size > (1u << 22)) throw Failure{1, file_text(dir / "toc.bin") + ": no default save in it"};
    std::istringstream lines(std::string(layout.begin(), layout.end()));
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream f(line);
        std::string hex, sha, rel;
        uint64_t n = 0, off = 0;
        if (!(f >> hex >> n >> off >> sha >> rel)) continue;
        char* end = nullptr;
        if (std::strtoull(hex.c_str(), &end, 16) != first || end == nullptr || *end != 0) continue;
        std::vector<uint8_t> whole;
        if (!read_whole(dir / rel, whole)) throw Failure{1, file_text(dir / rel) + ": cannot be read"};
        d.file.assign(size, 0);  // (bytes no file holds are zero)
        for (uint64_t i = 0; i < size && off + i < whole.size(); ++i) d.file[i] = whole[off + i];
        break;
    }
    if (d.file.empty()) throw Failure{1, file_text(dir / "layout.txt") + ": no file holds the default save's sectors"};
    const uint32_t save_at = rd32(d.file, 0x10);
    if (save_at >= d.file.size()) throw Failure{1, file_text(dir) + ": the default save's offset is past its file"};
    const r1s::Result r = r1s::decode_bin(std::span<const uint8_t>(d.file).subspan(save_at), d.save, "the disc's default save", false);
    if (!r) throw Failure{1, r.why};
    return d;
}

// Whether two saves have the same record lists (ids and sizes, in order; the game block's and every level block's)
bool same_lists(const r1s::Save& a, const r1s::Save& b) {
    auto same = [](const std::vector<r1s::Record>& x, const std::vector<r1s::Record>& y) {
        if (x.size() != y.size()) return false;
        for (std::size_t i = 0; i < x.size(); ++i)
            if (x[i].id != y[i].id || x[i].bytes.size() != y[i].bytes.size()) return false;
        return true;
    };
    if (!same(a.career, b.career)) return false;
    for (int l = 0; l < r1s::kLevels; ++l)
        if (!same(a.planets[l], b.planets[l])) return false;
    return true;
}

// ---- The commands ----

struct Args {
    std::string command, card, source, saves_dir, disc, card_out;
    int slot = -1;
    bool all = false, force = false, help = false;
    Region region = Region::Unknown;
};

Args parse(const std::vector<std::string>& a) {
    Args o;
    auto value = [&](std::size_t& i) -> const std::string& {
        if (i + 1 >= a.size()) throw Failure{2, a[i] + " needs a value"};
        return a[++i];
    };
    for (std::size_t i = 0; i < a.size(); ++i) {
        const std::string& k = a[i];
        if (is_command(k)) {
            if (!o.command.empty()) throw Failure{2, "one command at a time (" + o.command + ", " + k + ")"};
            o.command = k;
            if (k != "--save-import" && k != "--save-list" && k != "--save-export") continue;
            const std::string& v = value(i);
            if (k == "--save-export") o.source = v;
            else o.card = v;
        } else if (k == "--card") {
            o.card_out = value(i);
        } else if (k == "--slot") {
            if (!slot_of(value(i), o.slot)) throw Failure{2, "--slot takes 0 to 4"};
        } else if (k == "--all") {
            o.all = true;
        } else if (k == "--force") {
            o.force = true;
        } else if (k == "--saves-dir") {
            o.saves_dir = value(i);
        } else if (k == "--disc") {
            o.disc = value(i);
        } else if (k == "--region") {
            if (!region_named(value(i), o.region)) throw Failure{2, "--region takes ntsc-u or pal"};
        } else if (k == "--help" || k == "-h") {
            o.help = true;
        } else {
            throw Failure{2, "unknown option: " + k};
        }
    }
    return o;
}

fs::path saves_dir_of(const Args& a) { return a.saves_dir.empty() ? default_saves_dir() : fs::path(a.saves_dir); }

void list_r1s_file(const fs::path& p, std::ostream& out) {
    r1s::Save s;
    const r1s::Result r = r1s::read_file(p, s);
    Json j;
    j.str("card", "saves").str("file", file_text(p));
    const int slot = slot_in_name(file_text(p.filename()), "r1s");
    if (slot >= 0) j.num("slot", slot);
    else j.null("slot");
    if (!r) {
        j.null("dir").null("region").null("serial").str("checksums", "bad").str("why", r.why);
        summary_nulls(j);
        out << j.line();
        return;
    }
    const GameDir* g = game_dir_of(s.region);
    if (g != nullptr) j.str("dir", g->dir).str("region", g->region_name);
    else j.null("dir").null("region");
    j.str("serial", s.serial).str("checksums", "good");
    summary_fields(j, s.summary);
    j.num("items", static_cast<long long>(item_count(s)))
        .boolean("imported", (s.summary.flags & r1s::Summary::kImported) != 0)
        .boolean("level_mod", (s.summary.flags & r1s::Summary::kLevelMod) != 0);
    out << j.line();
}

int cmd_list(const Args& a, std::ostream& out) {
    if (a.card.empty()) throw Failure{2, "--save-list needs a card"};
    OpenCard c;
    open_card(a.card, c);
    if (c.kind == Kind::Saves) {
        std::error_code ec;
        if (fs::is_regular_file(c.path, ec)) {
            list_r1s_file(c.path, out);
            return 0;
        }
        std::vector<fs::path> files;
        for (fs::directory_iterator it(c.path, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".r1s") files.push_back(it->path());
        std::sort(files.begin(), files.end());
        for (const fs::path& p : files) list_r1s_file(p, out);
        return 0;
    }
    for (const GameDir* g : game_dirs_on(c)) {
        for (const Found& f : saves_on(c, g)) {
            r1s::Save s;
            std::string why;
            Json j;
            j.str("card", kind_name(c.kind)).str("dir", g->dir).num("slot", f.slot).str("region", g->region_name);
            j.str("serial", g->serial);
            if (save_of(f, s, why)) {
                j.str("checksums", "good");
                summary_fields(j, s.summary);
                j.num("items", static_cast<long long>(item_count(s)));
            } else {
                j.str("checksums", "bad").str("why", why);
                summary_nulls(j);
                j.null("items");
            }
            j.boolean("pc", f.has_pc);
            out << j.line();
        }
    }
    return 0;
}

int cmd_import(const Args& a, std::ostream& out) {
    if (a.card.empty()) throw Failure{2, "--save-import needs a card"};
    if ((a.slot >= 0) == a.all) throw Failure{2, "--save-import needs --slot N or --all"};
    OpenCard c;
    open_card(a.card, c);
    if (c.kind == Kind::Saves) throw Failure{1, file_text(c.path) + ": a folder of .r1s saves, not a memory card"};
    std::vector<const GameDir*> dirs = game_dirs_on(c);
    if (a.region != Region::Unknown) {
        std::vector<const GameDir*> keep;
        for (const GameDir* g : dirs)
            if (g->region == a.region) keep.push_back(g);
        dirs = keep;
    }
    if (dirs.empty()) throw Failure{1, file_text(c.path) + ": no saves of this game on that card"};
    if (dirs.size() > 1)
        throw Failure{1, file_text(c.path) + ": the card holds saves of both regions: choose one with --region ntsc-u or --region pal"};
    std::vector<Found> found = saves_on(c, dirs[0]);
    if (a.slot >= 0) {
        std::vector<Found> keep;
        for (Found& f : found)
            if (f.slot == a.slot) keep.push_back(std::move(f));
        found = std::move(keep);
        if (found.empty()) throw Failure{1, std::string(dirs[0]->dir) + "/save" + std::to_string(a.slot) + ".bin: not on the card"};
    }
    if (found.empty()) throw Failure{1, std::string(dirs[0]->dir) + ": no save files in it"};
    // every save checked, and every target, before anything is written
    const fs::path to = saves_dir_of(a);
    std::vector<r1s::Save> saves(found.size());
    for (std::size_t i = 0; i < found.size(); ++i) {
        std::string why;
        if (!save_of(found[i], saves[i], why)) throw Failure{1, why + ": nothing imported"};
        std::error_code ec;
        const fs::path target = to / ("save" + std::to_string(found[i].slot) + ".r1s");
        if (!a.force && fs::exists(target, ec))
            throw Failure{1, file_text(target) + ": already there (--force replaces it, the old one kept as .bak): nothing imported"};
    }
    std::error_code ec;
    fs::create_directories(to, ec);
    if (!fs::is_directory(to, ec)) throw Failure{1, file_text(to) + ": the saves' folder cannot be made"};
    for (std::size_t i = 0; i < found.size(); ++i) {
        const fs::path target = to / ("save" + std::to_string(found[i].slot) + ".r1s");
        const r1s::Result r = r1s::write_file(target, saves[i]);
        if (!r) throw Failure{1, r.why};
        Json j;
        j.str("imported", file_text(target)).str("card", kind_name(c.kind)).str("dir", found[i].game->dir);
        j.num("slot", found[i].slot).str("region", found[i].game->region_name);
        summary_fields(j, saves[i].summary);
        j.num("items", static_cast<long long>(item_count(saves[i])));
        out << j.line();
    }
    return 0;
}

int cmd_export(const Args& a, std::ostream& out, const Context& ctx) {
    if (a.source.empty()) throw Failure{2, "--save-export needs a slot (0 to 4) or a .r1s file"};
    if (a.card_out.empty()) throw Failure{2, "--save-export needs --card <card>"};
    // the save
    fs::path src;
    int slot = a.slot;
    int n;
    if (slot_of(a.source, n)) {
        src = saves_dir_of(a) / ("save" + std::to_string(n) + ".r1s");
        if (slot < 0) slot = n;
    } else {
        src = a.source;
        if (slot < 0) slot = slot_in_name(file_text(src.filename()), "r1s");
    }
    if (slot < 0) throw Failure{2, file_text(src) + ": give the card's slot with --slot N"};
    r1s::Save save;
    const r1s::Result rr = r1s::read_file(src, save);
    if (!rr) throw Failure{1, rr.why};
    const Region region = a.region != Region::Unknown ? a.region : save.region;
    const GameDir* g = game_dir_of(region);
    if (g == nullptr) throw Failure{2, file_text(src) + ": the save names no region: give --region ntsc-u or --region pal"};
    // another region's disc: only when that disc's save lists are the save's
    if (region != save.region) {
        fs::path disc = a.disc;
        if (disc.empty() && ctx.disc_dir) disc = ctx.disc_dir();
        std::error_code ec;
        if (disc.empty() || !fs::is_directory(disc, ec))
            throw Failure{1, std::string("the save was made on another region's disc and the target disc (") + g->serial +
                                 ") is not at hand to compare their save lists: give its extracted folder with --disc <dir>"};
        const DiscSave d = read_disc(disc);
        if (d.game != g)
            throw Failure{1, file_text(disc) + " is the " + d.game->region_name + " disc, not the target's (" + g->region_name + ")"};
        if (!same_lists(save, d.save))
            throw Failure{1, std::string("the ") + g->region_name + " disc saves other records than the save holds: not exported"};
    }
    // the card
    OpenCard c;
    open_card(a.card_out, c);
    if (c.kind == Kind::Saves) throw Failure{1, file_text(c.path) + ": a folder of .r1s saves, not a memory card"};
    if (!c.only_dir.empty() && c.only_dir != g->dir)
        throw Failure{1, file_text(c.path) + ": that is the other region's directory"};
    pc::Entry e;
    if (c.card->stat(g->dir, e) != pc::Status::Ok || !e.is_dir)
        throw Failure{1, file_text(c.path) + ": the card has no " + g->region_name +
                             " directory for this game yet; its settings file is made only by the game: save once on "
                             "that card with the game first, then export"};
    std::vector<uint8_t> bin, pcf;
    r1s::Result r = r1s::encode_bin(save, bin);
    if (!r) throw Failure{1, r.why};
    const std::string base = std::string(g->dir) + "/save" + std::to_string(slot);
    pc::Status s = c.card->write_file(base + ".bin", bin);
    if (s != pc::Status::Ok) throw Failure{1, base + ".bin: not written (" + std::string(pc::status_name(s)) + "): nothing changed"};
    bool wrote_pc = false;
    if (c.kind == Kind::Host) {
        // the port's items beside it, or no stale ones of an older save in that slot
        if (r1s::has_items(save)) {
            r = r1s::encode_pc(save, pcf);
            if (!r) throw Failure{1, r.why};
            s = c.card->write_file(base + ".pc", pcf);
            if (s != pc::Status::Ok) throw Failure{1, base + ".pc: not written (" + std::string(pc::status_name(s)) + ")"};
            wrote_pc = true;
        } else if (c.card->stat(base + ".pc", e) == pc::Status::Ok) {
            s = c.card->remove(base + ".pc");
            if (s != pc::Status::Ok) throw Failure{1, base + ".pc: the older one not removed (" + std::string(pc::status_name(s)) + ")"};
        }
    }
    if (c.kind == Kind::Image) {
        s = c.image.save(c.root);
        if (s != pc::Status::Ok) throw Failure{1, file_text(c.root) + ": not written (" + std::string(pc::status_name(s)) + ")"};
    }
    Json j;
    j.str("exported", file_text(src)).str("card", kind_name(c.kind)).str("to", file_text(c.root)).str("dir", g->dir);
    j.num("slot", slot).str("region", g->region_name).boolean("pc", wrote_pc);
    summary_fields(j, save.summary);
    out << j.line();
    return 0;
}

}  // namespace

bool is_command(const std::string& arg) {
    return arg == "--save-list" || arg == "--save-import" || arg == "--save-export";
}

fs::path default_saves_dir() {
    if (const char* d = std::getenv("RAC1_SAVES_DIR"); d != nullptr && *d != 0) return fs::path(d);
    const fs::path data = rac1::platform::data_dir();
    return data.empty() ? fs::path("saves") : data / "saves";
}

void print_usage(std::ostream& out, const char* prog) {
    out << "Saves (without --setup; the game is not started):\n"
        << "  " << prog << " --save-list <card>\n"
        << "      one JSON line per save of this game on the card: its directory, slot, region, summary (level, bolts,\n"
        << "      play time, challenge mode, clock) and whether its checksums are good\n"
        << "  " << prog << " --save-import <card> (--slot N | --all) [--region ntsc-u|pal] [--saves-dir <dir>] [--force]\n"
        << "      the card's save<N>.bin (and save<N>.pc) into <saves dir>/save<N>.r1s; an existing .r1s is replaced only\n"
        << "      with --force (kept as .bak); a damaged save imports nothing\n"
        << "  " << prog << " --save-export <slot | file.r1s> --card <card> [--slot N] [--region ntsc-u|pal] [--disc <dir>]\n"
        << "                [--saves-dir <dir>]\n"
        << "      the .r1s back into the game's save<N>.bin on the card (into the game's directory there); a card image is\n"
        << "      written to a new file renamed over it, the old one kept as .bak; another region's directory only when\n"
        << "      that disc's save lists (from --disc, its extracted folder) are the save's\n"
        << "  <card>: a card image (.ps2), an emulator's folder memory card, the port's card folder (or its game\n"
        << "  directory), or for --save-list a folder of .r1s saves. Saves folder: $RAC1_SAVES_DIR, else <data>/saves.\n";
}

int run(const std::vector<std::string>& args, std::ostream& out, std::ostream& err, const Context& context) {
    try {
        for (const std::string& k : args) {
            if (k == "--help" || k == "-h") {
                print_usage(out, "rac1-native");
                return 0;
            }
        }
        const Args a = parse(args);
        if (a.help) {
            print_usage(out, "rac1-native");
            return 0;
        }
        if (a.command == "--save-list") return cmd_list(a, out);
        if (a.command == "--save-import") return cmd_import(a, out);
        if (a.command == "--save-export") return cmd_export(a, out, context);
        throw Failure{2, "no command (--save-list, --save-import or --save-export)"};
    } catch (const Failure& f) {
        err << "rac1-native: " << f.why << "\n";
        return f.status;
    } catch (const std::exception& e) {
        err << "rac1-native: " << e.what() << "\n";
        return 1;
    }
}

}  // namespace rac1::save_cli
