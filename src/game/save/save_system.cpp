// The saves: where they live and in which form (save_system.h).
#include <game/save/save_system.h>

#include <formats/save_r1s.h>
#include <platform/platform.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <utility>

namespace rac1::save_system {

namespace {
namespace fs = std::filesystem;
namespace r1s = save_r1s;

// orig: (host) a file's last write as the card shows it
std::time_t file_time(const fs::path& p) {
    std::error_code ec;
    const auto t = fs::last_write_time(p, ec);
    if (ec) return std::time(nullptr);
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return std::chrono::system_clock::to_time_t(sys);
}

// orig: (host) a path for the log
std::string text(const fs::path& p) { return p.generic_string(); }

// orig: (host) the record ids as the game writes them: each once in the game block, and every level block with the ids and
// sizes of the first
bool ids_ok(const r1s::Save& s, std::string& why) {
    std::set<uint32_t> seen;
    for (const r1s::Record& r : s.career)
        if (!seen.insert(r.id).second) {
            why = "the game block holds the record id " + std::to_string(r.id) + " twice";
            return false;
        }
    const std::vector<r1s::Record>& first = s.planets[0];
    std::set<uint32_t> level_ids;
    for (const r1s::Record& r : first)
        if (!level_ids.insert(r.id).second) {
            why = "the level block 0 holds the record id " + std::to_string(r.id) + " twice";
            return false;
        }
    for (int lv = 1; lv < r1s::kLevels; ++lv) {
        const std::vector<r1s::Record>& b = s.planets[static_cast<size_t>(lv)];
        bool same = b.size() == first.size();
        for (size_t i = 0; same && i < b.size(); ++i) same = b[i].id == first[i].id && b[i].bytes.size() == first[i].bytes.size();
        if (!same) {
            why = "the level block " + std::to_string(lv) + " holds other records than the level block 0";
            return false;
        }
    }
    return true;
}

// orig: (host) a slot's files as the card shows them, from a save
bool fill(SlotFiles& f, const r1s::Save& s, std::time_t t, std::string& why) {
    f = SlotFiles{};
    r1s::Result r = r1s::encode_bin(s, f.bin_bytes);
    if (r && r1s::has_items(s)) {
        r = r1s::encode_pc(s, f.pc_bytes);
        f.pc = static_cast<bool>(r);
    }
    if (!r) {
        why = r.why;
        f = SlotFiles{};
        return false;
    }
    f.bin = true;
    f.time = t;
    return true;
}

// orig: (host) a save read from `p` into the slot's files; false (and why) when it cannot be read
bool load_file(const fs::path& p, SlotFiles& f, std::string& why) {
    r1s::Save s;
    const r1s::Result r = r1s::read_file(p, s);
    if (!r) {
        why = r.why;
        return false;
    }
    return fill(f, s, file_time(p), why);
}

// orig: (host) the disc fields of a save made for `game_dir`
void stamp(r1s::Save& s, const std::string& game_dir) {
    std::string serial;
    uint8_t region = 0;
    if (game_dir_disc(game_dir, serial, region)) {
        s.serial = serial;
        s.region = static_cast<r1s::Region>(region);
    }
}

// orig: (host) the card folder's save of a slot imported into `p`; false (and why) when refused
bool import_slot(const fs::path& p, const std::string& game_dir, int slot, const SlotFiles& c, size_t& items, std::string& why) {
    const std::string base = game_dir + "/save" + std::to_string(slot);
    r1s::Save s;
    r1s::Result r = r1s::decode_bin(c.bin_bytes, s, base + ".bin");
    if (!r) {
        why = r.why;
        return false;
    }
    if (!ids_ok(s, why)) {
        why = base + ".bin: " + why;
        return false;
    }
    if (c.pc) {
        r = r1s::decode_pc(c.pc_bytes, s, base + ".pc");
        if (!r) {
            why = r.why;
            return false;
        }
    }
    stamp(s, game_dir);
    r1s::summary_update(s);
    s.summary.flags |= r1s::Summary::kImported;
    r = r1s::write_file(p, s);
    if (!r) {
        why = r.why;
        return false;
    }
    items = r1s::all_items(s).size();
    return true;
}
}  // namespace

// orig: (host) see save_system.h
Format format() {
    static const Format f = [] {
        const char* e = std::getenv("RAC1_SAVE_FORMAT");
        if (e == nullptr || *e == 0 || std::strcmp(e, "card") == 0) return Format::Card;
        if (std::strcmp(e, "r1s") == 0) return Format::R1s;
        std::fprintf(stderr, "[saves] RAC1_SAVE_FORMAT=%s is not a form of the saves (card, r1s): the card kept\n", e);
        return Format::Card;
    }();
    return f;
}

// orig: (host) see save_system.h
fs::path saves_dir() {
    if (const char* d = std::getenv("RAC1_SAVES_DIR"); d != nullptr && *d != 0) return fs::path(d);
    const fs::path data = platform::data_dir();
    return data.empty() ? fs::path("saves") : data / "saves";
}

// orig: (host) see save_system.h
fs::path slot_path(const fs::path& saves, int slot) { return saves / ("save" + std::to_string(slot) + ".r1s"); }

// orig: (host) see save_system.h
bool game_dir_disc(const std::string& game_dir, std::string& serial, uint8_t& region) {
    if (game_dir.size() < 12 || game_dir[0] != 'B' || game_dir[6] != '-') return false;
    switch (game_dir[1]) {
        case 'A': region = static_cast<uint8_t>(r1s::Region::NtscU); break;
        case 'E': region = static_cast<uint8_t>(r1s::Region::Pal); break;
        case 'I': region = static_cast<uint8_t>(r1s::Region::NtscJ); break;
        default: return false;
    }
    serial = game_dir.substr(2, 10);
    return true;
}

// orig: (host) see save_system.h
bool card_file_slot(const std::string& game_dir, const std::string& path, int& slot, bool& items) {
    const std::string head = game_dir + "/save";
    if (game_dir.empty() || (path.size() != head.size() + 5 && path.size() != head.size() + 4)) return false;
    if (path.compare(0, head.size(), head) != 0) return false;
    const char d = path[head.size()];
    if (d < '0' || d >= '0' + kSlots) return false;
    const std::string ext = path.substr(head.size() + 1);
    if (ext != ".bin" && ext != ".pc") return false;
    slot = d - '0';
    items = ext == ".pc";
    return true;
}

// orig: (host) see save_system.h
LoadReport card_slots(const fs::path& saves, const std::string& game_dir, const fs::path& card_dir, const Slots& card, Slots& out) {
    LoadReport rep;
    for (int slot = 0; slot < kSlots; ++slot) {
        SlotFiles& o = out[static_cast<size_t>(slot)];
        o = SlotFiles{};
        const fs::path p = slot_path(saves, slot);
        std::string why;
        std::error_code ec;
        if (fs::exists(p, ec)) {
            if (load_file(p, o, why)) {
                ++rep.from_r1s;
            } else {
                ++rep.unreadable;
                std::printf("[saves] save %d unreadable, the slot shows no save: %s\n", slot, why.c_str());
            }
            continue;
        }
        // (a write stopped between its two renames: the save before as .bak, the new one as .tmp)
        fs::path bak = p, tmp = p;
        bak += ".bak";
        tmp += ".tmp";
        bool taken = false;
        for (const fs::path& b : {bak, tmp}) {
            if (!fs::exists(b, ec)) continue;
            std::string w;
            if (load_file(b, o, w)) {
                std::printf("[saves] save %d: %s missing, %s taken\n", slot, text(p.filename()).c_str(), text(b).c_str());
                ++rep.from_backup;
                taken = true;
                break;
            }
            std::printf("[saves] save %d: %s missing, %s unreadable: %s\n", slot, text(p.filename()).c_str(), text(b).c_str(), w.c_str());
        }
        if (taken) continue;
        const SlotFiles& c = card[static_cast<size_t>(slot)];
        if (!c.bin) continue;
        const fs::path from = card_dir / game_dir / ("save" + std::to_string(slot) + ".bin");
        size_t items = 0;
        if (import_slot(p, game_dir, slot, c, items, why)) {
            ++rep.imported;
            std::printf("[saves] save %d imported from %s%s (%zu items) into %s\n", slot, text(from).c_str(), c.pc ? " and its .pc" : "", items, text(p).c_str());
        } else {
            ++rep.refused;
            std::printf("[saves] save %d not imported from %s: %s\n", slot, text(from).c_str(), why.c_str());
        }
        o = c;  // (the card folder's bytes: what the game reads in the card form)
    }
    return rep;
}

// orig: (host) see save_system.h
bool slot_store(const fs::path& saves, const std::string& game_dir, int slot, const SlotFiles& files) {
    const fs::path p = slot_path(saves, slot);
    std::error_code ec;
    if (!files.bin) {
        fs::path bak = p, tmp = p;
        bak += ".bak";
        tmp += ".tmp";
        for (const fs::path& f : {p, bak, tmp}) fs::remove(f, ec);
        std::printf("[saves] save %d deleted (%s)\n", slot, text(p).c_str());
        return true;
    }
    const std::string base = game_dir + "/save" + std::to_string(slot);
    r1s::Save s;
    r1s::Result r = r1s::decode_bin(files.bin_bytes, s, base + ".bin");
    if (!r) {
        std::printf("[saves] save %d not stored (%s kept as it was): %s\n", slot, text(p).c_str(), r.why.c_str());
        return false;
    }
    if (files.pc) {
        r = r1s::decode_pc(files.pc_bytes, s, base + ".pc");
        if (!r) {
            std::printf("[saves] save %d stored without the port's items: %s\n", slot, r.why.c_str());
            s.settings.clear();
            s.level_mods.clear();
            s.plugins.clear();
            s.sessions.clear();
            s.quick_rings.clear();
        }
    }
    stamp(s, game_dir);
    r1s::Save before;
    if (r1s::read_file(p, before)) s.extra = std::move(before.extra);  // (the chunks this build does not know)
    r1s::summary_update(s);
    r = r1s::write_file(p, s);
    if (!r) {
        std::printf("[saves] save %d not stored: %s\n", slot, r.why.c_str());
        return false;
    }
    std::printf("[saves] save %d stored in %s\n", slot, text(p).c_str());
    return true;
}

}  // namespace rac1::save_system
