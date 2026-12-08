#include <formats/ps2_card/folder_card.h>

#include <formats/ps2_card/card_image.h>
#include <platform/platform.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <system_error>
#include <utility>

namespace ps2_card {

namespace fs = std::filesystem;

namespace {

constexpr const char* kMagic = "Sony PS2 Memory Card Format ";
constexpr std::size_t kMagicSize = 28;
constexpr uint32_t kClusterBytes = 1024;
constexpr std::size_t kEntryBytes = 512, kEntryNeeded = 0x60;

uint32_t clusters_for(uint64_t bytes) { return static_cast<uint32_t>((bytes + kClusterBytes - 1) / kClusterBytes); }
uint32_t dir_clusters(uint32_t entries_with_dots) { return (entries_with_dots + 1) / 2; }

uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool read_host(const fs::path& p, std::vector<uint8_t>& out, std::size_t limit) {
    out.clear();
    std::FILE* f = rac1::platform::open_file(p, "rb");
    if (f == nullptr) return false;
    uint8_t buf[4096];
    std::size_t n;
    while (out.size() < limit && (n = std::fread(buf, 1, sizeof buf, f)) > 0)
        out.insert(out.end(), buf, buf + std::min(n, limit - out.size()));
    std::fclose(f);
    return true;
}

int64_t host_seconds(const fs::path& p) {
    std::error_code ec;
    const auto t = fs::last_write_time(p, ec);
    if (ec) return 0;
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return static_cast<int64_t>(std::chrono::system_clock::to_time_t(sys));
}

Time time_of_entry(const uint8_t* p) {
    Time t;
    t.sec = p[1];
    t.min = p[2];
    t.hour = p[3];
    t.day = p[4];
    t.month = p[5];
    t.year = static_cast<uint16_t>(p[6] | (p[7] << 8));
    return t;
}

// A 512-byte entry of the emulator's (`_pcsx2_meta_directory`, `_pcsx2_meta/<file>`): its mode and times, when it is
// long enough
bool read_meta(const fs::path& p, uint16_t& mode, Time& created, Time& modified) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return false;
    std::vector<uint8_t> b;
    if (!read_host(p, b, kEntryBytes) || b.size() < kEntryNeeded) return false;
    mode = static_cast<uint16_t>(rd32(b.data()));
    created = time_of_entry(b.data() + 0x08);
    modified = time_of_entry(b.data() + 0x18);
    return true;
}

// ---- The index's YAML: the subset an index uses (mappings, block or flow style, of plain or quoted scalars) ----

struct YKid;

struct YNode {
    bool map = false;
    std::string scalar;
    std::vector<YKid> kids;  // a mapping's entries, in the file's order
};

// One entry of a mapping. A struct of its own and not a std::pair: a pair of a type that holds a vector of that pair
// is not accepted by every standard library.
struct YKid {
    std::string key;
    YNode node;
};

class Flow {
public:
    explicit Flow(const std::string& s) : s_(s) {}
    bool parse_map(std::size_t& i, YNode& out) {
        out = YNode();
        out.map = true;
        if (!eat(i, '{')) return false;
        ws(i);
        if (i < s_.size() && s_[i] == '}') return ++i, true;
        for (;;) {
            std::string key;
            if (!scalar(i, key, true)) return false;
            ws(i);
            if (!eat(i, ':')) return false;
            ws(i);
            YNode v;
            if (i < s_.size() && s_[i] == '{') {
                if (!parse_map(i, v)) return false;
            } else if (!scalar(i, v.scalar, false)) {
                return false;
            }
            out.kids.push_back(YKid{key, std::move(v)});
            ws(i);
            if (i < s_.size() && s_[i] == ',') {
                ++i;
                ws(i);
                continue;
            }
            return eat(i, '}');
        }
    }
    // A scalar: quoted, or plain up to ',', '}', or (for a key) ':'
    bool scalar(std::size_t& i, std::string& out, bool key) {
        out.clear();
        if (i < s_.size() && (s_[i] == '\'' || s_[i] == '"')) return quoted(i, out);
        const std::size_t a = i;
        while (i < s_.size() && s_[i] != ',' && s_[i] != '}' && s_[i] != '{' && !(key && s_[i] == ':')) ++i;
        out = trim(s_.substr(a, i - a));
        return true;
    }
    bool quoted(std::size_t& i, std::string& out) {
        const char q = s_[i++];
        while (i < s_.size()) {
            const char c = s_[i++];
            if (c == q) {
                if (q == '\'' && i < s_.size() && s_[i] == '\'') {
                    out += '\'';
                    ++i;
                    continue;
                }
                return true;
            }
            if (q == '"' && c == '\\' && i < s_.size()) {
                const char e = s_[i++];
                out += e == 'n' ? '\n' : e == 't' ? '\t' : e;
                continue;
            }
            out += c;
        }
        return false;
    }
    static std::string trim(const std::string& s) {
        std::size_t a = 0, b = s.size();
        while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
        while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
        return s.substr(a, b - a);
    }

private:
    void ws(std::size_t& i) const {
        while (i < s_.size() && (s_[i] == ' ' || s_[i] == '\t' || s_[i] == '\r' || s_[i] == '\n')) ++i;
    }
    bool eat(std::size_t& i, char c) const {
        if (i < s_.size() && s_[i] == c) return ++i, true;
        return false;
    }
    const std::string& s_;
};

struct Line {
    std::size_t indent;
    std::string text;
};

// A line's "key: value" split; false when it is not one
bool split_key(const std::string& text, std::string& key, std::string& value) {
    std::size_t i = 0;
    if (!text.empty() && (text[0] == '\'' || text[0] == '"')) {
        Flow f(text);
        if (!f.quoted(i, key)) return false;
        while (i < text.size() && text[i] == ' ') ++i;
        if (i >= text.size() || text[i] != ':') return false;
        ++i;
    } else {
        for (;; ++i) {
            if (i >= text.size()) return false;
            if (text[i] == ':' && (i + 1 == text.size() || text[i + 1] == ' ' || text[i + 1] == '\t')) break;
        }
        key = Flow::trim(text.substr(0, i));
        ++i;
    }
    value = Flow::trim(text.substr(i));
    // a comment after a plain value
    if (!value.empty() && value[0] != '\'' && value[0] != '"') {
        const std::size_t c = value.find(" #");
        if (c != std::string::npos) value = Flow::trim(value.substr(0, c));
    }
    return !key.empty();
}

bool parse_block(const std::vector<Line>& lines, std::size_t& i, std::size_t indent, YNode& out) {
    out = YNode();
    out.map = true;
    while (i < lines.size() && lines[i].indent == indent) {
        std::string key, value;
        if (!split_key(lines[i].text, key, value)) return false;
        ++i;
        YNode v;
        if (!value.empty() && value[0] == '{') {
            std::size_t k = 0;
            if (!Flow(value).parse_map(k, v)) return false;
        } else if (!value.empty()) {
            std::size_t k = 0;
            if (value[0] == '\'' || value[0] == '"') {
                if (!Flow(value).quoted(k, v.scalar)) return false;
            } else {
                v.scalar = value;
            }
        } else if (i < lines.size() && lines[i].indent > indent) {
            if (!parse_block(lines, i, lines[i].indent, v)) return false;
        }
        out.kids.push_back(YKid{key, std::move(v)});
    }
    return i >= lines.size() || lines[i].indent < indent;
}

bool parse_yaml(const std::string& text, YNode& out) {
    std::vector<Line> lines;
    std::string all;
    std::size_t a = 0;
    while (a <= text.size()) {
        std::size_t b = text.find('\n', a);
        if (b == std::string::npos) b = text.size();
        std::string l = text.substr(a, b - a);
        a = b + 1;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        std::size_t ind = 0;
        while (ind < l.size() && l[ind] == ' ') ++ind;
        const std::string t = Flow::trim(l);
        if (t.empty() || t[0] == '#' || t == "---" || t == "...") continue;
        lines.push_back({ind, t});
        all += t + "\n";
    }
    if (lines.empty()) {
        out = YNode();
        out.map = true;
        return true;
    }
    if (lines[0].text[0] == '{') {
        std::size_t i = 0;
        return Flow(all).parse_map(i, out) && Flow::trim(all.substr(i)).empty();
    }
    std::size_t i = 0;
    return parse_block(lines, i, lines[0].indent, out) && i == lines.size();
}

bool to_int(const std::string& s, int64_t& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const long long v = std::strtoll(s.c_str(), &end, 10);
    if (end == nullptr || *end != 0) return false;
    out = v;
    return true;
}

// A key written as YAML: plain when it is safe, else single-quoted
std::string yaml_key(const std::string& k) {
    bool plain = !k.empty() && k[0] != '-' && k[0] != '?' && k[0] != '!' && k[0] != '&' && k[0] != '*' && k[0] != '#' &&
                 k[0] != '\'' && k[0] != '"' && k[0] != '{' && k[0] != '[' && k[0] != '@' && k[0] != '`' &&
                 k[0] != '|' && k[0] != '>' && k[0] != '%' && k.back() != ' ';
    for (char c : k) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' ||
                        c == '_' || c == '-' || c == '$' || c == '(' || c == ')' || c == '+';
        if (!ok) plain = false;
    }
    if (plain) return k;
    std::string q = "'";
    for (char c : k) q += c == '\'' ? std::string("''") : std::string(1, c);
    return q + "'";
}

}  // namespace

// ---- Times ----

int64_t FolderCard::seconds_of(const Time& t) {
    // days from 1970-01-01 of the civil date (proleptic Gregorian)
    const int64_t y = static_cast<int64_t>(t.year) - (t.month <= 2 ? 1 : 0);
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t m = t.month;
    const int64_t doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + t.day - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t days = era * 146097 + doe - 719468;
    return days * 86400 + t.hour * 3600 + t.min * 60 + t.sec;
}

Time FolderCard::time_of(int64_t seconds) {
    int64_t days = seconds >= 0 ? seconds / 86400 : (seconds - 86399) / 86400;
    const int64_t rem = seconds - days * 86400;
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const int64_t doe = days - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    const int64_t d = doy - (153 * mp + 2) / 5 + 1;
    const int64_t m = mp < 10 ? mp + 3 : mp - 9;
    const int64_t y = yoe + era * 400 + (m <= 2 ? 1 : 0);
    Time t;
    t.year = static_cast<uint16_t>(std::clamp<int64_t>(y, 0, 0xffff));
    t.month = static_cast<uint8_t>(m);
    t.day = static_cast<uint8_t>(d);
    t.hour = static_cast<uint8_t>(rem / 3600);
    t.min = static_cast<uint8_t>(rem / 60 % 60);
    t.sec = static_cast<uint8_t>(rem % 60);
    return t;
}

bool FolderCard::host_safe_name(const std::string& name) {
    if (!valid_name(name)) return false;
    if (name.compare(0, std::strlen(kReservedPrefix), kReservedPrefix) == 0) return false;
    for (char c : name) {
        if (c == '\\' || c == '%' || c == ':' || c == '|' || c == '"' || c == '<' || c == '>') return false;
    }
    return name.back() != '.' && name.back() != ' ';
}

// ---- The index ----

FolderCard::IndexFile* FolderCard::Index::find(const std::string& name) {
    for (IndexFile& f : files)
        if (f.name == name) return &f;
    return nullptr;
}

const FolderCard::IndexFile* FolderCard::Index::find(const std::string& name) const {
    for (const IndexFile& f : files)
        if (f.name == name) return &f;
    return nullptr;
}

FolderCard::Index FolderCard::read_index(const fs::path& dir) {
    Index index;
    const fs::path p = dir / kIndexFile;
    std::error_code ec;
    if (!fs::exists(p, ec)) return index;
    std::vector<uint8_t> b;
    YNode doc;
    if (!read_host(p, b, 1u << 24) || !parse_yaml(std::string(b.begin(), b.end()), doc)) {
        index.readable = false;
        return index;
    }
    for (const auto& [key, node] : doc.kids) {
        if (!node.map) continue;  // (a name with no mapping: no times, no order)
        IndexFile f;
        f.name = key;
        for (const auto& [k, v] : node.kids) {
            int64_t n = 0;
            if (v.map || !to_int(v.scalar, n)) continue;
            if (k == "order") f.has_order = true, f.order = n;
            else if (k == "timeCreated") f.has_created = true, f.created = n;
            else if (k == "timeModified") f.has_modified = true, f.modified = n;
        }
        if (key == "$ROOT" || key == "%ROOT") {
            index.has_root_created = f.has_created;
            index.root_created = f.created;
            index.has_root_modified = f.has_modified;
            index.root_modified = f.modified;
        } else {
            index.files.push_back(f);
        }
    }
    return index;
}

bool FolderCard::write_index(const fs::path& dir, const Index& index) {
    std::string y = "$ROOT:\n";
    y += "  timeCreated: " + std::to_string(index.root_created) + "\n";
    y += "  timeModified: " + std::to_string(index.root_modified) + "\n";
    std::vector<const IndexFile*> files;
    for (const IndexFile& f : index.files) files.push_back(&f);
    std::stable_sort(files.begin(), files.end(), [](const IndexFile* a, const IndexFile* b) {
        if (a->has_order != b->has_order) return !a->has_order;
        return a->has_order && a->order < b->order;
    });
    for (const IndexFile* f : files) {
        y += yaml_key(f->name) + ":\n";
        if (f->has_order) y += "  order: " + std::to_string(f->order) + "\n";
        if (f->has_created) y += "  timeCreated: " + std::to_string(f->created) + "\n";
        if (f->has_modified) y += "  timeModified: " + std::to_string(f->modified) + "\n";
    }
    return rac1::platform::write_file_replace(dir / kIndexFile, y);
}

// ---- Opening, formatting ----

bool FolderCard::looks_like(const fs::path& folder) {
    std::error_code ec;
    return fs::is_regular_file(folder / kSuperblockFile, ec);
}

Status FolderCard::open(const fs::path& folder) {
    open_ = false;
    root_.clear();
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return Status::NotFound;
    std::vector<uint8_t> sb;
    if (!read_host(folder / kSuperblockFile, sb, kSuperblockSize) || sb.size() < kSuperblockSize ||
        std::memcmp(sb.data(), kMagic, kMagicSize) != 0)
        return Status::Corrupt;
    capacity_ = rd32(sb.data() + 0x38);
    if (capacity_ == 0 || capacity_ > CardImage::kClusters) return Status::Corrupt;
    if (files_.open(folder) != Status::Ok) return Status::NotFound;
    root_ = folder;
    open_ = true;
    return Status::Ok;
}

Status FolderCard::format(const fs::path& folder) {
    open_ = false;
    std::error_code ec;
    if (fs::exists(folder, ec)) {
        if (!fs::is_directory(folder, ec)) return Status::NotADirectory;
        if (!fs::is_empty(folder, ec)) return Status::NotEmpty;
    } else if (!fs::create_directories(folder, ec) || ec) {
        return Status::Io;
    }
    // the superblock a card image gets: its first erase block, the pages' data without spare bytes
    CardImage img;
    const Status s = img.format();
    if (s != Status::Ok) return s;
    const CardImage::Geometry& g = img.geometry();
    const std::size_t stride = g.page_size + (g.spare ? CardImage::kSpareSize : 0);
    std::vector<uint8_t> sb;
    for (uint32_t p = 0; p < g.pages_per_block && sb.size() < kSuperblockSize; ++p) {
        const auto at = img.bytes().begin() + static_cast<std::ptrdiff_t>(p * stride);
        sb.insert(sb.end(), at, at + g.page_size);
    }
    sb.resize(kSuperblockSize, 0xff);
    if (!rac1::platform::write_file_replace(folder / kSuperblockFile, sb.data(), sb.size())) return Status::Io;
    return open(folder);
}

// ---- Paths and entries ----

Status FolderCard::names_of(const std::string& path, std::vector<std::string>& names) const {
    if (!split_path(path, names)) return Status::BadName;
    if (!open_) return Status::NotFound;
    for (const std::string& n : names)
        if (!host_safe_name(n)) return Status::BadName;
    return Status::Ok;
}

fs::path FolderCard::host_of(const std::vector<std::string>& names) const {
    fs::path p = root_;
    for (const std::string& n : names) p /= n;
    return p;
}

Status FolderCard::dir_entries(const fs::path& dir, bool root, std::vector<Entry>& out) const {
    out.clear();
    std::vector<std::string> dirs, files;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::string name;
        try {
            name = it->path().filename().string();
        } catch (const std::exception&) {
            continue;  // a host name with no narrow form (Windows): not a card name
        }
        if (!host_safe_name(name)) continue;
        std::error_code ec2;
        if (it->is_directory(ec2)) dirs.push_back(name);
        else if (!root && it->is_regular_file(ec2)) files.push_back(name);
    }
    if (ec) return Status::Io;
    std::sort(dirs.begin(), dirs.end());
    std::sort(files.begin(), files.end());
    // the files: those the index gives no order first (in name order), then by their order
    const Index index = read_index(dir);
    std::stable_sort(files.begin(), files.end(), [&](const std::string& a, const std::string& b) {
        const IndexFile* fa = index.find(a);
        const IndexFile* fb = index.find(b);
        const bool oa = fa != nullptr && fa->has_order, ob = fb != nullptr && fb->has_order;
        if (oa != ob) return !oa;
        return oa && fa->order < fb->order;
    });
    for (const std::string& n : dirs) {
        Entry e;
        e.name = n;
        out.push_back(e);
    }
    for (const std::string& n : files) {
        Entry e;
        e.name = n;
        out.push_back(e);
    }
    // the entries' fields
    for (Entry& e : out) {
        const fs::path p = dir / e.name;
        if (fs::is_directory(p, ec)) {
            e.is_dir = true;
            e.mode = kModeNewDir;
            std::vector<Entry> inner;
            const Status s = dir_entries(p, false, inner);
            if (s != Status::Ok) return s;
            e.size = static_cast<uint32_t>(inner.size() + 2);
            const Index own = read_index(p);
            const int64_t host = host_seconds(p);
            e.created = time_of(own.has_root_created ? own.root_created : host);
            e.modified = time_of(own.has_root_modified ? own.root_modified : host);
            uint16_t mode;
            Time c, m;
            if (read_meta(p / kMetaDirectoryFile, mode, c, m)) {
                e.mode = mode;
                e.created = c;
                e.modified = m;
            }
        } else {
            const uintmax_t n = fs::file_size(p, ec);
            if (ec) return Status::Io;
            e.mode = kModeNewFile;
            e.size = static_cast<uint32_t>(std::min<uintmax_t>(n, 0xffffffffu));
            const int64_t host = host_seconds(p);
            e.created = e.modified = time_of(host);
            uint16_t mode;
            Time c, m;
            if (read_meta(dir / kMetaFolder / e.name, mode, c, m)) {
                e.mode = mode;
                e.created = c;
                e.modified = m;
            }
            if (const IndexFile* f = index.find(e.name)) {
                if (f->has_created) e.created = time_of(f->created);
                if (f->has_modified) e.modified = time_of(f->modified);
            }
        }
    }
    return Status::Ok;
}

Status FolderCard::entry_of(const std::vector<std::string>& names, Entry& out) const {
    out = Entry();
    if (names.empty()) {  // the root
        std::vector<Entry> all;
        const Status s = dir_entries(root_, true, all);
        if (s != Status::Ok) return s;
        out.is_dir = true;
        out.mode = kModeNewDir;
        out.size = static_cast<uint32_t>(all.size() + 2);
        out.created = out.modified = time_of(host_seconds(root_));
        return Status::Ok;
    }
    // every directory on the way must be one; the last name is looked up in its directory's listing
    for (std::size_t i = 0; i + 1 < names.size(); ++i) {
        std::error_code ec;
        const fs::path p = host_of(std::vector<std::string>(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(i + 1)));
        if (!fs::exists(p, ec)) return Status::NotFound;
        if (!fs::is_directory(p, ec)) return Status::NotADirectory;
    }
    const std::vector<std::string> parent(names.begin(), names.end() - 1);
    std::vector<Entry> all;
    std::error_code ec;
    if (!fs::exists(host_of(names), ec)) return Status::NotFound;
    const Status s = dir_entries(host_of(parent), parent.empty(), all);
    if (s != Status::Ok) return s;
    for (const Entry& e : all) {
        if (e.name == names.back()) {
            out = e;
            return Status::Ok;
        }
    }
    return Status::NotFound;  // (a file in the root, or a host entry a card cannot hold)
}

uint32_t FolderCard::used_clusters() const {
    uint32_t used = 0;
    std::vector<std::pair<fs::path, bool>> todo = {{root_, true}};
    while (!todo.empty()) {
        const auto [dir, root] = todo.back();
        todo.pop_back();
        std::vector<Entry> all;
        if (dir_entries(dir, root, all) != Status::Ok) continue;
        used += dir_clusters(static_cast<uint32_t>(all.size() + 2));
        for (const Entry& e : all) {
            if (e.is_dir) todo.emplace_back(dir / e.name, false);
            else used += clusters_for(e.size);
        }
    }
    return used;
}

uint32_t FolderCard::free_clusters() const {
    if (!open_) return 0;
    const uint32_t used = used_clusters();
    return used >= capacity_ ? 0 : capacity_ - used;
}

// ---- The calls ----

Status FolderCard::list(const std::string& dir, std::vector<Entry>& out) const {
    out.clear();
    std::vector<std::string> names;
    Status s = names_of(dir, names);
    if (s != Status::Ok) return s;
    Entry self;
    s = entry_of(names, self);
    if (s != Status::Ok) return s;
    if (!self.is_dir) return Status::NotADirectory;
    return dir_entries(host_of(names), names.empty(), out);
}

Status FolderCard::stat(const std::string& path, Entry& out) const {
    std::vector<std::string> names;
    const Status s = names_of(path, names);
    if (s != Status::Ok) return s;
    return entry_of(names, out);
}

Status FolderCard::read_file(const std::string& path, std::vector<uint8_t>& out) const {
    out.clear();
    Entry e;
    const Status s = stat(path, e);
    if (s != Status::Ok) return s;
    if (e.is_dir) return Status::IsADirectory;
    return files_.read_file(path, out);
}

Status FolderCard::touch_index(const std::vector<std::string>& parent, const std::string& file, bool removed) {
    const fs::path dir = host_of(parent);
    Index index = read_index(dir);
    if (!index.readable) return Status::Corrupt;
    const int64_t t = seconds_of(now());
    if (!file.empty()) {
        if (removed) {
            index.files.erase(std::remove_if(index.files.begin(), index.files.end(),
                                             [&](const IndexFile& f) { return f.name == file; }),
                              index.files.end());
        } else if (IndexFile* f = index.find(file)) {
            if (!f->has_created) f->has_created = true, f->created = t;
            f->has_modified = true;
            f->modified = t;
        } else {
            IndexFile n;
            n.name = file;
            n.has_order = n.has_created = n.has_modified = true;
            int64_t top = 0;
            for (const IndexFile& o : index.files)
                if (o.has_order) top = std::max(top, o.order);
            n.order = top + 1;
            n.created = n.modified = t;
            index.files.push_back(n);
        }
    }
    if (!index.has_root_created) {
        index.has_root_created = true;
        index.root_created = host_seconds(dir);
    }
    index.has_root_modified = true;
    index.root_modified = t;
    return write_index(dir, index) ? Status::Ok : Status::Io;
}

Status FolderCard::write_file(const std::string& path, const std::vector<uint8_t>& data) {
    std::vector<std::string> names;
    Status s = names_of(path, names);
    if (s != Status::Ok) return s;
    if (names.empty()) return Status::IsADirectory;
    if (names.size() == 1) {
        Entry e;
        if (entry_of(names, e) == Status::Ok && e.is_dir) return Status::IsADirectory;
        return Status::BadName;  // the emulator keeps no file in the card's root
    }
    const std::vector<std::string> parent(names.begin(), names.end() - 1);
    Entry pe;
    s = entry_of(parent, pe);
    if (s != Status::Ok) return s;
    if (!pe.is_dir) return Status::NotADirectory;
    if (!read_index(host_of(parent)).readable) return Status::Corrupt;
    Entry old;
    const bool exists = entry_of(names, old) == Status::Ok;
    if (exists && old.is_dir) return Status::IsADirectory;
    if (data.size() > 0xffffffffu) return Status::NoRoom;
    // the room: the file's clusters, and one more cluster for the directory when its new entry needs one
    const uint32_t used = used_clusters();
    uint32_t need = clusters_for(data.size());
    const uint32_t had = exists ? clusters_for(old.size) : 0;
    if (!exists) need += dir_clusters(pe.size + 1) - dir_clusters(pe.size);
    if (need > had && used + (need - had) > capacity_) return Status::NoRoom;
    s = files_.write_file(path, data);
    if (s != Status::Ok) return s;
    return touch_index(parent, names.back(), false);
}

Status FolderCard::make_dir(const std::string& path) {
    std::vector<std::string> names;
    Status s = names_of(path, names);
    if (s != Status::Ok) return s;
    if (names.empty()) return Status::Exists;
    const std::vector<std::string> parent(names.begin(), names.end() - 1);
    Entry pe, e;
    s = entry_of(parent, pe);
    if (s != Status::Ok) return s;
    if (!pe.is_dir) return Status::NotADirectory;
    std::error_code ec;
    if (fs::exists(host_of(names), ec)) return Status::Exists;
    if (!parent.empty() && !read_index(host_of(parent)).readable) return Status::Corrupt;
    // the room: the new directory's cluster ("." and ".."), and one more for the parent when it grows
    const uint32_t need = 1 + dir_clusters(pe.size + 1) - dir_clusters(pe.size);
    if (used_clusters() + need > capacity_) return Status::NoRoom;
    const fs::path p = host_of(names);
    if (!fs::create_directory(p, ec) || ec) return Status::Io;
    Index own;
    own.has_root_created = own.has_root_modified = true;
    own.root_created = own.root_modified = seconds_of(now());
    if (!write_index(p, own)) {
        fs::remove(p, ec);
        return Status::Io;
    }
    // (the root keeps no index of its own directories: the emulator reads none there)
    return parent.empty() ? Status::Ok : touch_index(parent, std::string(), false);
}

Status FolderCard::remove(const std::string& path) {
    std::vector<std::string> names;
    Status s = names_of(path, names);
    if (s != Status::Ok) return s;
    if (names.empty()) return Status::NotEmpty;
    Entry e;
    s = entry_of(names, e);
    if (s != Status::Ok) return s;
    const std::vector<std::string> parent(names.begin(), names.end() - 1);
    const fs::path p = host_of(names);
    std::error_code ec;
    if (e.is_dir) {
        std::vector<Entry> inner;
        s = dir_entries(p, false, inner);
        if (s != Status::Ok) return s;
        if (!inner.empty()) return Status::NotEmpty;
        // only the emulator's metadata may be left in it: anything else is not this library's to delete
        for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
            std::string n;
            try {
                n = it->path().filename().string();
            } catch (const std::exception&) {
                return Status::NotEmpty;  // (a host name with no narrow form: not the emulator's)
            }
            const bool meta_dir = n == kMetaFolder && fs::is_directory(it->path()) && fs::is_empty(it->path());
            if (n != kIndexFile && n != kMetaDirectoryFile && !meta_dir) return Status::NotEmpty;
        }
        fs::remove(p / kIndexFile, ec);
        fs::remove(p / kMetaDirectoryFile, ec);
        fs::remove(p / kMetaFolder, ec);
        if (!fs::remove(p, ec) || ec) return Status::Io;
        return parent.empty() ? Status::Ok : touch_index(parent, std::string(), false);
    }
    if (!read_index(host_of(parent)).readable) return Status::Corrupt;
    if (!fs::remove(p, ec) || ec) return Status::Io;
    const fs::path meta = host_of(parent) / kMetaFolder;
    if (fs::exists(meta / names.back(), ec)) {
        fs::remove(meta / names.back(), ec);
        if (fs::is_directory(meta, ec) && fs::is_empty(meta, ec)) fs::remove(meta, ec);
    }
    return touch_index(parent, names.back(), true);
}

}  // namespace ps2_card
