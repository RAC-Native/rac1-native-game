// A PS2 memory card's files, behind one interface with three kinds of card:
//   - CardImage (card_image.h): a raw card image, the 8 MB card's pages with their spare bytes, held in memory and
//     written back whole;
//   - ProductDir (product_dir.h): a host folder laid out as a card's root, one sub-folder per product directory
//     (`<folder>/<product directory>/<file>`);
//   - FolderCard (folder_card.h): an emulator's folder memory card, a host folder standing for a whole card with the
//     emulator's metadata files beside the directories.
// The library moves files: it never looks inside them and names no product.
//
// Paths are card paths: components separated by '/', a leading '/' allowed, "" (or "/") the root. A name is 1 to 31
// bytes, without '/', and neither "." nor "..". Names are compared byte for byte (case matters).
#ifndef RAC1_FORMATS_PS2_CARD_CARD_H
#define RAC1_FORMATS_PS2_CARD_CARD_H

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace ps2_card {

// A date and time as the card keeps them (a directory entry's 8 bytes: a zero byte, seconds, minutes, hours, day 1..31,
// month 1..12, the year as a u16).
struct Time {
    uint8_t sec = 0, min = 0, hour = 0, day = 1, month = 1;
    uint16_t year = 2000;
    bool operator==(const Time& o) const {
        return sec == o.sec && min == o.min && hour == o.hour && day == o.day && month == o.month && year == o.year;
    }
    bool operator!=(const Time& o) const { return !(*this == o); }
};
// The host's local time of `t` (the card keeps the local time of the machine that writes it).
Time time_from_host(std::time_t t);
Time time_now();

// A directory entry's mode bits.
constexpr uint16_t kModeRead = 0x0001, kModeWrite = 0x0002, kModeExecute = 0x0004, kModeProtected = 0x0008,
                   kModeFile = 0x0010, kModeDir = 0x0020, kModeExists = 0x8000;
// The modes the library gives what it creates: a file 0x8497, a directory 0x8427 (read, write, execute, the kind,
// bit 0x0400, bit 0x0080 for a file, exists).
constexpr uint16_t kModeNewFile = 0x8497, kModeNewDir = 0x8427;
constexpr std::size_t kMaxNameLength = 31;

enum class Status {
    Ok,
    NotFound,       // a path's component does not exist
    Exists,         // a directory made where something has the name
    NotEmpty,       // a directory removed that holds entries
    NoRoom,         // not enough free clusters (nothing was changed)
    BadName,        // a name or path not allowed (see above)
    NotADirectory,  // a path's component, or the directory listed, is a file
    IsADirectory,   // a file read or written where a directory has the name
    Corrupt,        // the card's own structures are inconsistent (a chain, a size, the superblock)
    Io,             // the host refused a read or a write
};
const char* status_name(Status s);

// One directory entry as listed.
struct Entry {
    std::string name;
    bool is_dir = false;
    uint32_t size = 0;  // a file's bytes; a directory's entry count (with its "." and "..")
    uint16_t mode = 0;
    Time created, modified;
};

class Card {
public:
    virtual ~Card() = default;

    // The entries of a directory, in the card's order, without "." and "..".
    virtual Status list(const std::string& dir, std::vector<Entry>& out) const = 0;
    // One entry ("" or "/": the root, as a directory named "").
    virtual Status stat(const std::string& path, Entry& out) const = 0;
    virtual Status read_file(const std::string& path, std::vector<uint8_t>& out) const = 0;
    // The file created, or replaced whole (its creation time and mode kept); its directory must exist. The directory's
    // modification time becomes the clock's.
    virtual Status write_file(const std::string& path, const std::vector<uint8_t>& data) = 0;
    // A directory made in an existing directory.
    virtual Status make_dir(const std::string& path) = 0;
    // A file, or an empty directory, removed.
    virtual Status remove(const std::string& path) = 0;

    // The times a card image writes: the host's clock (the default), or `t` from now on. A product directory keeps
    // the host's own file times.
    void set_clock(const Time& t) {
        fixed_clock_ = true;
        clock_ = t;
    }
    void use_host_clock() { fixed_clock_ = false; }

protected:
    Time now() const { return fixed_clock_ ? clock_ : time_now(); }

private:
    bool fixed_clock_ = false;
    Time clock_;
};

// A path split into its names; false when a name is not allowed.
bool split_path(const std::string& path, std::vector<std::string>& names);
bool valid_name(const std::string& name);

}  // namespace ps2_card

#endif
