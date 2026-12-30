#include "wiiu_tour.h"

#include <game/ovl/cutscene.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/veldin_mobys.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace rac1 {
namespace {
struct Place {
    float x, y, z;
};
struct Tour {
    unsigned long long first = 0, every = 0;
    unsigned stops = 0;
    bool on = false, picked = false;
    std::vector<Place> places;
    size_t next = 0;
    unsigned long long due = 0;
    Place middle{};
};

float away(const Place& a, const Place& b) {
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x * x + y * y + z * z;
}

// (the crates' classes: 500 to 502, 505, 511)
void pick(Tour& t) {
    std::vector<Place> all;
    for (uint32_t m = lwu(OV(0x0015ffd8)); m <= lwu(OV(0x0015ffe0)) && lbu(m + 0x20) != 0xff; m += 0x100) {
        const int cls = lh(m + 0xa6);
        if (static_cast<int8_t>(lbu(m + 0x20)) < 0 || !((cls >= 500 && cls <= 502) || cls == 505 || cls == 511)) continue;
        all.push_back({lwc1(m + 0x10), lwc1(m + 0x14), lwc1(m + 0x18)});
    }
    for (const Place& p : all) t.middle.x += p.x, t.middle.y += p.y, t.middle.z += p.z;
    if (!all.empty()) t.middle = {t.middle.x / all.size(), t.middle.y / all.size(), t.middle.z / all.size()};
    std::vector<float> near(all.size(), 1e30f);
    Place from = t.middle;  // (the first: the farthest from their middle)
    while (t.places.size() < t.stops && !all.empty()) {
        size_t best = 0;
        for (size_t i = 0; i < all.size(); ++i) {
            near[i] = std::min(near[i], away(all[i], from));
            if (near[i] > near[best]) best = i;
        }
        if (near[best] < 4.0f) break;  // (within two metres of another stop: the level has no more)
        from = all[best];
        t.places.push_back(from);
    }
    std::printf("[tour] %zu crates, %zu stops of %llu frames from frame %llu\n", all.size(), t.places.size(), t.every, t.first);
}

// RAC1_WIIU_SCENES=<frame>:<s|h><n>[,<s|h><n>...]: from that frame the level's scene n (s) or the movie n of the scenes' table (h), each at
// the first frame of play after the one before, as the game's own mobys ask for them (Novalis's Infobot: s3,h3,s4)
void scenes_next(uint64_t frame) {
    static const char* next = std::getenv("RAC1_WIIU_SCENES");
    if (next == nullptr || *next == 0) return;
    static const uint64_t first = [] {
        const uint64_t f = std::strtoull(next, nullptr, 10);
        next = std::strchr(next, ':');
        if (next != nullptr) ++next;
        return f;
    }();
    if (next == nullptr || *next == 0 || frame < first) return;
    const char what = *next++;
    char* end = nullptr;
    const int n = static_cast<int>(std::strtol(next, &end, 10));
    next = end != nullptr && *end == ',' ? end + 1 : nullptr;
    std::printf("[tour] %s %d asked for at frame %llu\n", what == 's' ? "the scene" : "the movie", n, static_cast<unsigned long long>(frame));
    if (what == 's') cutscene_start(n);
    else movie_play(n);
}
}  // namespace
}  // namespace rac1

bool wiiu_tour_next(uint64_t frame, float at[4]) {
    using namespace rac1;
    scenes_next(frame);
    static Tour t = [] {
        Tour r;
        const char* e = std::getenv("RAC1_WIIU_TOUR");
        r.on = e != nullptr && std::sscanf(e, "%llu:%llu:%u", &r.first, &r.every, &r.stops) == 3 && r.every > 0;
        return r;
    }();
    if (!t.on || frame < t.first || frame < t.due) return false;
    if (!t.picked) pick(t), t.picked = true;
    if (t.next >= t.places.size()) {
        if (t.next == t.places.size()) std::printf("[tour] the end at frame %llu\n", static_cast<unsigned long long>(frame)), ++t.next;
        t.due = ~0ull;
        return false;
    }
    const Place& p = t.places[t.next++];
    const float dx = t.middle.x - p.x, dy = t.middle.y - p.y, d = std::max(std::hypot(dx, dy), 0.01f);
    at[0] = p.x + 1.5f * dx / d;
    at[1] = p.y + 1.5f * dy / d;
    at[2] = p.z + 1.0f;
    at[3] = std::atan2(dy, dx);
    t.due = frame + t.every;
    std::printf("[tour] stop %zu of %zu at frame %llu: %.1f %.1f %.1f\n", t.next, t.places.size(), static_cast<unsigned long long>(frame), at[0], at[1], at[2]);
    return true;
}
