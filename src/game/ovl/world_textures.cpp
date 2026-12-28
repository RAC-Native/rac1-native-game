// Select the texture mips used by the world passes, upload them, and patch the queued draw records.
#include <game/ovl/world_cull.h>

#include <game/ovl/texture_upload.h>
#include <game/ovl/world_cull_hand.h>

#include <cstdint>
#include <limits>

namespace rac1 {
namespace {

constexpr uint32_t terrain_flags = SPR_BASE + 0x3c00;
constexpr uint32_t terrain_slots = SPR_BASE + 0x2000;
constexpr uint32_t terrain_capacity = 192;

// The near list holds runs of bounding spheres. The camera, view rotation, frustum slopes and
// radius scales are still in VU0 from the terrain cull. Use the same signed-zero tests as that pass.
template <class Registers>
struct TextureVisibility {
    Registers u;
    // The packed depth tests read two lanes at a time. Their upper halves survive in the
    // temporaries that carry the next sphere's radius and mip distance back to VU0.
    uint64_t radius_high = 0;
    uint64_t distance_high = 0;

    uint64_t halves(int reg, int first) const {
        return u.word(reg, first) | (static_cast<uint64_t>(u.word(reg, first + 1)) << 32);
    }

    void sphere(uint32_t address) {
        using namespace vu0l;
        constexpr int center = 1, view = 2, extent = 3, depth = 4, limit = 5, margin = 6;
        constexpr int distance = 10, halfway = 11, half = 22, slope = 24, scale = 26, camera = 28;
        const uint32_t flag = terrain_flags + lbu(address + 15);
        u.interlock();
        u.sub(view, center, camera, XYZ);
        u.set_words(extent, lhu(address + 12), 0, static_cast<uint32_t>(radius_high), static_cast<uint32_t>(radius_high >> 32));
        u.itof(extent, extent, X, 1.0f);
        u.rotate(view, 29, 30, 31, view, XYZ);
        if (lbu(flag) & 0x80) return;  // already using both mips

        // Intersect the sphere's depth interval with the mip range, then test both side planes.
        u.subbc(extent, 0, u.lane(extent, 0), Y);
        u.set_words(distance, 0, lbu(address + 14) << 7, static_cast<uint32_t>(distance_high), static_cast<uint32_t>(distance_high >> 32));
        u.mulbc(margin, scale, u.lane(extent, 0), XY);
        u.itof(distance, distance, Y, 1.0f);
        u.addbc(depth, extent, u.lane(view, 2), XY);
        u.mulbc(limit, slope, u.lane(view, 2), XY);
        u.abs(view, view, XY);
        u.mulbc(halfway, distance, u.lane(half, 0), Y);
        u.sub(extent, depth, distance, XY);
        u.sub(view, view, margin, XY);
        u.sub(depth, depth, halfway, Y);
        u.sub(view, limit, view, XY);

        distance_high = halves(extent, 2);
        if (u.negative(extent, 0) || !u.negative(extent, 1)) return;
        distance_high = halves(view, 2);
        radius_high = halves(depth, 2);
        if (u.negative(view, 0) || u.negative(view, 1)) return;
        sb(flag, static_cast<int64_t>(halves(depth, 0)) > 0 ? 1 : 0xff);
    }

    void select() {
        u.set_words(22, f2u(0.5f), 0, 0, 0);
        for (uint32_t i = 0; i < terrain_capacity; i += 4) sw(terrain_flags + i, 0);
        for (uint32_t run = SPR_BASE + 0x3400; lwu(run); run += 8) {
            uint32_t p = lwu(run);
            const uint32_t end = p + 16 * lwu(run + 4);
            // The one-past-end load is visible to the next VU0 user, even for an empty run.
            world_hand::ram_load_vf(u, 1, p);
            while (p != end) {
                sphere(p);
                p += 16;
                world_hand::ram_load_vf(u, 1, p);
            }
        }
    }
};

struct ClassTextures {
    uint32_t depths, flags;                    // scratchpad
    uint32_t distances, queue, lists;          // class data and frame queue
    uint32_t class_count, texture_count;
    uint32_t descriptors, slots;

    uint32_t upload(uint32_t vram) const {
        const uint32_t packet = lwu(OV(0x001611c0u));
        for (uint32_t i = 0; i < 256; i += 4) sw(flags + i, 0);
        uint32_t next = queue;
        for (uint32_t i = 0; i < class_count; ++i) {
            const uint32_t depth = lwu(depths + 4 * i);
            if (depth == std::numeric_limits<int32_t>::max()) continue;
            const uint32_t threshold = lwu(distances + 4 * i);
            if (static_cast<int32_t>(2 * threshold - depth) <= 0) continue;
            sw(next, i);
            next += 4;
            const uint32_t required = static_cast<int32_t>(threshold - depth) > 0 ? 3 : 1;
            for (uint32_t p = lists + 16 * i; lbu(p) != 0xff; ++p) {
                const uint32_t flag = flags + lbu(p);
                sb(flag, lbu(flag) | required);
            }
        }
        sw(next, ~0u);
        return texture_upload::upload(vram, packet, lwu(texture_count), flags, descriptors, slots, texture_upload::Slots::ClearOnVisit);
    }
};

// A zero slot preserves the address already embedded in this record. Nonzero addresses
// replace the 14-bit GS block field, with the halfword sign extension retained.
void patch_mip(uint32_t field, uint32_t slot) {
    const int32_t block = lh(slot);
    if (block) sw(field, (lwu(field) & ~0x3fffu) | static_cast<uint32_t>(block));
}

struct Records {
    uint32_t stride, texture_id, large, small;
    void patch(uint32_t table, uint32_t record) const {
        const uint32_t slot = table + 4 * lbu(record + texture_id);
        patch_mip(record + large, slot);
        patch_mip(record + small, slot + 2);
    }
};

template <class Visit>
void queued_classes(uint32_t queue, uint32_t classes, Visit visit) {
    for (; lw(queue) >= 0; queue += 4) visit(lwu(classes + 4 * lwu(queue)));
}

}  // namespace

// orig: 0x00294f90
void world_tfrag_visible_textures() {
    world_hand::run_pass<TextureVisibility>([](auto& visibility) { visibility.select(); });
}

// orig: 0x00295100
uint32_t world_tfrag_texture_packets(uint32_t vram) {
    constexpr uint32_t bytes = 4 * terrain_capacity;
    for (uint32_t i = 0; i < bytes; i += 4) sw(terrain_slots + i, 0);
    const uint32_t next = texture_upload::upload(vram, lwu(OV(0x001611c0u)), lwu(OV(0x00160f54u)), terrain_flags,
                                                 OV(0x001c4a00u), terrain_slots, texture_upload::Slots::Cleared);
    world_hand::dma_from_spr(OV(0x001c4d00u), terrain_slots - SPR_BASE, bytes / 16);
    return next;
}

// orig: 0x00297478
uint32_t world_tie_texture_packets(uint32_t vram) {
    const ClassTextures ties{SPR_BASE + 0x3200, SPR_BASE + 0x3e00, OV(0x001c6f00u), OV(0x001c7100u), OV(0x001c7700u),
                             lwu(OV(0x00160fbcu)), OV(0x00160fd4u), OV(0x001c6700u), OV(0x001c6b00u)};
    return ties.upload(vram);
}

// orig: 0x00288658
uint32_t world_shrub_texture_packets(uint32_t vram) {
    const ClassTextures shrubs{SPR_BASE + 0x3100, SPR_BASE + 0x3600, OV(0x001bcdb0u), OV(0x001bceb0u), OV(0x001bd3b0u),
                               lwu(OV(0x0016048cu)), OV(0x001604acu), OV(0x001bc5b0u), OV(0x001bc9b0u)};
    return shrubs.upload(vram);
}

// orig: 0x002941a0
void world_tfrag_end() {
    constexpr Records terrain{0x50, 0x23, 0, 0x30};
    for (uint32_t run = OV(0x001c5000u); lwu(run); run += 8) {
        const int32_t count = lw(run + 4);
        uint32_t record = lwu(run);
        for (int32_t i = 0; i < count; ++i, record += terrain.stride) terrain.patch(OV(0x001c4d00u), record);
    }
}

// orig: 0x00295b38
void world_tie_end() {
    queued_classes(OV(0x001c7100u), OV(0x001c5800u), [](uint32_t cls) {
        constexpr Records ties{0x50, 0x33, 0, 0x20};
        uint32_t record = lwu(cls + 0x2c);
        for (uint32_t i = 0; i < lbu(cls + 0x23); ++i, record += ties.stride) ties.patch(OV(0x001c6b00u), record);
    });
}

// orig: 0x00286d58
void world_shrub_end() {
    queued_classes(OV(0x001bceb0u), OV(0x001bc030u), [](uint32_t cls) {
        constexpr Records shrubs{0x40, 0x13, 0x30, 0x20};
        for (int32_t i = 0; i < lh(cls + 0x28); ++i) {
            const uint32_t header = lwu(cls + 0x40 + 8 * i) + 0x10;
            uint32_t record = header + 16 * (1 + lwu(header + 4));
            for (int32_t j = 0; j < lw(header); ++j, record += shrubs.stride) shrubs.patch(OV(0x001bc9b0u), record);
        }
    });
}

}  // namespace rac1
