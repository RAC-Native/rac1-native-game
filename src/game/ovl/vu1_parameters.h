// Drawing scalars in the boot ELF. The region tables keep the upload area
// below the boot module at the same addresses on all supported discs.
// Read only the scalar words, before the first draw or setup trace.
#pragma once

#include <bit>
#include <cstdint>

namespace rac1::draw {

struct Parameters {
    struct Stream {
        float pool_bias, first_tag, second_tag;
    };
    Stream indexed, direct;
    float clip_scale[3];
    float morph[2][4];
    float clip_depth;

    template <class Read> void read_moby(Read word) {
        auto stream = [&](uint32_t base) {
            return Stream{std::bit_cast<float>(word(base)), std::bit_cast<float>(word(base + 0xe8)),
                          std::bit_cast<float>(word(base + 0x108))};
        };
        indexed = stream(0x0010fbc0);
        direct = stream(0x00110c68);
        for (unsigned i = 0; i < 3; ++i) clip_scale[i] = std::bit_cast<float>(word(0x00111998 + i * 32));
    }

    template <class Read> void read_world(Read word) {
        for (unsigned k = 0; k < 4; ++k) {
            morph[0][k] = std::bit_cast<float>(word(0x00109f08 + k * 0x170));
            morph[1][k] = std::bit_cast<float>(word(0x0010bec8 + k * 0x170));
        }
        clip_depth = std::bit_cast<float>(word(0x0010ccc0));
    }
};

inline Parameters parameters{};

} // namespace rac1::draw
