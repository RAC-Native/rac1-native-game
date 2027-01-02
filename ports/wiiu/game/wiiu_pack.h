#pragma once
#include <gx2/texture.h>
#include <cstdint>
#include <memory>
#include <vector>

namespace rac1::pack {
bool enabled();
bool selected();
void select(bool on);
bool installed();

// Shared between a level's CPU buckets and the GPU until the last draw retires.
struct Array {
    GX2Texture tex{};
    std::vector<uint8_t> least, most;  // GS alpha bounds for the model depth pass
    bool resident = false;
    ~Array();
    GX2Texture bind() const;
};
using Image = std::shared_ptr<Array>;
struct Match {
    Image image;
    uint32_t layer, w, h;
};
struct Index;
using Level = std::shared_ptr<const Index>;
Level load(int level);
const Match* find(const Level& level, unsigned kind, unsigned slot, unsigned w, unsigned h);
}

namespace rac1::mrpm {
pack::Image packed(size_t bucket);
}
namespace rac1::mrpwb {
pack::Image packed(size_t bucket);
}
