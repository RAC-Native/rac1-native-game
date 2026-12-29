#include <game/collision/collision_layout.h>
#include <cstdio>
#include <vector>

namespace rac1 {
using math::vu::L3;
namespace {
// (host) RAC1_PERF_COLL_MESH (default off: about 2 us saved a use, a few uses a frame on the PC; 1 on, 2 on and the reuse printed
// every 5000 uses): a moby's collision mesh turned into the world by segment_collide_v (each vertex: the rows scaled, three VU0
// multiply-adds) is a function of the rows', the scale's bits and the vertex words alone: the result kept per moby with those bits
// and a copy of the words, and used again while all of them are the same (most mobys do not move; floor probes and sound lines
// test the same ones every frame) - the same values. The outcodes, which depend on the segment, are still made per call.
struct MeshCacheEntry {
    uint32_t m = 0, vbase = 0, nb = 0;
    uint32_t key[10] = {};
    std::vector<uint32_t> raw;
    std::vector<L3> w;
};
struct MeshCache {
    static constexpr uint32_t kN = 128;
    MeshCacheEntry e[kN];
};
int mesh_cache_mode() {
    static const int on = std::getenv("RAC1_PERF_COLL_MESH") != nullptr ? std::atoi(std::getenv("RAC1_PERF_COLL_MESH")) : 0;
    return on;
}
MeshCache& mesh_cache() {
    static thread_local MeshCache c{};
    return c;
}
}  // namespace

template <class Place, class Transform>
const L3* CollisionLayout::segment_vertices(uint32_t m, uint32_t vbase, uint32_t vbytes, const Place& pl, Transform transform) {
    const uint32_t nb = (vbytes + 0xf) & ~0xfu;   // the bytes the loop below reads (vbytes as a count > 0)
    if (mesh_cache_mode() != 0 && static_cast<int32_t>(vbytes) > 0 && nb <= 0x1000 && (vbase & 3) == 0) {
        const uint32_t key[10] = {std::bit_cast<uint32_t>(pl.r0.x), std::bit_cast<uint32_t>(pl.r0.y), std::bit_cast<uint32_t>(pl.r0.z), std::bit_cast<uint32_t>(pl.r1.x), std::bit_cast<uint32_t>(pl.r1.y), std::bit_cast<uint32_t>(pl.r1.z),
                                  std::bit_cast<uint32_t>(pl.r2.x), std::bit_cast<uint32_t>(pl.r2.y), std::bit_cast<uint32_t>(pl.r2.z), std::bit_cast<uint32_t>(pl.scale)};
        const void* rp = ee_ram_ptr_read(vbase);
        MeshCacheEntry& e = mesh_cache().e[(m >> 8) & (MeshCache::kN - 1)];
        static const bool stats = mesh_cache_mode() == 2;
        static thread_local uint32_t n_call = 0, n_miss = 0;
        if (stats && ++n_call % 5000 == 0) std::fprintf(stderr, "[meshcache] %u uses, %u made\n", n_call, n_miss);
        if (!(e.m == m && e.vbase == vbase && e.nb == nb && std::memcmp(e.key, key, sizeof key) == 0 &&
              std::memcmp(e.raw.data(), rp, nb) == 0)) {
            ++n_miss;
            e.m = m;
            e.vbase = vbase;
            e.nb = nb;
            std::memcpy(e.key, key, sizeof key);
            e.raw.resize(nb / 4);
            std::memcpy(e.raw.data(), rp, nb);
            e.w.resize(nb / 8);
            for (uint32_t i = 0; i < nb / 8; ++i) e.w[i] = transform(i);
        }
        return e.w.data();
    }
    return nullptr;
}


// orig: 0x001efc70
int32_t segment_collide_v(const Vec4& start, const Vec4& end, uint32_t flags, uint32_t ignore, const uint32_t* rec) {
    const SprScope spr_scope(SprScopeId::SegmentCollide);
    if (__builtin_expect(coll_jointless_on(), false)) coll_jointless_scan_level();
    const float a[] = {start.x, start.y, start.z}, b[] = {end.x, end.y, end.z};
    return Queries::segment(a, b, flags, ignore, rec);
}
// orig: 0x001efc70 (EE-address form)
int32_t segment_collide(uint32_t start, uint32_t end, uint32_t flags, uint32_t ignore, uint32_t rec) {
    return segment_collide_v(V(start), V(end), flags, ignore, rec != 0 ? static_cast<const uint32_t*>(ee_ram_ptr(rec)) : nullptr);
}

}  // namespace rac1
