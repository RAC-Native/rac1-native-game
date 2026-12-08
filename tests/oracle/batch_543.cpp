// Oracle batch 543 (#150 stage 5, tasks C6a, C6b2): the collision's native results (src/game/collision/collision_state.h:
// the last hit and the moby hit list) against the EE decode of their flushed words - a host check at the boundary, no
// original code run. On the level after its first gameplay frame (the port's, as batches 530 and 540):
//  - state_queries: B543_N (100) queries of each kind around the hero and the level's mobys - segment_collide (flags 0, 2,
//    0x10, 1; a contact record now and then), sphere_collide, capsule_collide, sphere_mesh_collide, mobys_in_sphere (a contact
//    record now and then) - one after another on the same state (the level put back every 50 queries, then imported): no
//    query changes the hit's or the list's EE words; after each, a flush, and the EE words' decode equals the native state
//    field by field (the hit, the list's 0x80 words) and every accessor reads the decode's words
//  - state_import: 200 rounds of random words written into the hit's and the list's EE words from outside (as a load or a
//    generator does): coll_state_import() gives a native state equal to their decode, and the accessors read them
//  - state_setters_native: each setter writes the native field and no EE byte; a flush then writes the word(s) the original
//    stores, nothing else
//  - state_flush: the same kind of random queries (B543_N of each kind; their inputs drawn first): after each 50 and at the
//    end, a flush changes EE memory only inside the hit's and the list's words (all of EE memory and the scratchpad compared
//    with their copies from before it), their decode equals the native state, and a second flush changes nothing
//  - state_overflow: the list's entries past its 0x80 words (the contact ring's words) stored to EE memory, read back from
//    there, the state's list untouched, the terminator there counted once (a query listing more than 0x80 mobys is not
//    built: the store and the count are checked directly)
// Run: ORACLE_LEVEL=N build/tests/ovl_oracle --batch 543, N = 0 .. 18.

#include "ovl_oracle.h"

#include <game/collision/collision.h>
#include <game/collision/collision_state.h>
#include <game/ovl/ovl.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace rac1::oracle {

namespace {

bool selected(const char* name) {
    if (g_only_batch != 0 && g_only_batch != g_batch) return false;
    const char* only = std::getenv("ORACLE_ONLY");
    return only == nullptr || std::strcmp(only, name) == 0;
}
bool fail(const char* what, const std::string& why) {
    std::printf("%-26s FAIL: %s\n", what, why.c_str());
    ++g_fail;
    return false;
}
std::string hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%08x", v);
    return b;
}

// the level after its first gameplay frame (the port's), as batch 530's; the native state taken from it each time (the
// memory copy is a write that does not come through the collision module)
std::vector<uint8_t> g_snap, g_snap_spr;
void level() {
    uint8_t* ram = ee_get_ram_base();
    uint8_t* spr = hp<uint8_t>(0x70000000u);
    if (g_snap.empty()) {
        veldin_boot();
        level_setup_body(1, 0);
        w32(OV(0x0016c060), 0xf);
        w32(0x0013f2e8, 0xffffffffu);
        if (g_oracle_level == 14) w8(0x0013d3f0, 1);
        gameplay_frame();
        g_snap.assign(ram, ram + 0x02000000);
        g_snap_spr.assign(spr, spr + 0x4000);
    } else {
        std::memcpy(ram, g_snap.data(), g_snap.size());
        std::memcpy(spr, g_snap_spr.data(), g_snap_spr.size());
    }
    coll_state_import();
}

uint32_t r16(uint32_t a) { return ee_read<uint16_t>(a); }
uint32_t r32(uint32_t a) { return ee_read<uint32_t>(a); }
uint32_t first_moby() { return ee_read<uint32_t>(OV(0x0015ffd8)); }
uint32_t end_moby() { return ee_read<uint32_t>(OV(0x0015ffe0)); }
std::vector<uint32_t> live_mobys() {
    std::vector<uint32_t> v;
    for (uint32_t m = first_moby(); m < end_moby(); m += 0x100)
        if (ee_read<uint8_t>(m + 0x20) < 0xfe && ee_read<uint32_t>(m + 0x24) != 0) v.push_back(m);
    return v;
}
Vec4 around(const Vec4& at, float r0, float r1, float z0, float z1) {
    const float r = rf(r0, r1), a = rf(-3.1f, 3.1f);
    return Vec4{at.x + r * std::cos(a), at.y + r * std::sin(a), at.z + rf(z0, z1), at.w};
}
// 0x40 bytes for sphere_mesh_collide's position: the test area, or below the EE stack where the level's moby table covers
// it (Kalebo III), as batch 530's
uint32_t scratch() {
    if (end_moby() <= TEST_AREA || first_moby() >= TEST_AREA + TEST_AREA_SIZE) return TEST_AREA;
    return 0x01ffe000u;
}

uint32_t vw(const Vec4& v, int k) { return f2u(k == 0 ? v.x : k == 1 ? v.y : k == 2 ? v.z : v.w); }

// every accessor of the hit and the list, as words
std::vector<uint32_t> read_all() {
    std::vector<uint32_t> v;
    v.push_back(coll_hit_moby());
    v.push_back(coll_hit_flags());
    v.push_back(static_cast<uint32_t>(coll_hit_flags_signed()));
    for (const Vec4& x : {coll_hit_point(), coll_hit_pushed(), coll_hit_normal(), coll_hit_tri(0), coll_hit_tri(1), coll_hit_tri(2)})
        for (int k = 0; k < 4; ++k) v.push_back(vw(x, k));
    for (uint32_t k = 0; k < 3; ++k) v.push_back(f2u(coll_hit_point_lane(k)));
    for (uint32_t k = 0; k < 3; ++k) v.push_back(f2u(coll_hit_normal_lane(k)));
    const CollisionHit h = coll_hit();
    v.push_back(h.moby);
    v.push_back(h.flags);
    for (const Vec4& x : {h.point, h.pushed, h.normal, h.tri[0], h.tri[1], h.tri[2]})
        for (int k = 0; k < 4; ++k) v.push_back(vw(x, k));
    for (int i = 0; i < static_cast<int>(kCollHitListWords); ++i) v.push_back(coll_hit_list_at(i));
    v.push_back(static_cast<uint32_t>(coll_hit_list_count()));
    return v;
}

// the same words as read_all() reads them, taken from the EE words' decode `d` (the EE layout: +0x18 the moby, +0x1c the
// flags, +0x20 .. +0x7f the vectors, the list's words)
std::vector<uint32_t> words_of(const CollState& d) {
    std::vector<uint32_t> v;
    v.push_back(d.hit.moby);
    v.push_back(d.hit.flags);
    v.push_back(d.hit.flags);
    for (const Vec4& x : {d.hit.point, d.hit.pushed, d.hit.normal, d.hit.tri[0], d.hit.tri[1], d.hit.tri[2]})
        for (int k = 0; k < 4; ++k) v.push_back(vw(x, k));
    for (int k = 0; k < 3; ++k) v.push_back(vw(d.hit.point, k));
    for (int k = 0; k < 3; ++k) v.push_back(vw(d.hit.normal, k));
    v.push_back(d.hit.moby);
    v.push_back(d.hit.flags);
    for (const Vec4& x : {d.hit.point, d.hit.pushed, d.hit.normal, d.hit.tri[0], d.hit.tri[1], d.hit.tri[2]})
        for (int k = 0; k < 4; ++k) v.push_back(vw(x, k));
    uint32_t n = 0;
    while (n < kCollHitListWords && d.list[n] != 0) ++n;
    for (uint32_t i = 0; i < kCollHitListWords; ++i) v.push_back(d.list[i]);
    v.push_back(n);
    return v;
}

// the native state against the EE words' decode, and the accessors against the decode's words; "" when equal
std::string state_vs_ee() {
    CollState d;
    coll_state_decode_ee(d);
    const char* field = nullptr;
    if (!coll_state_same(g_coll_state, d, &field)) return std::string("the native state's ") + field + " differs from the EE words'";
    if (read_all() != words_of(d)) return "the accessors read other words than the EE words'";
    return "";
}

// the hit's 0x68 bytes and the list's 0x200 in EE memory
std::vector<uint8_t> coll_words() {
    const uint8_t* ram = ee_get_ram_base();
    const uint32_t hit_ee = OV(0x00173e58) & 0x01ffffffu, list_ee = OV(0x00177f00) & 0x01ffffffu;
    std::vector<uint8_t> w(ram + hit_ee, ram + hit_ee + 0x68);
    w.insert(w.end(), ram + list_ee, ram + list_ee + 0x200);
    return w;
}

void check_queries() {
    const char* name = "state_queries";
    if (!selected(name)) return;
    const int n = std::getenv("B543_N") != nullptr ? std::atoi(std::getenv("B543_N")) : 100;
    const uint32_t hero = r32(0x001413d0);
    const uint32_t S = scratch();
    uint32_t rec[9];
    int kinds[5] = {0, 0, 0, 0, 0}, hits[5] = {0, 0, 0, 0, 0}, listed = 0, bad = 0;
    std::string first;
    level();
    for (int k = 0; k < n * 5; ++k) {
        if (k % 50 == 0) level();
        const std::vector<uint32_t> ms = live_mobys();
        const uint32_t from_m = ms.empty() || coin() ? hero : ms[static_cast<size_t>(ri(0, static_cast<int>(ms.size()) - 1))];
        const int kind = k % 5;
        Vec4 at = around(ee_ref<Vec4>(from_m + 0x10), 0.0f, 3.0f, -0.5f, 2.0f);
        const uint32_t list = r32(OV(0x0015f618));
        if (kind == 3 && list >= 0x1000u && static_cast<int32_t>(r32(list)) > 0 && ri(0, 3) != 0) {  // near a mesh chunk (1/64 units)
            const uint32_t e = list + 0x10 + static_cast<uint32_t>(ri(0, static_cast<int32_t>(r32(list)) - 1)) * 0x10;
            const float rad = static_cast<float>(r16(e + 6)) / 64.0f;
            at = Vec4{static_cast<float>(r16(e)) / 64.0f + rf(-rad, rad), static_cast<float>(r16(e + 2)) / 64.0f + rf(-rad, rad),
                      static_cast<float>(r16(e + 4)) / 64.0f + rf(-rad, rad), 1.0f};
        }
        const uint32_t fl = ri(0, 3) != 0 ? 0u : (ri(0, 2) == 0 ? 2u : (coin() ? 0x10u : 1u));
        const uint32_t ignore = coin() ? from_m : 0u;
        const Vec4 to = around(at, 1.0f, ri(0, 3) == 0 ? 120.0f : 25.0f, -8.0f, 8.0f);
        const float r = rf(0.2f, kind == 3 ? 4.0f : (kind == 4 ? 8.0f : 2.5f)), h = rf(0.1f, 2.0f);
        for (uint32_t& w : rec) w = R();
        const uint32_t* with_rec = ri(0, 3) == 0 ? rec : nullptr;
        const std::vector<uint8_t> w0 = coll_words();
        int32_t got = 0;
        switch (kind) {
        case 0: got = segment_collide_v(at, to, fl, ignore, with_rec); break;
        case 1: got = sphere_collide_v(at, r, fl & ~0x10u, ignore); break;
        case 2: got = capsule_collide_v(at, r, h, fl & ~0x10u, ignore); break;
        case 3:
            ee_ref<Vec4>(S) = at;
            got = sphere_mesh_collide(S, r);
            break;
        default: got = mobys_in_sphere_v(at, r, coin() ? 0u : 2u, ignore, with_rec); break;
        }
        ++kinds[kind];
        hits[kind] += got != 0 ? 1 : 0;
        if (kind == 4) listed += got;
        std::string why;
        if (coll_words() != w0) why = "the query changed the hit's or the list's EE words";
        coll_state_flush();
        if (why.empty()) why = state_vs_ee();
        if (!why.empty() && bad++ == 0) first = "query " + std::to_string(k) + " (kind " + std::to_string(kind) + ", flags " + hex(fl) + "): " + why;
    }
    level();
    if (bad != 0) {
        fail(name, std::to_string(bad) + " of " + std::to_string(n * 5) + " queries left another state; first: " + first);
        return;
    }
    std::printf("%-26s ok: %d queries, no EE word changed by any, the native state equal to the flushed EE words' decode after each (segment %d / %d hits, sphere %d / %d, capsule %d / %d, "
                "mesh %d / %d, mobys_in_sphere %d / %d, %d mobys listed)\n",
                name, n * 5, kinds[0], hits[0], kinds[1], hits[1], kinds[2], hits[2], kinds[3], hits[3], kinds[4], hits[4], listed);
}

// random words into the hit's and the list's EE words (an outside writer: plain stores)
void scribble() {
    const uint32_t b = OV(0x00173e40);
    for (uint32_t o = 0x18; o < 0x80; o += 4) w32(b + o, coin() ? R() : (coin() ? 0u : f2u(rf(-500.0f, 500.0f))));
    const uint32_t l = OV(0x00177f00);
    const uint32_t n = static_cast<uint32_t>(ri(0, static_cast<int32_t>(kCollHitListWords)));
    for (uint32_t i = 0; i < kCollHitListWords; ++i) w32(l + i * 4, i < n ? R() : (i == n ? 0u : (coin() ? R() : 0u)));
}

void check_import() {
    const char* name = "state_import";
    if (!selected(name)) return;
    level();
    int stale = 0, bad = 0;
    std::string first;
    for (int k = 0; k < 200; ++k) {
        scribble();
        CollState d;
        coll_state_decode_ee(d);
        if (!coll_state_same(g_coll_state, d, nullptr)) ++stale;
        coll_state_import();
        const std::string why = state_vs_ee();
        if (!why.empty() && bad++ == 0) first = "round " + std::to_string(k) + ": " + why;
    }
    level();
    if (bad != 0) {
        fail(name, std::to_string(bad) + " of 200 rounds: " + first);
        return;
    }
    if (stale == 0) {
        fail(name, "no round left the native state behind the EE words before the import (the test tests nothing)");
        return;
    }
    std::printf("%-26s ok: 200 rounds of outside writes, the import equal to the EE words' decode (%d behind before it)\n", name, stale);
}

// the setter writes the field alone, no EE byte, and a flush then the word(s)
void check_setters() {
    const char* name = "state_setters_native";
    if (!selected(name)) return;
    level();
    int bad = 0, n = 0;
    std::string first;
    const uint32_t b = OV(0x00173e40);
    for (int k = 0; k < 50; ++k) {
        const uint8_t* ram = ee_get_ram_base();
        std::vector<uint8_t> before(ram, ram + 0x02000000);
        const Vec4 v{rf(-100.0f, 100.0f), rf(-100.0f, 100.0f), rf(-100.0f, 100.0f), u2f(R())};
        const float z = rf(-100.0f, 100.0f);
        const uint32_t m = R();
        const int which = k % 8;
        std::vector<std::pair<uint32_t, uint32_t>> expect;  // (EE address, word)
        auto vec_at = [&](uint32_t off) {
            for (uint32_t i = 0; i < 4; ++i) expect.push_back({b + off + i * 4, vw(v, static_cast<int>(i))});
        };
        switch (which) {
        case 0: coll_hit_set_moby(m); expect.push_back({b + 0x18, m}); break;
        case 1: coll_hit_set_normal(v); vec_at(0x40); break;
        case 2: coll_hit_set_point(v); vec_at(0x20); break;
        case 3: coll_hit_set_pushed(v); vec_at(0x30); break;
        case 4: coll_hit_set_point_z(z); expect.push_back({b + 0x28, f2u(z)}); break;
        case 5: coll_hit_set_pushed_z(z); expect.push_back({b + 0x38, f2u(z)}); break;
        case 6: coll_hit_clear_normal_z(); expect.push_back({b + 0x48, 0u}); break;
        default: coll_state_list_put(static_cast<uint32_t>(ri(0, 0x7f)), m); break;
        }
        ++n;
        std::string why;
        if (std::memcmp(before.data(), ram, before.size()) != 0) why = "an EE byte changed by the setter";
        coll_state_flush();
        if (why.empty()) why = state_vs_ee();
        for (const auto& [a, w] : expect)
            if (why.empty() && r32(a) != w) why = "the word at " + hex(a) + " is " + hex(r32(a)) + ", not " + hex(w);
        if (why.empty() && which != 7) {  // nothing else changed
            for (uint32_t a = 0; a < 0x02000000u && why.empty(); a += 4) {
                bool listed = false;
                for (const auto& e : expect) listed = listed || e.first == a;
                if (!listed && std::memcmp(&before[a], ram + a, 4) != 0) why = "the word at " + hex(a) + " changed too";
            }
        }
        if (!why.empty() && bad++ == 0) first = "setter " + std::to_string(which) + ": " + why;
    }
    level();
    if (bad != 0) {
        fail(name, std::to_string(bad) + " of " + std::to_string(n) + ": " + first);
        return;
    }
    std::printf("%-26s ok: %d setter calls in native, the native field written and no EE byte; the flush then the EE word(s), nothing else\n", name, n);
}

// one query's inputs (state_flush: drawn first)
struct Query {
    int kind = 0;
    Vec4 at{}, to{};
    uint32_t fl = 0, ignore = 0, ms_flags = 0;
    float r = 0.0f, h = 0.0f;
    bool with_rec = false;
    std::array<uint32_t, 9> rec{};
};

// the inputs of n * 5 queries as check_queries draws them, on the level (no query moves a moby: their places stay the level's)
std::vector<Query> draw_queries(int n) {
    std::vector<Query> qs;
    level();
    const uint32_t hero = r32(0x001413d0);
    const std::vector<uint32_t> ms = live_mobys();
    const uint32_t list = r32(OV(0x0015f618));
    for (int k = 0; k < n * 5; ++k) {
        Query q;
        const uint32_t from_m = ms.empty() || coin() ? hero : ms[static_cast<size_t>(ri(0, static_cast<int>(ms.size()) - 1))];
        q.kind = k % 5;
        q.at = around(ee_ref<Vec4>(from_m + 0x10), 0.0f, 3.0f, -0.5f, 2.0f);
        if (q.kind == 3 && list >= 0x1000u && static_cast<int32_t>(r32(list)) > 0 && ri(0, 3) != 0) {
            const uint32_t e = list + 0x10 + static_cast<uint32_t>(ri(0, static_cast<int32_t>(r32(list)) - 1)) * 0x10;
            const float rad = static_cast<float>(r16(e + 6)) / 64.0f;
            q.at = Vec4{static_cast<float>(r16(e)) / 64.0f + rf(-rad, rad), static_cast<float>(r16(e + 2)) / 64.0f + rf(-rad, rad),
                        static_cast<float>(r16(e + 4)) / 64.0f + rf(-rad, rad), 1.0f};
        }
        q.fl = ri(0, 3) != 0 ? 0u : (ri(0, 2) == 0 ? 2u : (coin() ? 0x10u : 1u));
        q.ignore = coin() ? from_m : 0u;
        q.to = around(q.at, 1.0f, ri(0, 3) == 0 ? 120.0f : 25.0f, -8.0f, 8.0f);
        q.r = rf(0.2f, q.kind == 3 ? 4.0f : (q.kind == 4 ? 8.0f : 2.5f));
        q.h = rf(0.1f, 2.0f);
        for (uint32_t& w : q.rec) w = R();
        q.with_rec = ri(0, 3) == 0;
        q.ms_flags = coin() ? 0u : 2u;
        qs.push_back(q);
    }
    return qs;
}

// a flush at this point: it changes EE memory only inside the hit's and the list's words, their decode is the native state,
// and a second flush changes nothing; "" when so
std::string flush_point() {
    const uint8_t* ram = ee_get_ram_base();
    const uint8_t* spr = hp<uint8_t>(0x70000000u);
    const std::vector<uint8_t> r0(ram, ram + 0x02000000), s0(spr, spr + 0x4000);
    coll_state_flush();
    const uint32_t hit_ee = OV(0x00173e58) & 0x01ffffffu, list_ee = OV(0x00177f00) & 0x01ffffffu;
    for (uint32_t a = 0; a < 0x02000000u; a += 4) {
        if ((a >= hit_ee && a < hit_ee + 0x68) || (a >= list_ee && a < list_ee + 0x200)) continue;
        if (std::memcmp(&r0[a], ram + a, 4) != 0) return "the flush changed the EE word at " + hex(a);
    }
    if (std::memcmp(s0.data(), spr, 0x4000) != 0) return "the flush changed the scratchpad";
    const std::string why = state_vs_ee();
    if (!why.empty()) return why;
    const std::vector<uint8_t> w = coll_words();
    coll_state_flush();
    if (coll_words() != w) return "a second flush changed the hit's or the list's EE words";
    return "";
}

void check_flush() {
    const char* name = "state_flush";
    if (!selected(name)) return;
    const int n = std::getenv("B543_N") != nullptr ? std::atoi(std::getenv("B543_N")) : 100;
    const std::vector<Query> qs = draw_queries(n);
    const uint32_t S = scratch();
    level();
    std::string why;
    int points = 0, hits = 0, changed = 0;
    for (size_t k = 0; k < qs.size() && why.empty(); ++k) {
        if (k % 50 == 0 && k != 0) {
            why = flush_point();
            ++points;
            const std::vector<uint8_t> w = coll_words();
            level();
            if (why.empty() && coll_words() != w) ++changed;  // (the level's words differ from the flushed state's: the flush wrote something)
        }
        if (!why.empty()) break;
        const Query& q = qs[k];
        int32_t got = 0;
        switch (q.kind) {
        case 0: got = segment_collide_v(q.at, q.to, q.fl, q.ignore, q.with_rec ? q.rec.data() : nullptr); break;
        case 1: got = sphere_collide_v(q.at, q.r, q.fl & ~0x10u, q.ignore); break;
        case 2: got = capsule_collide_v(q.at, q.r, q.h, q.fl & ~0x10u, q.ignore); break;
        case 3:
            ee_ref<Vec4>(S) = q.at;
            got = sphere_mesh_collide(S, q.r);
            break;
        default: got = mobys_in_sphere_v(q.at, q.r, q.ms_flags, q.ignore, q.with_rec ? q.rec.data() : nullptr); break;
        }
        hits += got != 0 ? 1 : 0;
    }
    if (why.empty()) {
        why = flush_point();
        ++points;
    }
    level();
    if (!why.empty()) {
        fail(name, why + " (flush point " + std::to_string(points) + ")");
        return;
    }
    if (changed == 0) {
        fail(name, "no flush wrote another word than the level's (the test tests nothing)");
        return;
    }
    std::printf("%-26s ok: %zu queries (%d hits), %d flush points: EE memory changed only in the hit's and the list's words, their decode the native state, "
                "a second flush a no-op (%d of the points wrote words of their own)\n", name, qs.size(), hits, points, changed);
}

void check_overflow() {
    const char* name = "state_overflow";
    if (!selected(name)) return;
    level();
    const uint32_t l = OV(0x00177f00);
    const CollState s0 = g_coll_state;
    std::vector<uint32_t> list0;
    for (uint32_t i = 0; i < kCollHitListWords; ++i) list0.push_back(r32(l + i * 4));
    const uint64_t o0 = coll_state_overflows();
    const uint32_t m = R() | 0x00100000u;
    std::string why;
    coll_state_list_put(0x80, m);
    if (coll_state_overflows() != o0) why = "an entry past the room counted as a query's overflow";
    coll_state_list_put(0x81, 0);
    if (why.empty() && coll_state_overflows() != o0 + 1) why = "the terminator past the room counted " + std::to_string(coll_state_overflows() - o0) + " times";
    if (why.empty() && (r32(l + 0x200) != m || r32(l + 0x204) != 0)) why = "the EE words past the room not stored";
    if (why.empty() && (coll_state_list_entry(0x80) != m || coll_hit_list_at(0x80) != m || coll_state_list_entry(0x81) != 0)) why = "the entries past the room not read from EE memory";
    if (why.empty() && !coll_state_same(g_coll_state, s0, nullptr)) why = "the state changed";
    for (uint32_t i = 0; i < kCollHitListWords && why.empty(); ++i)
        if (r32(l + i * 4) != list0[i]) why = "the list's EE word " + std::to_string(i) + " changed";
    level();
    if (!why.empty()) {
        fail(name, why);
        return;
    }
    std::printf("%-26s ok: the entries past the list's room stored to EE memory and read from there, the terminator counted once, the state untouched "
                "(a query listing more than 0x80 mobys not built)\n", name);
}

}  // namespace

void batch_543() {
    if (g_only_batch != 543) return;
    g_batch = 543;
    std::printf("batch 543: the collision's native results on level %d\n", g_oracle_level);
    check_queries();
    check_import();
    check_setters();
    check_flush();
    check_overflow();
}

}  // namespace rac1::oracle
