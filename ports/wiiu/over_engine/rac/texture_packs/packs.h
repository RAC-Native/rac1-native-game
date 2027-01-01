// The Wii U's form of the engine's rac/texture_packs/packs.h (found before it: ports/wiiu/game/CMakeLists.txt): no PCSX2 texture pack
// on the console. Its module hashes each level's textures and decodes PNG and DDS pictures as large as 4096 x 4096 while a level loads,
// for which the console has neither the memory nor the time, so it is not built here. enabled() is a constant false and what the game
// asks of a pack is left out by the compiler.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rac::packs {
using Bytes = std::vector<std::uint8_t>;
struct Pack {
    std::string id, name;
    std::filesystem::path source;
};
struct Image {  // (the picture of a mod's texture too: game/render/texture_mods.h)
    std::uint32_t w = 0, h = 0;
    std::vector<std::vector<std::uint32_t>> mips;
    bool generated = false, opaque = true;
};
using Picture = std::shared_ptr<const Image>;

inline constexpr std::string_view external_prefix = "pcsx2@";
inline std::vector<Pack> discover(const std::filesystem::path&, std::string_view) { return {}; }
inline Pack external(std::string_view, std::string_view) { return {}; }
inline void start(const std::vector<Pack>&) {}
constexpr bool enabled() { return false; }

class Batch {
public:
    constexpr Batch(const char*, int, std::size_t, unsigned) {}
    constexpr explicit operator bool() const { return false; }
    template<class T> void add(const T&, unsigned = 4) {}
    template<class T> Picture get(const T&) { return {}; }
};

inline Picture sky(unsigned, unsigned, std::span<const std::uint32_t, 256>, const Bytes&, std::size_t&) { return {}; }
} // namespace rac::packs
