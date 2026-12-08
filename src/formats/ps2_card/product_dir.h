// A host folder used as a card's root: `<folder>/<product directory>/<file>`, the layout of the host's own card folder.
// A card path maps to the host path below the folder (deeper directories as sub-folders). A file is written to
// `<file>.tmp` and renamed over the old one, never in place. The listing is in name order (a host folder keeps no
// order); a directory's size is its entry count with "." and ".." (as on a card); both times are the host file's
// modification time (the host keeps no portable creation time); the modes are the ones the library gives new entries.
// Host names a card cannot hold (longer than 31 bytes) are left out of the listing.
#ifndef RAC1_FORMATS_PS2_CARD_PRODUCT_DIR_H
#define RAC1_FORMATS_PS2_CARD_PRODUCT_DIR_H

#include <formats/ps2_card/card.h>

#include <filesystem>
#include <string>
#include <vector>

namespace ps2_card {

class ProductDir : public Card {
public:
    // The card's root: `folder` (it must exist: open answers NotFound otherwise, and the calls answer NotFound).
    Status open(const std::filesystem::path& folder);
    const std::filesystem::path& folder() const { return root_; }

    Status list(const std::string& dir, std::vector<Entry>& out) const override;
    Status stat(const std::string& path, Entry& out) const override;
    Status read_file(const std::string& path, std::vector<uint8_t>& out) const override;
    Status write_file(const std::string& path, const std::vector<uint8_t>& data) override;
    Status make_dir(const std::string& path) override;
    Status remove(const std::string& path) override;

private:
    Status host_path(const std::string& path, std::filesystem::path& out) const;
    Status entry_of(const std::filesystem::path& p, const std::string& name, Entry& out) const;

    std::filesystem::path root_;
    bool open_ = false;
};

}  // namespace ps2_card

#endif
