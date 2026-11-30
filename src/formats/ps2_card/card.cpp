#include <formats/ps2_card/card.h>

#include <platform/platform.h>

namespace ps2_card {

Time time_from_host(std::time_t t) {
    std::tm tm{};
    Time out;
    if (!rac1::platform::local_time(t, &tm)) return out;
    out.sec = static_cast<uint8_t>(tm.tm_sec > 59 ? 59 : tm.tm_sec);
    out.min = static_cast<uint8_t>(tm.tm_min);
    out.hour = static_cast<uint8_t>(tm.tm_hour);
    out.day = static_cast<uint8_t>(tm.tm_mday);
    out.month = static_cast<uint8_t>(tm.tm_mon + 1);
    out.year = static_cast<uint16_t>(tm.tm_year + 1900);
    return out;
}

Time time_now() { return time_from_host(std::time(nullptr)); }

const char* status_name(Status s) {
    switch (s) {
        case Status::Ok: return "ok";
        case Status::NotFound: return "not found";
        case Status::Exists: return "exists";
        case Status::NotEmpty: return "directory not empty";
        case Status::NoRoom: return "no room";
        case Status::BadName: return "bad name";
        case Status::NotADirectory: return "not a directory";
        case Status::IsADirectory: return "is a directory";
        case Status::Corrupt: return "corrupt card";
        case Status::Io: return "host i/o error";
    }
    return "?";
}

bool valid_name(const std::string& name) {
    if (name.empty() || name.size() > kMaxNameLength || name == "." || name == "..") return false;
    for (char c : name) {
        if (c == '/' || c == '\0') return false;
    }
    return true;
}

bool split_path(const std::string& path, std::vector<std::string>& names) {
    names.clear();
    std::size_t i = (!path.empty() && path[0] == '/') ? 1 : 0;
    while (i < path.size()) {
        std::size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        const std::string name = path.substr(i, j - i);
        if (!valid_name(name)) return false;
        names.push_back(name);
        i = j + 1;
    }
    return true;
}

}  // namespace ps2_card
