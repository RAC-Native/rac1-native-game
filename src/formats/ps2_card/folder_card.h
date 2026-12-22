// An emulator's folder memory card: a host folder that stands for a whole 8 MB card. Each directory of the card's root
// is a sub-folder, each file a plain host file with the file's bytes (no FAT, no ECC: the emulator builds those when it
// loads the folder). Beside them, the emulator's own metadata files, all named `_pcsx2_...` and never card entries:
//   <folder>/_pcsx2_superblock   the card's first erase block without spare bytes (8,192 bytes: the superblock, then
//                                the rest of the block); the card is formatted when it is there whole with the
//                                superblock's magic ("Sony PS2 Memory Card Format ")
//   <dir>/_pcsx2_index           a YAML mapping: for each file of the directory, by its name, `order` (the files'
//                                order in the directory, ascending; a new file takes the highest + 1), `timeCreated`,
//                                `timeModified`; under `$ROOT`, the directory's own `timeCreated` and `timeModified`.
//                                Times are seconds since 1970-01-01 taken as UTC: the card's date fields read as a UTC
//                                date (no time zone is applied either way)
//   <dir>/_pcsx2_meta_directory  the directory's own 512-byte directory entry, only when its mode or name is not the
//                                default one (read here, never written)
//   <dir>/_pcsx2_meta/<file>     a file's own 512-byte entry, likewise (read here, never written)
// The emulator loads only directories from the root folder (files there are ignored) and orders a directory's files by
// their `order`, files without one first. This library therefore refuses a file in the root (BadName), names the
// emulator would change on the host (`\ % : | " < >`, a trailing '.' or ' ') and names starting with `_pcsx2_`; it
// writes the default modes only, so it never needs the two `_meta` files.
//
// Writes: a file goes to `<file>.tmp`, renamed over the old one; the directory's index is rewritten the same way after
// every create, replace and remove. A directory whose index cannot be read is listed in name order but not written
// (Corrupt). The room is counted as on a card image: a file takes its size in 1,024-byte clusters, a directory one
// cluster per two entries (its "." and ".." included), within the superblock's allocatable cluster count.
#ifndef RAC1_FORMATS_PS2_CARD_FOLDER_CARD_H
#define RAC1_FORMATS_PS2_CARD_FOLDER_CARD_H

#include <formats/ps2_card/card.h>
#include <formats/ps2_card/product_dir.h>

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace ps2_card {

class FolderCard : public Card {
public:
    static constexpr const char* kSuperblockFile = "_pcsx2_superblock";
    static constexpr const char* kIndexFile = "_pcsx2_index";
    static constexpr const char* kMetaDirectoryFile = "_pcsx2_meta_directory";
    static constexpr const char* kMetaFolder = "_pcsx2_meta";
    static constexpr const char* kReservedPrefix = "_pcsx2_";
    static constexpr std::size_t kSuperblockSize = 8192;

    // The folder card at `folder`: NotFound when there is no such folder, Corrupt when it is not formatted (no whole
    // superblock file with the format's magic).
    Status open(const std::filesystem::path& folder);
    // A new, formatted, empty card at `folder` (made when missing; NotEmpty when it holds anything): the superblock file
    // written (the same superblock a formatted card image has), then opened.
    Status format(const std::filesystem::path& folder);
    const std::filesystem::path& folder() const { return root_; }
    // Whether `folder` looks like a folder card (it holds a superblock file): a quick test, nothing is checked
    static bool looks_like(const std::filesystem::path& folder);

    // The clusters free for files and directories (as a card image counts them)
    uint32_t free_clusters() const;

    Status list(const std::string& dir, std::vector<Entry>& out) const override;
    Status stat(const std::string& path, Entry& out) const override;
    Status read_file(const std::string& path, std::vector<uint8_t>& out) const override;
    Status write_file(const std::string& path, const std::vector<uint8_t>& data) override;
    Status make_dir(const std::string& path) override;
    Status remove(const std::string& path) override;

    // A card date as seconds since 1970 (the date read as UTC), and back: the index's times
    static int64_t seconds_of(const Time& t);
    static Time time_of(int64_t seconds);
    // A name the emulator keeps as it is on the host (see above), and not one of its metadata names
    static bool host_safe_name(const std::string& name);

private:
    // One directory's index
    struct IndexFile {
        std::string name;
        bool has_order = false, has_created = false, has_modified = false;
        int64_t order = 0, created = 0, modified = 0;
    };
    struct Index {
        bool readable = true;  // false: the file is there but is not an index this library reads
        bool has_root_created = false, has_root_modified = false;
        int64_t root_created = 0, root_modified = 0;
        std::vector<IndexFile> files;
        IndexFile* find(const std::string& name);
        const IndexFile* find(const std::string& name) const;
    };
    static Index read_index(const std::filesystem::path& dir);
    static bool write_index(const std::filesystem::path& dir, const Index& index);

    Status names_of(const std::string& path, std::vector<std::string>& names) const;
    Status entry_of(const std::vector<std::string>& names, Entry& out) const;
    Status dir_entries(const std::filesystem::path& dir, bool root, std::vector<Entry>& out) const;
    std::filesystem::path host_of(const std::vector<std::string>& names) const;
    uint32_t used_clusters() const;
    // The parent's index after an entry changed: the file's times (when `file` is not empty) and the directory's
    // modification time set to the clock's; `removed` drops the file's line
    Status touch_index(const std::vector<std::string>& parent, const std::string& file, bool removed);

    std::filesystem::path root_;
    ProductDir files_;  // the files' bytes, through the plain host folder's code
    uint32_t capacity_ = 0;  // the allocatable clusters (the superblock's)
    bool open_ = false;
};

}  // namespace ps2_card

#endif
