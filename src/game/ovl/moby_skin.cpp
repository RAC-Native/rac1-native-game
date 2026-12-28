// Feed a draw record's vertex packets to the moby VU0 pipeline. Both the input and the
// output streams alternate scratchpad buffers. The second list uses individual vertices
// with texture coordinates instead of the streamed vertices' shared work table.
#include <game/ovl/moby_skin.h>

#include <game/ovl/world_cull_hand.h>

#include <algorithm>
#include <cstdint>

namespace rac1 {
namespace {

using eer::Q128;
using eer::ctc2;
using eer::lqc2_;
using eer::qmtc2;
using eer::qmfc2;
using eer::vsqi;
using world_hand::dma_from_spr;
using world_hand::dma_to_spr;

constexpr uint32_t header = SPR_BASE + 0x1c00;
constexpr uint32_t progress = SPR_BASE + 0x1f00;
constexpr uint32_t input = SPR_BASE + 0x2000;
constexpr uint32_t output = SPR_BASE + 0x3000;
constexpr uint32_t angles = SPR_BASE + 0x3800;

void matrix(int first, unsigned joint) {
    for (int i = 0; i < 4; ++i) lqc2_(first + i, SPR_BASE + joint * 64 + i * 16);
}

void normal(int reg, uint32_t indices) {
    const uint64_t a = ld(angles + 8 * lbu(indices));
    const uint64_t b = ld(angles + 8 * lbu(indices + 1));
    qmtc2(reg, Q128{a, b});
}

void signed_halves(int reg, uint32_t addr) {
    qmtc2(reg, eer::mkw(lh(addr), lh(addr + 2), lh(addr + 4), lh(addr + 6)));
}

void bytes(int reg, uint32_t addr, uint32_t scale = 1) {
    qmtc2(reg, eer::mkw(lbu(addr) * scale, lbu(addr + 1) * scale, lbu(addr + 2) * scale, lbu(addr + 3) * scale));
}

void control(int reg, uint32_t value) { ctc2(reg, Q128{value, 0}); }

void prepare_lights() {
    lqc2_(1, header + 0x60);
    lqc2_(25, header);
    lqc2_(26, header + 16);
    vu0::drain();
    auto& vf = vu0::global().st.vf;
    for (auto& word : vf[1].u) word &= 0x7fffffffu;
    for (int i = 2; i < 6; ++i) lqc2_(25 + i, header + 16 * i);
    lqc2_(31, header + 0x70);
    vu0m::sub(vu0m::vf()[1], vu0m::vf()[0], vu0m::vf()[1], vu0l::XYZW);

    // VU memory ends with the back factors, three direction rows and the busy marker.
    control(1, 251);
    control(10, 254);
    qmtc2(2, Q128{~uint64_t{0}, 0});
    vsqi(1, 1, 15);
    for (int i = 25; i <= 27; ++i) vsqi(i, 1, 15);
    vsqi(2, 1, 15);
}

void upload_joints(uint32_t table, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i, table += 2) {
        control(1, lbu(table + 1));
        matrix(1, lbu(table));
        for (int row = 1; row <= 4; ++row) vsqi(row, 1, 15);
    }
}

void input_vertex(uint32_t vertex) {
    signed_halves(1, vertex + 8);
    normal(2, vertex + 8);
    bytes(3, vertex);
    bytes(4, vertex + 4);
    matrix(5, (lhu(vertex) >> 9) & 127);
}

// The low half of each colour lane is a signed fixed-point intensity. Saturate the
// product before shifting. Each position takes six bytes but stores can overlap by two.
struct Vertex {
    Q128 position;
    uint32_t rgba;

    static Vertex receive(int result, uint32_t tint) {
        const Q128 light = qmfc2(result);
        uint32_t rgba = 0;
        for (int i = 0; i < 4; ++i) {
            const int intensity = static_cast<int16_t>(eer::wd(light, i));
            const int product = intensity * lbu(tint + i);
            const uint8_t channel = static_cast<uint8_t>(std::clamp(product, -32768, 32767) >> 7);
            rgba |= static_cast<uint32_t>(channel) << (8 * i);
        }
        return {eer::ppach({}, qmfc2(result + 1)), rgba};
    }

    void cache(uint32_t dst) const {
        sd(dst, position.lo);
        sw(dst + 8, rgba);
    }

    void write(uint32_t positions, uint32_t colours, bool trailing_half) const {
        eer::sdr(positions, position);
        if (trailing_half) eer::sdl(positions + 7, position);
        sw(colours, rgba);
    }
};

struct Packet {
    uint32_t source, destination, work;
    uint32_t vertices = 0, tints = 0, positions = 0;
    uint32_t count = 0, groups = 0;

    void run() {
        const uint32_t joints = lwu(source);
        const uint32_t dual = lwu(source + 4), triple = lwu(source + 8), rigid = lwu(source + 12);
        count = dual + triple + rigid;
        const uint32_t total = lwu(source + 20);
        vertices = source + lwu(source + 24);
        tints = source + lwu(source + 28);
        groups = (count - 3) & 0xfc;
        const auto aligned = [](uint32_t bytes) { return (bytes + 15) & 0xfff0u; };
        positions = destination + aligned(total * 4);
        const uint32_t end = positions + aligned(total * 6);
        eer::sq(positions - 16, {});
        eer::sq(end - 16, {});
        sw(progress + 16, (end - destination) / 16);
        control(3, dual);
        control(4, triple);
        control(5, rigid);
        upload_joints(source + 32, joints);
        stream();
        reuse(joints, lwu(source + 16));
    }

    void stream() const {
        // Each group has four vertices. The final group has three to six, with work
        // indices in a compact trailer. Inputs run three slots ahead of the stored results.
        const uint32_t tail = vertices + 16 * (groups + 6);
        const uint32_t extra = (count - 3) % 4;
        const uint32_t last = groups + (extra >= 2 ? 8 : 7);
        for (uint32_t slot = 0; slot <= last; ++slot) {
            if (slot < groups + 6) input_vertex(vertices + 16 * slot);
            if (!slot) vu0::call(0);
            else control((slot & 1) ? 1 : 2, 0);
            if (slot == 3) eer::sq(positions, {});
            if (slot < 3) continue;

            const uint32_t i = slot - 3;
            const Vertex value = Vertex::receive((slot & 1) ? 11 : 9, tints + 4 * i);
            // The final colour pair is written together even for an odd vertex count.
            if (i == count) {
                if (count & 1) sw(destination + 4 * i, value.rgba);
                continue;
            }
            if (i > count) continue;
            const uint32_t index = i < groups ? vertices + 16 * (i + 7) : tail + 4 + 2 * (i - groups);
            value.cache(work + 16 * (lhu(index) & 511));
            value.write(positions + 6 * i, destination + 4 * i, (i % 4 != 3));
        }
    }

    void reuse(uint32_t joints, uint32_t reused) const {
        const uint32_t indices = source + 32 + ((joints * 2 + 6) & 0xf8);
        for (uint32_t i = 0; i < reused; ++i) {
            const uint32_t address = (work & ~8191u) + (lhu(indices + 2 * i) >> 3);
            const Q128 entry = eer::lq(address);
            const uint32_t dst = count + i;
            Vertex{entry, static_cast<uint32_t>(entry.hi)}.write(positions + 6 * dst, destination + 4 * dst, true);
        }
    }
};

void fetch(uint32_t packet, uint32_t buffer) {
    dma_to_spr(buffer, (packet >> 8) * 16, packet & 255);
}

// For the second list, scale the light colours and supply the packed-float bias for
// RGB and alpha. The first three rows in its header are the texture transform.
void prepare_individual() {
    const uint32_t bias = f2u(65536.0f);
    qmtc2(1, Q128{f2u(0.25f), 0});
    qmtc2(2, Q128{bias + 112, 0});
    qmtc2(3, Q128{bias + 128, 0});
    vu0::drain();
#if defined(RAC1_VU0_EXACT)
    using namespace vu0m;
#else
    using namespace vu0nf;
#endif
    for (int i = 28; i <= 30; ++i) mulbc(vf()[i], vf()[i], vf()[1].v[0], vu0l::XYZ);
    vf()[31].v[3] = vf()[3].v[0];
    addbc(vf()[31], vf()[0], vf()[2].v[0], vu0l::XYZ);
    for (int i = 0; i < 3; ++i) lqc2_(22 + i, header + 16 * i);
}

void individual_packet(uint32_t source, uint32_t target, uint8_t alpha) {
    const uint32_t count = lwu(source);
    const uint32_t positions = output + lwu(source + 4);
    const uint32_t colours = output + lwu(source + 8);
    const uint32_t size = lwu(source + 12);
    eer::sq(positions - 16, {});
    eer::sq(colours - 16, {});
    eer::sq(output + size - 16, {});
    eer::sq(source + 16 * (count + 1), {});

    for (uint32_t i = 0; i <= count; ++i) {
        const uint32_t vertex = source + 16 * (i + 1);
        signed_halves(7, vertex);
        normal(8, vertex + 6);
        const int joints = std::clamp<int>(lbu(vertex + 11), 1, 3);
        if (joints > 1) bytes(9, vertex + 12, 16);
        for (int joint = 0; joint < joints; ++joint) matrix(10 + 4 * joint, lbu(vertex + 8 + joint));
        control(27, joints == 1 ? 0x12d : joints == 2 ? 0x121 : 0x111);
        vu0::drain();
        const Q128 position = qmfc2(1), light = qmfc2(2), uv = qmfc2(3);
        vu0::call(vu0::global().cmsar0);
        if (!i) continue;  // the last iteration consumes the previous vertex and sends a zero pad
        const uint32_t index = i - 1;
        uint32_t rgb = 0;
        for (int lane = 0; lane < 3; ++lane) {
            sh(positions + 6 * index + 2 * lane, eer::wd(position, lane));
            rgb |= (eer::wd(light, lane) & 255) << (8 * lane);
        }
        sw(colours + index * 4, rgb | (uint32_t{alpha} << 24));
        for (int axis = 0; axis < 2; ++axis) sh(output + index * 4 + 2 * axis, eer::wd(uv, axis) >> 1);
    }
    dma_from_spr(target, output - SPR_BASE, size / 16);
}

uint32_t individual_list(uint32_t next, uint32_t info) {
    const uint32_t size = info >> 16;
    sd(header + size * 16 - 8, header + size * 16 - 8);
    dma_to_spr(header, next, size);
    prepare_individual();
    uint32_t buf = input;
    for (uint32_t ref = header + 64; lwu(ref); ref += 8, buf ^= 0x800) {
        const uint32_t packet = lwu(ref);
        sd(buf + 16 * (packet & 255) - 16, 0);
        fetch(packet, buf);
        individual_packet(buf, lwu(ref + 4), static_cast<uint8_t>(info));
    }
    return next + size * 16;
}

}  // namespace

// orig: 0x001ee858
uint32_t moby_skin(uint32_t rec, uint32_t work) {
    const uint32_t entries = lhu(rec);
    const uint32_t second = lwu(rec + 20);
    const uint32_t qwords = entries / 2 + 9;
    const uint32_t next = rec + 64 + 16 * qwords;
    // Keep the scratchpad control words and the DMA registers visible at packet boundaries.
    sw(progress, header + 128);
    sw(progress + 4, work);
    sw(progress + 8, input);
    sw(progress + 12, output);
    sw(progress + 20, next);
    sw(progress + 24, second);
    sd(header + 120 + 8 * entries, 0);
    dma_to_spr(header, rec + 64, qwords);
    fetch(lwu(header + 128), input - SPR_BASE);
    prepare_lights();
    uint32_t in = input, out = output;
    for (uint32_t ref = header + 128; lwu(ref); ref += 8) {
        const uint32_t following = lwu(ref + 8);
        if (following) fetch(following, in ^ 0x800);
        sw(progress + 8, in ^ 0x800);
        Packet{in, out, work}.run();
        dma_from_spr(lwu(ref + 4), out, lwu(progress + 16));
        in ^= 0x800;
        out ^= 0x400;
        sw(progress, ref + 8);
        sw(progress + 12, out);
    }
    return second ? individual_list(next, second) : next;
}

}  // namespace rac1
