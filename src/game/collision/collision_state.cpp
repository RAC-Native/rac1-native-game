// The collision's results as native state (collision_state.h): the import, the flush and the writers.
#include <game/collision/collision_state.h>
#include <game/bridge/guard.h>

#include <cstdio>
#include <cstring>

namespace rac1 {

namespace {

uint64_t g_overflows = 0;

uint32_t vec_word(const Vec4& v, uint32_t lane) {
    switch (lane) {
    case 0: return f2u(v.x);
    case 1: return f2u(v.y);
    case 2: return f2u(v.z);
    default: return f2u(v.w);
    }
}
void set_vec_word(Vec4& v, uint32_t lane, uint32_t word) {
    switch (lane) {
    case 0: v.x = u2f(word); break;
    case 1: v.y = u2f(word); break;
    case 2: v.z = u2f(word); break;
    default: v.w = u2f(word); break;
    }
}
void put_vec(uint32_t a, const Vec4& v) {
    for (uint32_t k = 0; k < 4; ++k) sw(a + k * 4, vec_word(v, k));
}
Vec4 ee_vec(uint32_t a) { return Vec4{u2f(lwu(a)), u2f(lwu(a + 4)), u2f(lwu(a + 8)), u2f(lwu(a + 12))}; }
bool same_vec(const Vec4& a, const Vec4& b) {
    for (uint32_t k = 0; k < 4; ++k)
        if (vec_word(a, k) != vec_word(b, k)) return false;
    return true;
}
// the state's vector at block offset `off` (0x20, 0x30, 0x40)
Vec4& hit_vec_at(uint32_t off) {
    CollisionHit& h = g_coll_state.hit;
    return off == 0x20 ? h.point : off == 0x30 ? h.pushed : h.normal;
}

// the queries whose hit list ran past its room, printed at exit when there were any
struct OverflowReport {
    ~OverflowReport() {
        if (g_overflows == 0) return;
        std::printf("[coll-state] overflow: %llu queries listed 0x80 mobys or more (the entries past the list's room stored into the contact ring)\n",
                    static_cast<unsigned long long>(g_overflows));
        std::fflush(stdout);
    }
} g_overflow_report;

}  // namespace

CollState g_coll_state{};

// orig: (host) see collision_state.h
uint64_t coll_state_overflows() { return g_overflows; }

// orig: (host) see collision_state.h. Reads EE memory as the bridge (inside a BridgeScope: the guard counts it apart from the
// game's readers).
void coll_state_decode_ee(CollState& out) {
    const BridgeScope bridge;
    const uint32_t b = OV(0x00173e40);
    out.hit.moby = lwu(b + 0x18);
    out.hit.flags = lwu(b + 0x1c);
    out.hit.point = ee_vec(b + 0x20);
    out.hit.pushed = ee_vec(b + 0x30);
    out.hit.normal = ee_vec(b + 0x40);
    for (uint32_t k = 0; k < 3; ++k) out.hit.tri[k] = ee_vec(b + 0x50 + k * 0x10);
    const uint32_t l = OV(0x00177f00);
    for (uint32_t i = 0; i < kCollHitListWords; ++i) out.list[i] = lwu(l + i * 4);
}

// orig: (host) see collision_state.h
void coll_state_import() { coll_state_decode_ee(g_coll_state); }

// orig: (host) see collision_state.h. Writes EE memory as the bridge (inside a BridgeScope), through sw only (the bytes as the
// original's stores leave them on any host).
void coll_state_flush() {
    const BridgeScope bridge;
    const CollisionHit& h = g_coll_state.hit;
    const uint32_t b = OV(0x00173e40);
    sw(b + 0x18, h.moby);
    sw(b + 0x1c, h.flags);
    put_vec(b + 0x20, h.point);
    put_vec(b + 0x30, h.pushed);
    put_vec(b + 0x40, h.normal);
    for (uint32_t k = 0; k < 3; ++k) put_vec(b + 0x50 + k * 0x10, h.tri[k]);
    const uint32_t l = OV(0x00177f00);
    for (uint32_t i = 0; i < kCollHitListWords; ++i) sw(l + i * 4, g_coll_state.list[i]);
}

// orig: (host) see collision_state.h
void coll_state_ee_sync() { coll_state_flush(); }

// orig: (host) see collision_state.h
bool coll_state_same(const CollState& a, const CollState& b, const char** field) {
    const char* f = nullptr;
    if (a.hit.moby != b.hit.moby) f = "moby";
    else if (a.hit.flags != b.hit.flags) f = "flags";
    else if (!same_vec(a.hit.point, b.hit.point)) f = "point";
    else if (!same_vec(a.hit.pushed, b.hit.pushed)) f = "pushed";
    else if (!same_vec(a.hit.normal, b.hit.normal)) f = "normal";
    else if (!same_vec(a.hit.tri[0], b.hit.tri[0])) f = "tri0";
    else if (!same_vec(a.hit.tri[1], b.hit.tri[1])) f = "tri1";
    else if (!same_vec(a.hit.tri[2], b.hit.tri[2])) f = "tri2";
    else if (std::memcmp(a.list, b.list, sizeof a.list) != 0) f = "list";
    if (field != nullptr) *field = f;
    return f == nullptr;
}

// orig: (host) see collision_state.h
void coll_state_put_moby(uint32_t moby) { g_coll_state.hit.moby = moby; }

// orig: (host) see collision_state.h
void coll_state_put_vec(uint32_t off, const Vec4& v) { hit_vec_at(off) = v; }

// orig: (host) see collision_state.h
void coll_state_put_lane(uint32_t off, uint32_t lane, uint32_t word) { set_vec_word(hit_vec_at(off), lane, word); }

// orig: (host) see collision_state.h
void coll_state_list_put(uint32_t i, uint32_t moby) {
    if (i >= kCollHitListWords) {  // (past the list's room: the contact ring's words, EE memory)
        if (moby == 0) ++g_overflows;  // (the terminator: one per such query)
        sw(OV(0x00177f00) + i * 4, moby);
        return;
    }
    g_coll_state.list[i] = moby;
}

}  // namespace rac1
