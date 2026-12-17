// Per-region surface material masks and shader tables (Step B of docs/skins.md):
//
// Each enabled mod may provide `materials/materials.json` or `detail/materials/materials.json`
// plus its single-channel 8-bit region mask PNGs (`masks/<hash>.png`). None of those files
// contain game pixels, so they can be used even when `detail_layers` is off.
//
// At level load, textures whose content hash matches an entry (and are not overridden by an
// explicit user texture pack in `mods/<pack>/textures/<hash>.png`) receive a layer in the moby
// renderer's `uRegMask` 2D array and a contiguous slice in `RacRegMatTable` (`uRegMat[512]`,
// up to kMaxEntries = 256 region entries of 2 vec4s each). If a level's textures exceed the
// 256-entry table limit, extra textures are skipped with a clear error message and never read
// past the table.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace rac1::region_materials {

// Maximum region entries across one level's GPU table (entry 0 reserved as neutral).
constexpr uint32_t kMaxEntries = 256;
// Maximum mask layers in the 2D array (0 = no mask in vCmd.w bits 8..15; layers 1..255).
constexpr uint32_t kMaxMaskLayers = 255;

// GPU layout of one region entry in RacRegMatTable (three vec4s = 48 bytes, std430):
//   p0 = (roughness, specular, metallic, rim_sheen)
//   p1 = (rim_power, env_strength, normal_strength, f0)
//   p2 = (fur_weight, wrap_light, aniso_strength, height_strength)
struct PackedEntry {
    float p0[4] = {0.90f, 0.0f, 0.0f, 0.0f};
    float p1[4] = {3.0f, 0.0f, 0.0f, 0.03f};
    float p2[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(PackedEntry) == 48);

struct TextureRegions {
    uint64_t hash = 0;
    uint32_t mask_w = 0;
    uint32_t mask_h = 0;
    std::vector<uint8_t> mask_r8;          // mask_w * mask_h single-channel region IDs (0..255)
    uint32_t aux_w = 0;
    uint32_t aux_h = 0;
    std::vector<uint8_t> aux_rgba8;        // optional RGBA8 auxiliary map (R=height, G/B=flow, A=interior)
    uint8_t max_region_id = 0;             // highest declared region ID (1..255)
    bool has_fur = false;                  // true if any declared region uses fur shading (p2[0] > 0)
    std::vector<PackedEntry> entries;      // size max_region_id + 1, indexed by region ID
    std::vector<uint8_t> has_entry;        // 1 if region ID is declared, else 0
};

// orig: (none) — enhancement: true when at least one active mod provides region materials.
// Safe to call before or after mods_start; returns false in vanilla / no-mod runs.
bool has_any();

// orig: (none) — enhancement: look up region mask & shader table by original texture hash.
// Returns nullptr if no mod defines it, if loading failed, or if an explicit user texture
// pack overrides this hash (mods/<pack>/textures/<hash>.png). Thread-safe.
std::shared_ptr<const TextureRegions> find(uint64_t hash);

struct ParsedTexture {
    uint64_t hash = 0;
    std::filesystem::path mask_path;
    std::filesystem::path aux_path;
    uint8_t max_region_id = 0;
    std::vector<PackedEntry> entries;
    std::vector<uint8_t> has_entry;
};

// orig: (none) — enhancement: resolve a relative mask path strictly inside `base_dir`.
// Refuses empty strings, absolute paths (POSIX or Windows drive/UNC), and any `..` segment.
bool resolve_safe_mask_path(const std::filesystem::path& base_dir, const std::string& rel, std::filesystem::path& out);

// orig: (none) — enhancement: parse a `materials.json` document independently of process locale.
// Exposed for unit testing (locale-independent numbers and mask path confinement).
bool parse_manifest_text(const std::string& text,
                         const std::filesystem::path& base_dir,
                         std::vector<ParsedTexture>& out,
                         std::string* err = nullptr,
                         bool check_exists = true);

}  // namespace rac1::region_materials
