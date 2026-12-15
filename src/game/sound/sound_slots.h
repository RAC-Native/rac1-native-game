#ifndef RAC1_GAME_SOUND_SOUND_SLOTS_H
#define RAC1_GAME_SOUND_SOUND_SLOTS_H
// The game's sound state: the listener, reverb and group words (`SoundState`, 0x70 bytes) followed by the 30 sound slots
// (`SoundSlot`, 0x70 bytes each), one block of 0xd90 bytes (`SoundBlock`, the original's layout). `sound_view()` reads and
// writes its fields by name.
//
// The view holds no address in its interface: a slot is reached by its index (`sound_view().slots[i].state`), a state word
// by its name (`sound_view().reverb_changes`). Where the block's bytes live is known only to the implementation below:
//   ee      (the default) EE memory at the original's address; every read and write is the original's, through the same EE
//           accessor (a byte through lbu / sb, a halfword through lh / lhu / sh, a word through lw / lwu / sw, a float
//           through lwc1 / swc1, a doubleword through sd, a vector through V() or lq_sq);
//   native  RAC1_SOUND_STATE=native: a host copy of the block (sound_state.cpp); the EE bytes are written from it only by
//           sound_state_flush() where a tool looks at EE memory, and read into it by sound_state_import() /
//           sound_state_ee_written() where something writes them from outside (sound_state.h lists the places).
//   sound_view().slots[i].state           the field's value, read now (operator T); .as<U>() reads the same bytes as U
//   sound_view().slots[i].state = v       the field written (v converted as the EE store converts it); .set_as<U>(v)
//   sound_view().slots[i].pos.ref()       a vector's host reference (V() in ee, the host copy's in native)
//   sound_view().slots[i].blocked[j]      an element of an array, j at run time
//   sound_view().slots[i].ee_addr()       the slot's EE address: the token the sound driver's replies carry (not a place
//                                         to read: in native the EE bytes are stale between flushes)
// The slot index runs -1 .. 29 as the original's arithmetic allows: slot -1 is the state block (the original reads and
// writes it so when a level's emitter has no slot). Any other index, or an EE address outside the block, reaches EE memory
// in both modes (counted in native).
// A field object is not copied: `auto x = sound_view().volume` does not compile (a copy would read later); read into a
// value of the field's type instead.
//
// Names: from the comments of sound.cpp, ovl_26_2a.cpp's sound_start and their users; a field named by its offset has a
// role nobody has described yet. The moby a slot follows (+0x18) is a plain word: an EE moby address (mobys stay in EE
// memory); the sound's definition (+0x8) is an EE address of the level's or a class's sound table.
#include <game/math/vecmath.h>
#include <game/ovl/ovl_common.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace rac1 {

int32_t bytes_sum(uint32_t p, int32_t n);  // vecmath.cpp

// One sound slot, 0x70 bytes.
struct SoundSlot {
    uint32_t handle;       // +0x00 the sound driver's handle (0 none, -1 while a command is out)
    uint8_t state;         // +0x04 the state: 7 to start, 1 started, 2 playing, 4 to stop, 6 stopping, 0 free
    uint8_t flags;         // +0x05 the start's flags (1 no pan, 4 a loop, 0x10 no distance volume, 0x20 no Doppler, 8 its moby not followed, 0x40 an offset in its moby's frame)
    uint8_t pad_06[0x2];
    uint32_t def;          // +0x08 the sound's definition (+0x18 unique, +0x19 flags, +0x1a the sound, +0x1c the bank)
    uint16_t sound;        // +0x0c the sound's number (the definition's +0x1a)
    int16_t index;         // +0x0e the index in the table it was started from (-1 none)
    int32_t volume;        // +0x10 the volume (0x400 full)
    int32_t pitch_bend;    // +0x14 the pitch bend (picked in the definition's range +0x10 .. +0x14)
    uint32_t moby;         // +0x18 the moby it follows (an EE moby address; 0 none)
    uint32_t emitter;      // +0x1c the level emitter that plays it (an EE record address; 0 none)
    Vec4 pos;              // +0x20 the position
    Vec4 offset;           // +0x30 the offset in its moby's frame (flag 0x40)
    uint32_t ring_index;   // +0x40 the occlusion ring's index (0 .. 35)
    uint8_t blocked[0x24]; // +0x44 the occlusion ring: one byte a line, set when the line to the listener is blocked
    uint8_t pad_68[0x8];
};
static_assert(sizeof(SoundSlot) == 0x70);
static_assert(offsetof(SoundSlot, handle) == 0x0);
static_assert(offsetof(SoundSlot, state) == 0x4);
static_assert(offsetof(SoundSlot, flags) == 0x5);
static_assert(offsetof(SoundSlot, def) == 0x8);
static_assert(offsetof(SoundSlot, sound) == 0xc);
static_assert(offsetof(SoundSlot, index) == 0xe);
static_assert(offsetof(SoundSlot, volume) == 0x10);
static_assert(offsetof(SoundSlot, pitch_bend) == 0x14);
static_assert(offsetof(SoundSlot, moby) == 0x18);
static_assert(offsetof(SoundSlot, emitter) == 0x1c);
static_assert(offsetof(SoundSlot, pos) == 0x20);
static_assert(offsetof(SoundSlot, offset) == 0x30);
static_assert(offsetof(SoundSlot, ring_index) == 0x40);
static_assert(offsetof(SoundSlot, blocked) == 0x44);

// The listener, reverb and group words, 0x70 bytes (before the slots).
struct SoundState {
    Vec4 camera_ring[4];        // +0x00 the camera's last 4 positions (the listener's motion)
    int32_t camera_ring_index;  // +0x40 the ring's newest entry
    int32_t bank_busy;          // +0x44 a sound bank load is under way
    int32_t group_volume[6];    // +0x48 the six groups' volumes (0, 2: effects 8/10; 1: music; 3, 4: effects 7/10; 5: effects)
    uint32_t reverb_owner;      // +0x60 the emitter that asks for the reverb (0 none)
    uint32_t reverb_depth;      // +0x64 the reverb's depth
    uint8_t reverb_type;        // +0x68 the reverb's type
    uint8_t reverb_delay;       // +0x69 the reverb's delay
    uint8_t reverb_feedback;    // +0x6a the reverb's feedback
    uint8_t reverb_changes;     // +0x6b the changes the next frame sends (1 the type, 2 the delay and feedback, 4 the depth, 8 off, 0x10 a movie's)
    uint32_t occlusion_ignore;  // +0x6c the moby the occlusion lines ignore this frame (0 none)
};
static_assert(sizeof(SoundState) == 0x70);
static_assert(offsetof(SoundState, camera_ring) == 0x0);
static_assert(offsetof(SoundState, camera_ring_index) == 0x40);
static_assert(offsetof(SoundState, bank_busy) == 0x44);
static_assert(offsetof(SoundState, group_volume) == 0x48);
static_assert(offsetof(SoundState, reverb_owner) == 0x60);
static_assert(offsetof(SoundState, reverb_depth) == 0x64);
static_assert(offsetof(SoundState, reverb_type) == 0x68);
static_assert(offsetof(SoundState, reverb_delay) == 0x69);
static_assert(offsetof(SoundState, reverb_feedback) == 0x6a);
static_assert(offsetof(SoundState, reverb_changes) == 0x6b);
static_assert(offsetof(SoundState, occlusion_ignore) == 0x6c);

constexpr int32_t kSoundSlots = 30;

// The whole block, as the original lays it out (EE 0x13e550 .. 0x13f2df).
struct SoundBlock {
    SoundState state;
    SoundSlot slots[kSoundSlots];
};
static_assert(sizeof(SoundBlock) == 0xd90);
static_assert(offsetof(SoundBlock, slots) == 0x70);
static_assert(offsetof(SoundBlock, slots) == sizeof(SoundSlot));  // (slot -1 is the state block)

// The view's implementation.
namespace sound_detail {
constexpr uint32_t kSize = sizeof(SoundBlock);
// RAC1_SOUND_STATE=native
extern bool g_native;
// the host copy (native)
struct alignas(16) Image {
    uint8_t bytes[kSize];
};
extern Image g_image;
// an access the host copy does not hold (an offset outside the block): EE memory, counted
[[gnu::cold]] void fallback(uint32_t off);
[[gnu::always_inline]] inline uint32_t ee_base() { return 0x0013e550u; }
[[gnu::always_inline]] inline bool native_at(uint32_t off, uint32_t n) {
    if (__builtin_expect(!g_native, true)) return false;
    if (off <= kSize - n) return true;
    fallback(off);
    return false;
}
template <typename T>
using Stored = std::conditional_t<std::is_same_v<T, float>, float, std::conditional_t<sizeof(T) == 8, uint64_t, uint32_t>>;
// A read of the field at `off` as T, through the EE accessor the original uses for T (ee) or from the host copy.
template <typename T>
[[gnu::always_inline]] inline T load(uint32_t off) {
    if (native_at(off, sizeof(T))) {
        T v;
        std::memcpy(&v, g_image.bytes + off, sizeof(T));
        return v;
    }
    const uint32_t a = ee_base() + off;
    if constexpr (std::is_same_v<T, float>) return lwc1(a);
    else if constexpr (std::is_same_v<T, int32_t>) return lw(a);
    else if constexpr (std::is_same_v<T, uint32_t>) return lwu(a);
    else if constexpr (std::is_same_v<T, int16_t>) return lh(a);
    else if constexpr (std::is_same_v<T, uint16_t>) return lhu(a);
    else if constexpr (std::is_same_v<T, uint8_t>) return lbu(a);
    else if constexpr (std::is_same_v<T, uint64_t>) return ld(a);
    else static_assert(sizeof(T) == 0, "no EE load for this type");
}
// A write of the field at `off` (T its type): a float through swc1, an integer through sw / sh / sb / sd by its size, the
// value given as those take it (native: the same bytes into the host copy).
template <typename T>
[[gnu::always_inline]] inline void store_ee(uint32_t off, Stored<T> v) {
    const uint32_t a = ee_base() + off;
    if constexpr (std::is_same_v<T, float>) swc1(a, v);
    else if constexpr (sizeof(T) == 4) sw(a, v);
    else if constexpr (sizeof(T) == 2) sh(a, v);
    else if constexpr (sizeof(T) == 1) sb(a, v);
    else sd(a, v);
}
template <typename T>
[[gnu::always_inline]] inline void store(uint32_t off, Stored<T> v) {
    if (native_at(off, sizeof(T))) {
        const T t = static_cast<T>(v);
        std::memcpy(g_image.bytes + off, &t, sizeof(T));
        return;
    }
    store_ee<T>(off, v);
}
// The vector at `off`: V() (ee) or the host copy's
[[gnu::always_inline]] inline Vec4& vec(uint32_t off) {
    if (native_at(off, 16)) return *reinterpret_cast<Vec4*>(g_image.bytes + off);
    return V(ee_base() + off);
}
// The 16 bytes at EE `src & ~15` copied to the vector at `off` (lq_sq in ee)
[[gnu::always_inline]] inline void copy_from_ee(uint32_t off, uint32_t src) {
    if (native_at(off & ~15u, 16)) {
        std::memcpy(g_image.bytes + (off & ~15u), &V(src & ~15u), 16);
        return;
    }
    lq_sq(ee_base() + off, src);
}
}  // namespace sound_detail

// A scalar field of type T.
template <typename T>
class SoundScalar {
public:
    using Stored = sound_detail::Stored<T>;
    [[gnu::always_inline]] constexpr explicit SoundScalar(uint32_t off) : off_(off) {}
    SoundScalar(const SoundScalar&) = delete;
    SoundScalar(SoundScalar&&) = delete;
    // the value, read now
    [[gnu::always_inline]] operator T() const { return sound_detail::load<T>(off_); }
    // the same bytes read as U (the original's other load of the field)
    template <typename U>
    [[gnu::always_inline]] U as() const {
        static_assert(sizeof(U) == sizeof(T));
        return sound_detail::load<U>(off_);
    }
    // the field written
    [[gnu::always_inline]] const SoundScalar& operator=(Stored v) const {
        sound_detail::store<T>(off_, v);
        return *this;
    }
    // another field's value written into this one (read first, then written)
    [[gnu::always_inline]] const SoundScalar& operator=(const SoundScalar& o) const { return *this = static_cast<Stored>(static_cast<T>(o)); }
    // v's bytes written as U (the original's other store of the field)
    template <typename U, typename W>
    [[gnu::always_inline]] void set_as(W v) const {
        static_assert(sizeof(U) == sizeof(T));
        sound_detail::store<U>(off_, v);
    }

private:
    uint32_t off_;
};

// A vector field: its lanes are float fields, ref() its host reference.
class SoundVec4 {
public:
    [[gnu::always_inline]] constexpr explicit SoundVec4(uint32_t off) : x(off), y(off + 4), z(off + 8), w(off + 12), off_(off) {}
    SoundVec4(const SoundVec4&) = delete;
    SoundVec4(SoundVec4&&) = delete;
    SoundScalar<float> x, y, z, w;
    // the vector's host reference (V() in ee), valid for the expression or call that uses it
    [[gnu::always_inline]] Vec4& ref() const { return sound_detail::vec(off_); }
    // the vector written whole (a V() store in ee)
    [[gnu::always_inline]] const SoundVec4& operator=(const Vec4& v) const {
        sound_detail::vec(off_) = v;
        return *this;
    }
    // the 16 bytes at EE `src` copied in (lq_sq in ee)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const { sound_detail::copy_from_ee(off_, src); }
    // its k-th doubleword (k 0 or 1), for the original's sd
    [[gnu::always_inline]] SoundScalar<uint64_t> dword(uint32_t k) const { return SoundScalar<uint64_t>(off_ + k * 8); }

private:
    uint32_t off_;
};

// An array of fields E, `stride` bytes apart; [i] is element i (no bounds check, as the original's).
template <typename E, uint32_t kStride>
class SoundArray {
public:
    [[gnu::always_inline]] constexpr explicit SoundArray(uint32_t off) : off_(off) {}
    SoundArray(const SoundArray&) = delete;
    SoundArray(SoundArray&&) = delete;
    [[gnu::always_inline]] E operator[](uint32_t i) const { return E(off_ + i * kStride); }
    [[gnu::always_inline]] E operator[](int32_t i) const { return E(off_ + static_cast<uint32_t>(i) * kStride); }

private:
    uint32_t off_;
};

// The occlusion ring's 36 bytes.
class SoundBytes : public SoundArray<SoundScalar<uint8_t>, 1> {
public:
    [[gnu::always_inline]] constexpr explicit SoundBytes(uint32_t off) : SoundArray(off), off_(off) {}
    // the sum of the first n bytes (n even, as bytes_sum adds them in pairs; bytes_sum itself in ee)
    [[gnu::always_inline]] int32_t sum(int32_t n) const {
        if (sound_detail::native_at(off_, static_cast<uint32_t>(n))) {
            int32_t s = 0;
            for (int32_t i = 0; i < n; ++i) s += sound_detail::g_image.bytes[off_ + static_cast<uint32_t>(i)];
            return s;
        }
        return bytes_sum(sound_detail::ee_base() + off_, n);
    }

private:
    uint32_t off_;
};

// One slot's fields.
class SoundSlotView {
public:
    [[gnu::always_inline]] constexpr explicit SoundSlotView(uint32_t off)
        : handle(off + offsetof(SoundSlot, handle)),
          state(off + offsetof(SoundSlot, state)),
          flags(off + offsetof(SoundSlot, flags)),
          def(off + offsetof(SoundSlot, def)),
          sound(off + offsetof(SoundSlot, sound)),
          index(off + offsetof(SoundSlot, index)),
          volume(off + offsetof(SoundSlot, volume)),
          pitch_bend(off + offsetof(SoundSlot, pitch_bend)),
          moby(off + offsetof(SoundSlot, moby)),
          emitter(off + offsetof(SoundSlot, emitter)),
          pos(off + offsetof(SoundSlot, pos)),
          offset(off + offsetof(SoundSlot, offset)),
          ring_index(off + offsetof(SoundSlot, ring_index)),
          blocked(off + offsetof(SoundSlot, blocked)),
          off_(off) {}
    SoundSlotView(const SoundSlotView&) = delete;
    SoundSlotView(SoundSlotView&&) = delete;
    SoundScalar<uint32_t> handle;
    SoundScalar<uint8_t> state;
    SoundScalar<uint8_t> flags;
    SoundScalar<uint32_t> def;
    SoundScalar<uint16_t> sound;
    SoundScalar<int16_t> index;
    SoundScalar<int32_t> volume;
    SoundScalar<int32_t> pitch_bend;
    SoundScalar<uint32_t> moby;
    SoundScalar<uint32_t> emitter;
    SoundVec4 pos;
    SoundVec4 offset;
    SoundScalar<uint32_t> ring_index;
    SoundBytes blocked;
    // the slot's EE address: the token handed to the sound driver with a command, given back with its reply
    [[gnu::always_inline]] uint32_t ee_addr() const { return sound_detail::ee_base() + off_; }

private:
    uint32_t off_;
};

// The block's fields by name: the state's words, and the slots by index.
struct SoundView {
    static constexpr SoundArray<SoundVec4, 0x10> camera_ring{offsetof(SoundState, camera_ring)};
    static constexpr SoundScalar<int32_t> camera_ring_index{offsetof(SoundState, camera_ring_index)};
    static constexpr SoundScalar<int32_t> bank_busy{offsetof(SoundState, bank_busy)};
    static constexpr SoundArray<SoundScalar<int32_t>, 4> group_volume{offsetof(SoundState, group_volume)};
    static constexpr SoundScalar<uint32_t> reverb_owner{offsetof(SoundState, reverb_owner)};
    static constexpr SoundScalar<uint32_t> reverb_depth{offsetof(SoundState, reverb_depth)};
    static constexpr SoundScalar<uint8_t> reverb_type{offsetof(SoundState, reverb_type)};
    static constexpr SoundScalar<uint8_t> reverb_delay{offsetof(SoundState, reverb_delay)};
    static constexpr SoundScalar<uint8_t> reverb_feedback{offsetof(SoundState, reverb_feedback)};
    static constexpr SoundScalar<uint8_t> reverb_changes{offsetof(SoundState, reverb_changes)};
    static constexpr SoundScalar<uint32_t> occlusion_ignore{offsetof(SoundState, occlusion_ignore)};
    static constexpr SoundArray<SoundSlotView, sizeof(SoundSlot)> slots{offsetof(SoundBlock, slots)};
    // the slot whose EE address (the driver's reply token) is `ee`
    [[gnu::always_inline]] static SoundSlotView slot_at(uint32_t ee) { return SoundSlotView(ee - sound_detail::ee_base()); }
    // the vector at EE address `ee` when it lies in the block (a slot's position handed on by its EE address), else EE memory's
    [[gnu::always_inline]] static SoundVec4 vec_at(uint32_t ee) { return SoundVec4(ee - sound_detail::ee_base()); }
};
[[gnu::always_inline]] inline SoundView sound_view() { return SoundView{}; }

}  // namespace rac1

#endif  // RAC1_GAME_SOUND_SOUND_SLOTS_H
