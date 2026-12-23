// A raw PS2 memory card image (a `.ps2` file): the card's pages in order, each 512 data bytes followed by its 16 spare
// bytes (ecc.h); an image without spare bytes (512 bytes per page) is read and written the same way, without codes.
//
// The layout, little-endian:
//   page 0, the superblock
//     +0x00  char[28] "Sony PS2 Memory Card Format "      +0x1c  char[12] the format's version ("1.2.0.0")
//     +0x28  u16 page size (512)    +0x2a  u16 pages per cluster (2)    +0x2c  u16 pages per erase block (16)
//     +0x2e  u16 0xff00             +0x30  u32 clusters on the card (8192)
//     +0x34  u32 the allocatable area's first cluster (41)    +0x38  u32 its cluster count (8135)
//     +0x3c  u32 the root directory's first cluster, relative to the allocatable area (0)
//     +0x40  u32 the first backup erase block (1023)    +0x44  u32 the second (1022)
//     +0x50  u32[32] the indirect FAT clusters (8, then 0)    +0xd0  i32[32] the bad erase blocks (-1: none)
//     +0x150 u8 the card's type (2)    +0x151 u8 its flags (0x2b)
//   the indirect clusters: u32 entries, the clusters (absolute) holding the FAT, 0xffffffff where unused
//   the FAT: one u32 entry per cluster of the allocatable area, in that area's order: bit 31 set = in use, then the low
//     31 bits are the chain's next cluster (relative), 0x7fffffff the chain's end (0xffffffff in all); 0x7fffffff free
//   a directory: a chain of 512-byte entries; entry 0 is ".", entry 1 "..". The root's entry count is its "." entry's
//     size; a sub-directory's is the size of its entry in its parent (its own "." entry has size 0, its cluster field
//     the parent's first cluster and +0x14 its index in the parent).
//   a directory entry, 512 bytes
//     +0x00  u16 mode (card.h)    +0x04  u32 size (a file's bytes; a directory's entry count)
//     +0x08  8 bytes the creation time (card.h's Time)    +0x10  u32 the first cluster (relative)
//     +0x14  u32 (a "." entry: its directory's index in the parent; else 0)    +0x18  8 bytes the modification time
//     +0x20  u32 attributes (0)    +0x40  char[32] the name, zero-padded; every other byte 0
//   A removed entry keeps its bytes with the mode's bit 0x8000 cleared; a later entry reuses its place.
//
// The image is changed in memory and written back whole (save): never in place. A page the library writes gets its
// spare bytes' code; the bytes of a cluster beyond a file's end, or beyond a directory's last entry, are 0xff. Pages it
// does not change keep their bytes, data and spare alike; the superblock's cluster and the two backup erase blocks are
// never written on an image opened from a file.
#ifndef RAC1_FORMATS_PS2_CARD_CARD_IMAGE_H
#define RAC1_FORMATS_PS2_CARD_CARD_IMAGE_H

#include <formats/ps2_card/card.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ps2_card {

class CardImage : public Card {
public:
    // The geometry of the 8 MB card format() makes.
    static constexpr uint32_t kPageSize = 512, kSpareSize = 16, kPagesPerCluster = 2, kPagesPerBlock = 16;
    static constexpr uint32_t kClusters = 8192, kPages = kClusters * kPagesPerCluster;
    static constexpr std::size_t kImageSize = static_cast<std::size_t>(kPages) * (kPageSize + kSpareSize);  // 8,650,752
    static constexpr uint32_t kFatEnd = 0xffffffffu, kFatFree = 0x7fffffffu, kFatInUse = 0x80000000u;

    struct Geometry {
        uint32_t page_size = 0, pages_per_cluster = 0, pages_per_block = 0, clusters = 0;
        uint32_t alloc_first = 0, alloc_count = 0, root_cluster = 0;
        uint32_t backup_block1 = 0, backup_block2 = 0;
        bool spare = false;  // pages carry their 16 spare bytes
        uint32_t cluster_size() const { return page_size * pages_per_cluster; }
    };

    // The whole file read and checked (the superblock, the size, the FAT's place). Nothing is kept on a failure.
    Status open(const std::filesystem::path& path);
    Status open_bytes(std::vector<uint8_t> bytes);
    // A blank formatted 8 MB card with spare bytes: the superblock, the FAT, an empty root; every other page erased.
    Status format();
    // The image written to `path`.tmp; an existing `path` renamed to `path`.bak (an older .bak replaced); then the .tmp
    // renamed to `path`. On a failure `path` is left as it was.
    Status save(const std::filesystem::path& path) const;

    const std::vector<uint8_t>& bytes() const { return raw_; }
    const Geometry& geometry() const { return geo_; }
    // Free clusters in the allocatable area.
    uint32_t free_clusters() const;
    // The absolute clusters of a file's or directory's chain, in order (empty for an empty file). Status as stat's.
    Status clusters_of(const std::string& path, std::vector<uint32_t>& out) const;

    Status list(const std::string& dir, std::vector<Entry>& out) const override;
    Status stat(const std::string& path, Entry& out) const override;
    Status read_file(const std::string& path, std::vector<uint8_t>& out) const override;
    Status write_file(const std::string& path, const std::vector<uint8_t>& data) override;
    Status make_dir(const std::string& path) override;
    Status remove(const std::string& path) override;

private:
    // A directory: its first cluster (relative) and where its entry count and times live (the directory holding the
    // entry and the entry's index: the root's own "." entry, else its entry in the parent).
    struct Dir {
        uint32_t first = 0;
        uint32_t meta_dir = 0, meta_index = 0;
    };
    struct Found {
        Dir parent;
        uint32_t index = 0;  // in the parent
        std::vector<uint8_t> entry;
    };

    std::size_t page_offset(uint32_t page) const;
    uint32_t cluster_word(uint32_t abs, uint32_t index) const;
    void read_cluster(uint32_t abs, uint8_t* out) const;
    void write_cluster(uint32_t abs, const uint8_t* data);
    bool fat_get(uint32_t n, uint32_t& value) const;
    bool fat_set(uint32_t n, uint32_t value);
    bool chain(uint32_t first, std::vector<uint32_t>& out) const;  // relative clusters
    bool allocate(uint32_t count, std::vector<uint32_t>& out) const;  // the lowest free clusters (not yet marked)
    bool link(const std::vector<uint32_t>& clusters);                // marked in use, chained, the last the end
    bool release(const std::vector<uint32_t>& clusters);             // marked free
    bool read_entry(uint32_t dir_first, uint32_t index, std::vector<uint8_t>& out) const;
    bool write_entry(uint32_t dir_first, uint32_t index, const std::vector<uint8_t>& entry);
    bool dir_count(const Dir& d, uint32_t& count) const;
    Dir root_dir() const;
    Status find_dir(const std::vector<std::string>& names, std::size_t n, Dir& out) const;
    Status find(const std::vector<std::string>& names, Found& out) const;  // names non-empty
    Status find_slot(const Dir& d, uint32_t& index, bool& grows) const;
    Status add_entry(const Dir& d, uint32_t index, bool grows, const std::vector<uint8_t>& entry, uint32_t grow_cluster);
    bool touch(const Dir& d, int count_delta);  // the modification time set to the clock's, the count changed
    Status check() const;

    std::vector<uint8_t> raw_;
    Geometry geo_;
    uint32_t ifc_[32] = {};
};

}  // namespace ps2_card

#endif
