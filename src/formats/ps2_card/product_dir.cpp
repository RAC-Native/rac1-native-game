#include <formats/ps2_card/product_dir.h>

#include <platform/platform.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <system_error>

namespace ps2_card {

namespace fs = std::filesystem;

namespace {

Time host_file_time(const fs::path& p) {
    std::error_code ec;
    const auto t = fs::last_write_time(p, ec);
    if (ec) return Time();
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return time_from_host(std::chrono::system_clock::to_time_t(sys));
}

// The card names of a host folder's entries (the names a card can hold), sorted.
std::vector<std::string> card_names(const fs::path& dir) {
    std::vector<std::string> names;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::string name;
        try {
            name = it->path().filename().string();
        } catch (const std::exception&) {
            continue;  // a host name with no narrow form (Windows): not a card name
        }
        if (valid_name(name)) names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    return names;
}

}  // namespace

Status ProductDir::open(const fs::path& folder) {
    std::error_code ec;
    open_ = fs::is_directory(folder, ec);
    root_ = open_ ? folder : fs::path();
    return open_ ? Status::Ok : Status::NotFound;
}

Status ProductDir::host_path(const std::string& path, fs::path& out) const {
    if (!open_) return Status::NotFound;
    std::vector<std::string> names;
    if (!split_path(path, names)) return Status::BadName;
    out = root_;
    for (const std::string& n : names) out /= n;
    return Status::Ok;
}

Status ProductDir::entry_of(const fs::path& p, const std::string& name, Entry& out) const {
    std::error_code ec;
    const fs::file_status st = fs::status(p, ec);
    if (ec || !fs::exists(st)) return Status::NotFound;
    out = Entry();
    out.name = name;
    if (fs::is_directory(st)) {
        out.is_dir = true;
        out.mode = kModeNewDir;
        out.size = static_cast<uint32_t>(card_names(p).size() + 2);
    } else if (fs::is_regular_file(st)) {
        const uintmax_t n = fs::file_size(p, ec);
        if (ec) return Status::Io;
        out.mode = kModeNewFile;
        out.size = static_cast<uint32_t>(n);
    } else {
        return Status::NotFound;
    }
    out.created = out.modified = host_file_time(p);
    return Status::Ok;
}

Status ProductDir::list(const std::string& dir, std::vector<Entry>& out) const {
    out.clear();
    fs::path p;
    Status s = host_path(dir, p);
    if (s != Status::Ok) return s;
    Entry self;
    s = entry_of(p, "", self);
    if (s != Status::Ok) return s;
    if (!self.is_dir) return Status::NotADirectory;
    for (const std::string& name : card_names(p)) {
        Entry e;
        if (entry_of(p / name, name, e) == Status::Ok) out.push_back(e);
    }
    return Status::Ok;
}

Status ProductDir::stat(const std::string& path, Entry& out) const {
    fs::path p;
    const Status s = host_path(path, p);
    if (s != Status::Ok) return s;
    std::vector<std::string> names;
    split_path(path, names);
    return entry_of(p, names.empty() ? std::string() : names.back(), out);
}

Status ProductDir::read_file(const std::string& path, std::vector<uint8_t>& out) const {
    out.clear();
    Entry e;
    Status s = stat(path, e);
    if (s != Status::Ok) return s;
    if (e.is_dir) return Status::IsADirectory;
    fs::path p;
    host_path(path, p);
    std::FILE* f = rac1::platform::open_file(p, "rb");
    if (f == nullptr) return Status::Io;
    out.resize(e.size);
    const bool ok = e.size == 0 || std::fread(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    if (!ok) {
        out.clear();
        return Status::Io;
    }
    return Status::Ok;
}

Status ProductDir::write_file(const std::string& path, const std::vector<uint8_t>& data) {
    std::vector<std::string> names;
    if (!split_path(path, names)) return Status::BadName;
    if (!open_) return Status::NotFound;
    if (names.empty()) return Status::IsADirectory;
    std::string parent_path;
    for (std::size_t i = 0; i + 1 < names.size(); ++i) parent_path += names[i] + "/";
    Entry parent;
    Status s = stat(parent_path, parent);
    if (s != Status::Ok) return s;
    if (!parent.is_dir) return Status::NotADirectory;
    Entry e;
    if (stat(path, e) == Status::Ok && e.is_dir) return Status::IsADirectory;
    fs::path p;
    host_path(path, p);
    return rac1::platform::write_file_replace(p, data.data(), data.size()) ? Status::Ok : Status::Io;
}

Status ProductDir::make_dir(const std::string& path) {
    std::vector<std::string> names;
    if (!split_path(path, names)) return Status::BadName;
    if (!open_) return Status::NotFound;
    if (names.empty()) return Status::Exists;
    std::string parent_path;
    for (std::size_t i = 0; i + 1 < names.size(); ++i) parent_path += names[i] + "/";
    Entry parent, e;
    Status s = stat(parent_path, parent);
    if (s != Status::Ok) return s;
    if (!parent.is_dir) return Status::NotADirectory;
    if (stat(path, e) == Status::Ok) return Status::Exists;
    fs::path p;
    host_path(path, p);
    std::error_code ec;
    return fs::create_directory(p, ec) && !ec ? Status::Ok : Status::Io;
}

Status ProductDir::remove(const std::string& path) {
    std::vector<std::string> names;
    if (!split_path(path, names)) return Status::BadName;
    if (!open_) return Status::NotFound;
    if (names.empty()) return Status::NotEmpty;
    Entry e;
    const Status s = stat(path, e);
    if (s != Status::Ok) return s;
    fs::path p;
    host_path(path, p);
    std::error_code ec;
    if (e.is_dir && !fs::is_empty(p, ec)) return Status::NotEmpty;
    return fs::remove(p, ec) && !ec ? Status::Ok : Status::Io;
}

}  // namespace ps2_card
