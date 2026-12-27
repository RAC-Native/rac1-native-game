#pragma once
// src/game/enhance/mod_state.h - what a level mod's running code keeps outside the emulated memory, given to a machine that
// joins a session (or is repaired) with the memory itself (docs/multiplayer-mods.md, docs/sdk.md "Playing over the
// network"). The game's memory goes over as pages; the plugin's own variables (the ones it declares, sync_declare, ABI 21), its
// random numbers, the level's objects, the triggers and the services' state are host memory: without them the two machines
// compute different frames from the join's tick on.
//
// The block: a header (its version, the level mod's key), then each module's part, every field written little-endian one by
// one, every count with its limit. All or nothing: mod_state_check reads the whole block into copies and compares the
// counts, names and sizes with this machine's own; mod_state_put does the same again and only then changes anything. The
// layout always comes from this machine's level and plugin, never from the message.
//
// Only in a play whose machines all agreed the session rule "mod-state" (session_fix.h).
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

namespace rac1 {

// The machines of the play all have the same state of it: given with a transfer (net_play.cpp), and compared only then. Machines
// that fly to a level mod's level together have loaded it each with what its own past left in the plugins and in their
// counters: there the play's lead gives its own once, as soon as it can. False again at the load of a level without code of a
// mod, where a machine that joins is not given it
inline bool g_mod_state_shared = false;

constexpr uint32_t kModStateVersion = 2;  // (2: the spawn pool's and the placed objects' records go over)
constexpr size_t kModStateMax = 512 * 1024;
constexpr size_t kModStatePluginMax = 64 * 1024;  // a plugin's declared blocks (sync_declare)

// one description of a part's fields serves the writing and the reading: a(x), a.seq(vector, limit, f), a.same(value, what)
class ModStateOut {
public:
    static constexpr bool reading = false;
    std::vector<uint8_t> d;
    template <class T>
    void operator()(const T& v) {
        if constexpr (std::is_same_v<T, std::string>) {
            uint16_t n = static_cast<uint16_t>(v.size() < 0xffff ? v.size() : 0xffff);
            (*this)(n);
            d.insert(d.end(), v.begin(), v.begin() + n);
        } else if constexpr (std::is_array_v<T>) {
            for (const auto& x : v) (*this)(x);
        } else if constexpr (std::is_same_v<T, bool>) {
            d.push_back(v ? 1 : 0);
        } else if constexpr (std::is_same_v<T, float>) {
            uint32_t u;
            std::memcpy(&u, &v, 4);
            (*this)(u);
        } else {
            static_assert(std::is_integral_v<T>);
            const auto u = static_cast<uint64_t>(v);
            for (size_t i = 0; i < sizeof(T); ++i) d.push_back(static_cast<uint8_t>(u >> (8 * i)));
        }
    }
    template <size_t N>
    void operator()(const std::array<float, N>& v) { for (float x : v) (*this)(x); }
    template <class T, class F>
    void seq(std::vector<T>& v, size_t, F&& f) {
        (*this)(static_cast<uint32_t>(v.size()));
        for (T& x : v) f(x);
    }
    void raw(void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        d.insert(d.end(), b, b + n);
    }
    // a value both machines have already: written, and at the reading compared
    template <class T>
    void same(const T& v, const char*) { (*this)(v); }
    void need(bool, const char*) {}
    bool ok() const { return true; }
};

class ModStateIn {
public:
    static constexpr bool reading = true;
    ModStateIn(const uint8_t* p, size_t n) : p_(p), left_(n) {}
    template <class T>
    void operator()(T& v) {
        if constexpr (std::is_same_v<T, std::string>) {
            uint16_t n = 0;
            (*this)(n);
            if (const uint8_t* b = take(n)) v.assign(reinterpret_cast<const char*>(b), n);
        } else if constexpr (std::is_array_v<T>) {
            for (auto& x : v) (*this)(x);
        } else if constexpr (std::is_same_v<T, bool>) {
            const uint8_t* b = take(1);
            if (b != nullptr && *b > 1) need(false, "a flag");
            v = b != nullptr && *b == 1;
        } else if constexpr (std::is_same_v<T, float>) {
            uint32_t u = 0;
            (*this)(u);
            std::memcpy(&v, &u, 4);
        } else {
            static_assert(std::is_integral_v<T>);
            uint64_t u = 0;
            if (const uint8_t* b = take(sizeof(T)))
                for (size_t i = 0; i < sizeof(T); ++i) u |= static_cast<uint64_t>(b[i]) << (8 * i);
            v = static_cast<T>(u);
        }
    }
    template <size_t N>
    void operator()(std::array<float, N>& v) { for (float& x : v) (*this)(x); }
    template <class T, class F>
    void seq(std::vector<T>& v, size_t limit, F&& f) {
        uint32_t n = 0;
        (*this)(n);
        need(n <= limit && n <= left_, "a count past its limit");
        v.clear();
        if (!ok()) return;
        v.resize(n);
        for (T& x : v) {
            f(x);
            if (!ok()) return;
        }
    }
    void raw(void* p, size_t n) {
        if (const uint8_t* b = take(n)) std::memcpy(p, b, n);
    }
    template <class T>
    void same(const T& v, const char* what) {
        T w{};
        (*this)(w);
        need(!ok() || w == v, what);
    }
    void need(bool good, const char* what) {
        if (!good && why.empty()) why = what;
    }
    bool ok() const { return why.empty(); }
    size_t left() const { return left_; }
    std::string why;  // the first thing that did not match, "" none

private:
    const uint8_t* take(size_t n) {
        if (n > left_) need(false, "it ends early");
        if (!ok()) return nullptr;
        const uint8_t* b = p_;
        p_ += n;
        left_ -= n;
        return b;
    }
    const uint8_t* p_;
    size_t left_;
};

// FNV-1a of what two machines must have alike without it going over (a level's arrival records, the session heap's layout)
struct ModStateDigest {
    uint64_t h = 0xcbf29ce484222325ull;
    void bytes(const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    }
    void u32(uint32_t v) {
        const uint8_t b[4] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 24)};
        bytes(b, 4);
    }
    void str(const std::string& s) { u32(static_cast<uint32_t>(s.size())), bytes(s.data(), s.size()); }
};

// orig: (host) a level mod's level is running with mod code or level content of its own (its machines need each other's block)
bool mod_state_active();
// orig: (host) the state may go over, or be asked for, at this frame ("" yes; else what it waits for): the level started, its
// sections in and Ratchet in main, the plugins' derived data ready; for a machine that comes in (`fresh`) no class loaded for
// a wave either (it has none of them; a repair's machines all do)
const char* mod_state_wait(bool fresh);
// orig: (host) this machine's block ({} when none is needed, or when it is larger than kModStateMax: said in the log)
std::vector<uint8_t> mod_state_take();
// orig: (host) the block fits this machine: "" yes, else what does not. Changes nothing
std::string mod_state_check(const std::vector<uint8_t>& d);
// orig: (host) the block made this machine's state, all of it or nothing: "" done, else what did not fit
std::string mod_state_put(const std::vector<uint8_t>& d);
// orig: (host) the block's hash, 0 when none is needed (a part of the session's checksum)
uint64_t mod_state_hash();

// the modules' parts (mod_state_take's order): each with an archive, `commit` false for a check
template <class A> void mod_state_setpieces(A& a, bool commit);      // setpieces.cpp
template <class A> void mod_state_profiles(A& a, bool commit);       // class_profiles.cpp
template <class A> void mod_state_session_rt(A& a, bool commit);     // session_runtime.cpp
template <class A> void mod_state_sections(A& a, bool commit);       // sections.cpp
template <class A> void mod_state_hero_modes(A& a, bool commit);     // hero_modes.cpp
bool mod_state_heap_settled();                                       // session.cpp: nothing loaded for a wave, nothing about to be freed
bool mod_state_hero_home();                                          // hero_modes.cpp: the hero's code is the level's own, not a challenge's
bool mod_state_camera_free();                                        // setpieces.cpp
bool mod_state_sections_settled();                                   // sections.cpp
template <class A> void mod_state_paths(A& a, bool commit);          // leveldata.cpp
extern template void mod_state_paths(ModStateOut&, bool);
extern template void mod_state_paths(ModStateIn&, bool);
template <class A> void mod_state_heap(A& a, bool commit);           // session.cpp
extern template void mod_state_heap(ModStateOut&, bool);
extern template void mod_state_heap(ModStateIn&, bool);
extern template void mod_state_setpieces(ModStateOut&, bool);
extern template void mod_state_setpieces(ModStateIn&, bool);
extern template void mod_state_profiles(ModStateOut&, bool);
extern template void mod_state_profiles(ModStateIn&, bool);
extern template void mod_state_session_rt(ModStateOut&, bool);
extern template void mod_state_session_rt(ModStateIn&, bool);
extern template void mod_state_sections(ModStateOut&, bool);
extern template void mod_state_sections(ModStateIn&, bool);
extern template void mod_state_hero_modes(ModStateOut&, bool);
extern template void mod_state_hero_modes(ModStateIn&, bool);

// a moby's address as another machine names it: 0 none, or a record of the array (its first at `base`)
inline bool mod_state_moby_ok(uint32_t m, uint32_t base) { return m == 0 || (base != 0 && m >= base && (m - base) % 0x100 == 0 && m - base < 0x100u * 4096); }

}  // namespace rac1
