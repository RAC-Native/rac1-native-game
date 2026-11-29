// The level-data facade (stage 5, task L1): typed accessors over the engine's level-data objects - the paths, the volumes
// and the three lists of 0x80-byte shapes, the level cameras, the grind rails, the moby groups, and the camera-volume and zone
// grids. With RAC1_LD_READ=ee (the default) each accessor reads the same EE words the original code reads, through OV() (the
// played level's own overlay, the region tables, a session's view), with the original's widths: what a reader gets is bit for
// bit what it got from its own `lwu(OV(...))`. With RAC1_LD_READ=native the paths', volumes', shapes', cameras' and rails'
// lookups and counts take the same words from the current native registry's tables (level_registry.h: the base's, inside
// ld_enter .. ld_leave the imported class's level's, while a world section is current the world's), and read the EE word only
// for a word those tables do not hold (a miss, counted by accessor: level_read.h). The groups and the grids stay on EE here.
//
// Rules:
// - Nothing is cached here: the open engine's ld_enter / ld_leave (enhance/leveldata.cpp) swap these EE words around every
//   update of a moby of an imported class, and the world sections swap them per section, so every call reads them again (with
//   native: the current registry, which follows the same swaps).
// - Every accessor is inline (one or two reads; with native one call): the cameras, the rails and the volumes are read every
//   frame.
// - Each address literal sits inside its own OV() (region rule 1: region_maps.py check-levels sees it); a list chosen by
//   an argument is a switch of three literals, folded away when the argument is a constant.
// - The values are EE addresses (an entry, a record) and counts: the records' fields are read by the callers through the
//   typed read API (level_read.h: the EE words or, with RAC1_LD_READ=native, the native record behind the address) or, where
//   a reader is not converted yet, through the usual accessors (lw, lwc1, V() ...), never through a host pointer with an
//   assumed byte order.
// - Reading only: the writers (gameplay_load, the open engine's registries, the set pieces, the sections) stay as they are.
//
// The objects (Veldin's addresses, the same as enhance/leveldata.h's LD_*):
//   paths      a table of 176 path addresses at 0x1b04b0, the count at 0x160104, the paths' data block at 0x160108; a path
//              is its point count (a word), 12 bytes, then 16-byte points (x y z, the w lane a per-point value)
//   volumes    the 0x90-byte records (pointer 0x1600e4, count 0x1600e8: a matrix +0, the centre +0x30, the matrix to unit
//              space +0x40, the end caps' radius +0x80) and three lists of 0x80-byte shapes (the same layout without the
//              radius): boxes (0x1600ec / 0x1600f0), spheres (0x1600f4 / 0x1600f8), cylinders (0x1600fc / 0x160100)
//   cameras    the level cameras, 0x20 each (pointer 0x15ef50, count 0x15ef54); +0x1c the camera's data block
//   rails      the grind rails, 0x20 each (pointer 0x15f70c, count 0x15f710): centre +0, radius +0xc, path +0x10, loop +0x14
//   groups     112 words at 0x1ab840 (a group's list of moby indices), the count (one past the last) at 0x15fff4
//   grids      the camera-volume grid's address (*0x15ef80) and the zone grid's (*0x15f600)
#ifndef RAC1_GAME_LEVEL_LEVEL_DATA_H
#define RAC1_GAME_LEVEL_LEVEL_DATA_H

#include <game/level/level_read.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

#include <cstdint>

// `lvd`, not `ld`: rac1::ld() is the 64-bit load accessor (ovl_common.h).
namespace rac1::lvd {

// ---- paths

namespace table_detail {
// the table word of path slot `i` (TW_N: none, a slot outside the table's 176)
inline uint32_t path_slot(int32_t i) { return static_cast<uint32_t>(i) < TW_PATH_SLOTS ? TW_PATH + static_cast<uint32_t>(i) : static_cast<uint32_t>(TW_N); }
// a list's pointer and count words
inline uint32_t list_word(int list) { return list == 0 ? TW_BOXES : list == 1 ? TW_SPHERES : TW_CYLINDERS; }
}  // namespace table_detail

// orig: (host) the number of paths (0x160104)
inline int32_t path_count() {
    const uint32_t a = OV(0x00160104);
    return read_native() ? static_cast<int32_t>(read_table_word(TW_PATH_COUNT, a, ReadAcc::TABLE_PATH_COUNT)) : lw(a);
}
// orig: (host) the EE address of the paths' data block (0x160108)
inline uint32_t path_data() {
    const uint32_t a = OV(0x00160108);
    return read_native() ? read_table_word(TW_PATH_DATA, a, ReadAcc::TABLE_PATH_DATA) : lwu(a);
}
// orig: (host) the EE address of path `i` (the table 0x1b04b0; 0: none)
inline uint32_t path(int32_t i) {
    const uint32_t a = OV(0x001b04b0) + static_cast<uint32_t>(i) * 4;
    return read_native() ? read_table_word(table_detail::path_slot(i), a, ReadAcc::TABLE_PATH) : lwu(a);
}

// ---- volumes

// orig: (host) the number of 0x90-byte volume records (0x1600e8)
inline int32_t volume_count() {
    const uint32_t a = OV(0x001600e8);
    return read_native() ? static_cast<int32_t>(read_table_word(TW_VOLUME_COUNT, a, ReadAcc::TABLE_VOLUME_COUNT)) : lw(a);
}
// orig: (host) the EE address of the 0x90-byte volume record `i` (*0x1600e4)
inline uint32_t volume(int32_t i) {
    const uint32_t a = OV(0x001600e4);
    return (read_native() ? read_table_word(TW_VOLUMES, a, ReadAcc::TABLE_VOLUME) : lwu(a)) + static_cast<uint32_t>(i) * 0x90;
}

// The three lists of 0x80-byte shapes
enum BoxList : int { BOXES = 0, SPHERES = 1, CYLINDERS = 2 };
namespace table_detail {
inline uint32_t list_ptr_addr(BoxList list) {
    switch (list) {
    case BOXES: return OV(0x001600ec);
    case SPHERES: return OV(0x001600f4);
    default: return OV(0x001600fc);
    }
}
inline uint32_t list_ptr(BoxList list, ReadAcc acc) {
    const uint32_t a = list_ptr_addr(list);
    return read_native() ? read_table_word(list_word(list), a, acc) : lwu(a);
}
}  // namespace table_detail
// orig: (host) the number of shapes of list `list` (0x1600f0 / 0x1600f8 / 0x160100)
inline int32_t box_count(BoxList list) {
    uint32_t a;
    switch (list) {
    case BOXES: a = OV(0x001600f0); break;
    case SPHERES: a = OV(0x001600f8); break;
    default: a = OV(0x00160100); break;
    }
    return read_native() ? static_cast<int32_t>(read_table_word(table_detail::list_word(list) + 1, a, ReadAcc::TABLE_BOX_COUNT)) : lw(a);
}
// orig: (host) the EE address of the 0x80-byte shape `i` of list `list` (*0x1600ec / *0x1600f4 / *0x1600fc)
inline uint32_t box(BoxList list, int32_t i) { return table_detail::list_ptr(list, ReadAcc::TABLE_BOX) + static_cast<uint32_t>(i) * 0x80; }
// orig: (host) the EE address of list `list`'s first shape (*0x1600ec / *0x1600f4 / *0x1600fc), for a reader that keeps
// the list's base and adds 0x80 per shape itself
inline uint32_t box_list(BoxList list) { return table_detail::list_ptr(list, ReadAcc::TABLE_BOX_LIST); }

// ---- level cameras

// orig: (host) the number of level cameras (0x15ef54)
inline int32_t camera_count() {
    const uint32_t a = OV(0x0015ef54);
    return read_native() ? static_cast<int32_t>(read_table_word(TW_CAMERA_COUNT, a, ReadAcc::TABLE_CAMERA_COUNT)) : lw(a);
}
// orig: (host) the EE address of level camera `i`'s 0x20-byte entry (*0x15ef50)
inline uint32_t camera(int32_t i) {
    const uint32_t a = OV(0x0015ef50);
    return (read_native() ? read_table_word(TW_CAMERAS, a, ReadAcc::TABLE_CAMERA) : lwu(a)) + static_cast<uint32_t>(i) * 0x20;
}
// orig: (host) the EE address of level camera `i`'s data block (its entry's +0x1c, through the read API)
inline uint32_t camera_data(int32_t i) { return camera_data_of(camera(i)); }

// ---- grind rails

// orig: (host) the number of grind rails (0x15f710)
inline int32_t rail_count() {
    const uint32_t a = OV(0x0015f710);
    return read_native() ? static_cast<int32_t>(read_table_word(TW_RAIL_COUNT, a, ReadAcc::TABLE_RAIL_COUNT)) : lw(a);
}
// orig: (host) the EE address of rail `i`'s 0x20-byte record (*0x15f70c)
inline uint32_t rail(int32_t i) {
    const uint32_t a = OV(0x0015f70c);
    return (read_native() ? read_table_word(TW_RAILS, a, ReadAcc::TABLE_RAIL) : lwu(a)) + static_cast<uint32_t>(i) * 0x20;
}

// ---- moby groups (EE-backed until stage 7)

// orig: (host) the number of groups (0x15fff4: one past the last)
inline int32_t group_count() { return lw(OV(0x0015fff4)); }
// orig: (host) the EE address of group `i`'s list of moby indices (the table 0x1ab840; 0: none)
inline uint32_t group(int32_t i) { return lwu(OV(0x001ab840) + static_cast<uint32_t>(i) * 4); }

// ---- grids

// orig: (host) the EE address of the camera-volume grid (*0x15ef80: 64 x 64 cell offsets, then the cells' lists)
inline uint32_t cam_volume_grid() { return lwu(OV(0x0015ef80)); }
// orig: (host) the EE address of the zone grid (*0x15f600; 0: none)
inline uint32_t zone_grid() { return lwu(OV(0x0015f600)); }

// ---- a level's own tables (the code of one level reading its own level's paths and shapes)
// The accessors above read the loaded level's tables (in a session: the session's, which hold an imported level's only while
// one of its mobys is updated). A level's own code names its own level's tables: in a session that imports that level (its
// context, enhance/context.h, and its registry, enhance/leveldata.h) they are the registry's copy, as the level's own address
// sites (L<n>_ADDR) see them through the context's view; otherwise (the level is the loaded one, or no session imports it)
// they are the loaded level's, the accessors above. The handles are EE addresses as above. With RAC1_LD_READ=native a level's
// own copy answers from that level's registry's tables (a view no registry holds, the twin's own path table: read from EE, a
// miss).
enum class LevelTable : uint8_t { PATHS, BOXES, SPHERES, CYLINDERS };
// orig: (host) the EE address of level `level`'s own copy of the engine's table `t` (the path table's first entry, a shape
// list's pointer word) when a session imports that level and it is not the loaded one; 0 when its tables are the loaded
// level's (level_read.cpp)
uint32_t level_own_table(int level, LevelTable t);

// Level `level`'s own view of the tables: `lvd::of_level(level).path(i)`
struct LevelView {
    int level;
    // orig: (host) the EE address of path `i` of the level's own path table (0: none)
    uint32_t path(int32_t i) const {
        const uint32_t t = level_own_table(level, LevelTable::PATHS);
        if (t == 0) return lvd::path(i);
        const uint32_t a = t + static_cast<uint32_t>(i) * 4;
        return read_native() ? read_level_table_word(level, table_detail::path_slot(i), a, ReadAcc::TABLE_OF_LEVEL_PATH) : lwu(a);
    }
    // orig: (host) the EE address of the level's own list `list`'s first shape
    uint32_t box_list(BoxList list) const {
        const LevelTable t = list == BOXES ? LevelTable::BOXES : list == SPHERES ? LevelTable::SPHERES : LevelTable::CYLINDERS;
        const uint32_t a = level_own_table(level, t);
        if (a == 0) return lvd::box_list(list);
        return read_native() ? read_level_table_word(level, table_detail::list_word(list), a, ReadAcc::TABLE_OF_LEVEL_BOX_LIST) : lwu(a);
    }
    // orig: (host) the EE address of the 0x80-byte shape `i` of the level's own list `list`
    uint32_t box(BoxList list, int32_t i) const { return box_list(list) + static_cast<uint32_t>(i) * 0x80; }
};
// orig: (host) level `level`'s own view of the tables
inline LevelView of_level(int level) { return LevelView{level}; }

}  // namespace rac1::lvd

#endif
