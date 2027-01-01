// The frame's texture uploads known by their content (the Wii U's; the chain's reader, src/game/render/mrp_chain.cpp, in front of the GS's
// local memory). RAC1_WIIU_UPLOADS: 1 (the default), 0 the local memory itself, 2 (testing) both, compared.
//
// The game sends the GS the textures of its effects and its 2D again every frame, many to the same place by turns. The local memory
// (gs_memory.h) writes each one pixel by pixel where the GS would, and decodes a texture again whenever its bytes changed: most of the
// reading of a heavy frame (Hoven: 11 of its 18 ms). Here an upload is known by its bytes - a number a content -, the memory by which
// contents lie where (a number for each of its 64-byte columns), and a texture by the numbers it reads: one met before is the image it was.
// Nothing is written until something reads the memory itself: a texture not made from whole uploads, or the game's own transfers
// (settle), which then find it as the GS would hold it: the uploads still to write are kept in their order.
//
// The bytes themselves take longer to read than all of this: a menu sends 1 MB a frame, the same each time. A large upload that has been the same
// thirty times from the same place has one part in eight of its bytes read, another each time, and all of them again once that part is not what it
// was: a change 1 KB long is seen at once, a smaller one within eight frames. RAC1_WIIU_UPLOADS_STILL: 1 (the default), 0 every byte each time,
// 2 (testing) both, the changes seen late counted.
#ifndef RAC1_PORTS_WIIU_GS_UPLOADS_H
#define RAC1_PORTS_WIIU_GS_UPLOADS_H

#include <runtime/gs/gs_memory.h>
#include <runtime/gs/gs_types.h>

#include <cstdint>
#include <map>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rac1 {

class GsUploads {
public:
    GsUploads();
    using Image = std::shared_ptr<const gs::TexImage>;

    // orig: (host) a reading of a chain starts, its bytes at [lo, hi) until it ends
    void begin(const uint8_t* lo, const uint8_t* hi);
    void end();
    // as gs::LocalMemory's
    void transfer_start();
    void transfer_stop();
    void transfer_data(uint64_t bb, uint64_t pos, uint64_t rg, const uint8_t* p, uint32_t n);
    const Image& texture_at_kick(uint64_t tex0, uint64_t texa);
    Image picture_ct32(uint32_t bp, uint32_t bw, uint32_t w, uint32_t h);
    void undo_begin();
    void undo_restore();
    void undo_end();
    // orig: (host) the local memory made what the GS's would be, between readings: before anything else reads or writes it
    void settle();
    // orig: (host) a level change (after settle): the contents and the images forgotten
    void forget();

private:
    static constexpr uint32_t kUnits = (4u << 20) / 64;  // the memory's columns
    struct Shape;
    struct Content {  // the bytes of an upload to a shape
        uint64_t hash = 0;
        uint32_t id = 0;  // its columns' numbers from here, those it covers whole first
        uint32_t last = 0;
        Shape* shape = nullptr;
        std::vector<uint8_t> px;
    };
    static constexpr uint32_t kLanes = 8;
    struct Place {  // where the bytes of an upload of some shape come from, and what was there
        uint64_t from = 0;  // its pieces, by their addresses and sizes
        uint64_t hash = 0;
        uint32_t lanes[kLanes][2] = {};  // (the hash is made of these: each of every eighth 128 bytes)
        uint32_t same = 0;               // how many times in a row all of them were so
        uint32_t turn = 0, last = 0;
    };
    struct Shape {  // an upload's registers: where its pixels go
        uint32_t psm = 0, bp = 0, bw = 0, x = 0, y = 0, w = 0, h = 0;
        uint64_t bb = 0, pos = 0, rg = 0;
        uint32_t bytes = 0;  // of its pixels; 0: not one kept here
        std::vector<uint16_t> units, parts;  // the columns it covers whole, in part
        std::vector<uint32_t> at;            // where in it each of `units` is (x | y << 16; joined)
        int8_t joins = -1;                   // 0: not for `joined` (a column covered twice), -1: `at` still to make
        uint32_t lo = 0, hi = 0;
        int32_t pend = -1;  // its place among the uploads still to write
        std::vector<std::unique_ptr<Content>> contents;  // (the last met first)
        std::vector<Place> places;
    };
    struct Known {
        uint64_t sig = 0;
        uint32_t last = 0;
        Image img;
    };
    struct Texture {
        uint64_t tex0 = 0, texa = 0;
        std::vector<uint16_t> units;  // the columns it reads: its texels', then (from `clut`) its palette's
        uint32_t clut = 0;
        std::vector<uint16_t> rows, pal_rows;  // the same in the order of the pixels, row by row (joined)
        uint64_t stamp = 0, sig = 0;
        Image img;
        std::vector<Known> known;
    };
    struct Pend {
        Shape* s = nullptr;
        Content* c = nullptr;
        bool take = false;
    };
    struct Key {
        uint64_t a = 0, b = 0, c = 0;
        bool operator==(const Key& o) const { return a == o.a && b == o.b && c == o.c; }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const {
            uint64_t h = (k.a ^ k.a >> 32) * 0x9E3779B97F4A7C15ull ^ (k.b ^ k.b >> 29) * 0xC2B2AE3D27D4EB4Full ^ (k.c ^ k.c >> 31) * 0x165667B19E3779F9ull;
            return static_cast<size_t>(h ^ h >> 32);
        }
    };

    Shape& shape(uint64_t bb, uint64_t pos, uint64_t rg);
    uint64_t number(Shape& s);
    void lanes(uint32_t q[kLanes][2], int only) const;
    Content& content(Shape& s);
    void commit(Shape& s, Content& c);
    void straight();
    void set(uint32_t u, uint32_t id);
    void fresh();
    void apply(size_t i);
    void bring(const std::vector<uint16_t>& need);
    void write_all();
    Texture& texture(uint64_t tex0, uint64_t texa);
    uint64_t signature(const Texture& t) const;
    Image made(const Texture& t);
    Image joined(Texture& t);
    int32_t column_in(uint32_t u, const Content*& c);
    const uint32_t* memory_column(uint32_t u, uint32_t* buf) const;
    bool in_memory(uint32_t u) const { return ids_[u] - fresh_ < kUnits; }  // (its number is one of the last fresh(): nothing sent there since)
    static const uint32_t* column(uint32_t u, const Content& c, uint32_t i, uint32_t* buf);
    const Content* content_at(uint32_t id, const Content* last) const;
    void explain(const Texture& t) const;
    const Content* whole(const uint16_t* u, uint32_t n) const;
    void trim();
    void compare(const Texture& t);
    void report();

    int mode_ = 1;
    bool join_ = true;  // (RAC1_WIIU_UPLOADS_JOIN=0: `joined` never, the local memory's decode in its place, as before)
    gs::LocalMemory& mem_;
    std::vector<uint32_t> ids_;
    uint32_t fresh_ = 0, undo_fresh_ = 0;  // the first of the numbers the last fresh() gave
    uint32_t next_id_ = 1;
    uint64_t stamp_ = 1;  // counts the changes of ids_
    uint64_t gen_ = 0;    // the local memory's generation as left here
    bool dirty_ = false;  // (written past the numbers: all of them new before they are read)
    std::unordered_map<Key, std::unique_ptr<Shape>, KeyHash> shapes_;
    std::unordered_map<Key, std::unique_ptr<Texture>, KeyHash> textures_;
    std::map<uint32_t, Content*> by_id_;
    std::unordered_map<uint64_t, uint32_t> part_ids_;  // (a column's number before, the content's own) -> its number after
    std::unordered_map<uint32_t, uint32_t> part_top_;  // such a number -> the content's own on top of it
    std::vector<Pend> pend_;
    size_t live_ = 0;
    uint64_t images_ = 0;
    size_t content_bytes_ = 0, image_bytes_ = 0;
    uint32_t reading_ = 0;
    // the transfer under way
    bool open_ = false, through_ = false;  // `through_`: written into the local memory as it comes
    Shape* os_ = nullptr;
    uint32_t got_ = 0;
    int still_ = 1;
    std::vector<std::pair<const uint8_t*, uint32_t>> pieces_;
    std::vector<std::vector<uint8_t>> held_;  // (pieces not among the chain's bytes: copies)
    const uint8_t *lo_ = nullptr, *hi_ = nullptr;
    // a substitute's reading
    bool undo_ = false, was_open_ = false, was_through_ = false;
    std::vector<std::pair<uint16_t, uint32_t>> undo_ids_;
    std::vector<Pend> undo_pend_;
    gs::LocalMemory::TransferState undo_xfer_;  // (the shadow's)
    // the last textures asked for
    struct Quick {
        uint64_t tex0 = 0, texa = 0, stamp = 0;
        const Image* img = nullptr;
    };
    Quick quick_[32];
    std::vector<uint32_t> bits_;
    std::unique_ptr<gs::LocalMemory> shadow_;  // (testing: every upload written at once, as before)
    struct Stats {
        uint64_t uploads = 0, bytes = 0, fresh = 0, moved = 0, parts = 0, straight = 0, lookups = 0, quick = 0, same = 0, known = 0, direct = 0, joined = 0, decoded = 0, written = 0,
                 written_bytes = 0, settled = 0, outside = 0, compared = 0, bad = 0, still = 0, unread = 0, missed = 0;
    };
    Stats st_, st0_;
    uint32_t reported_ = 0;
};

}  // namespace rac1

#endif
