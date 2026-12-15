// tests/rumble/dualsense_test.cpp — the DualSense output report's layout and its Bluetooth CRC (src/host/dualsense.h),
// checked against the kernel's hid-playstation / SDL layout and against zlib's CRC-32. Host code only, no pad needed:
//   cmake --build build --target dualsense_test && ./build/dualsense_test
#include <host/dualsense.h>

#include <cstdio>
#include <cstring>

namespace ds = rac1::dualsense;

namespace {
int g_failed = 0;

// orig: (none) — test: one check
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

// orig: (none) — test: a report's bytes, in hex (for the log, and for a cross-check with another tool)
void dump(const char* name, const uint8_t* p, size_t n) {
    std::printf("%s:", name);
    for (size_t i = 0; i < n; ++i) std::printf(" %02x", p[i]);
    std::printf("\n");
}
}  // namespace

// orig: (none) — test
int main() {
    // the CRC-32: zlib's check value, and the empty input
    const char* nine = "123456789";
    check(ds::crc32(0, reinterpret_cast<const uint8_t*>(nine), 9) == 0xcbf43926u, "crc32(\"123456789\") = 0xcbf43926 (zlib's)");
    check(ds::crc32(0, nullptr, 0) == 0, "crc32 of nothing = 0");
    // in two parts as one
    check(ds::crc32(ds::crc32(0, reinterpret_cast<const uint8_t*>(nine), 4), reinterpret_cast<const uint8_t*>(nine) + 4, 5) == 0xcbf43926u,
          "crc32 continued over two parts");

    ds::State s;
    s.left = 0x80;
    s.right = 0x40;
    s.triggers = true;
    s.r2 = ds::trigger(2, 0x40, 0x90, 0xa0);
    s.l2 = ds::trigger(1, 0x40, 0x50, 0);
    s.lightbar = true;
    s.red = 1;
    s.green = 2;
    s.blue = 3;
    s.vibration_v2 = true;

    uint8_t u[ds::kUsbSize];
    ds::report_usb(s, u);
    dump("usb", u, sizeof u);
    // (the USB report: id 0x02, then dualsense_output_report_common at +1)
    check(u[0] == 0x02, "usb: report id 0x02");
    check(u[1] == (0x02 | 0x04 | 0x08), "usb: valid_flag0 = haptics select | right trigger | left trigger (v2: no compatible vibration bit)");
    check(u[2] == 0x04, "usb: valid_flag1 = light bar");
    check(u[3] == 0x40 && u[4] == 0x80, "usb: motor_right at +3, motor_left at +4");
    check(u[11] == 0x02 && u[12] == 0x40 && u[13] == 0x90 && u[14] == 0xa0, "usb: R2 effect at +11 (section 0x02 start end force)");
    check(u[22] == 0x01 && u[23] == 0x40 && u[24] == 0x50, "usb: L2 effect at +22 (resistance 0x01 position force)");
    check(u[39] == 0x04, "usb: valid_flag2 = compatible vibration 2 (+39)");
    check(u[45] == 1 && u[46] == 2 && u[47] == 3, "usb: light bar red green blue at +45..+47");
    bool rest = true;
    for (size_t i = 48; i < sizeof u; ++i) rest = rest && u[i] == 0;
    check(rest, "usb: bytes 48..62 zero");

    ds::State old = s;
    old.vibration_v2 = false;
    old.triggers = false;
    old.lightbar = false;
    ds::report_usb(old, u);
    check(u[1] == (0x01 | 0x02) && u[2] == 0 && u[39] == 0, "usb, older firmware, no triggers or light bar: valid_flag0 = 0x03, flag1 = flag2 = 0");
    check(u[11] == 0 && u[22] == 0 && u[45] == 0, "usb, no triggers or light bar: their bytes 0");

    ds::State off = s;
    off.r2 = ds::trigger(0, 9, 9, 9);
    ds::report_usb(off, u);
    check(u[11] == 0x05 && u[12] == 0 && u[13] == 0, "usb: an effect off is mode 0x05, no parameters");
    const ds::Trigger vib = ds::trigger(3, 30, 0xa0, 0x30);
    check(vib.mode == 0x06 && vib.p[0] == 30 && vib.p[1] == 0xa0 && vib.p[2] == 0x30, "vibration effect: 0x06 frequency amplitude position");

    uint8_t b[ds::kBtSize];
    ds::report_bt(s, 5, b);
    dump("bt", b, sizeof b);
    check(b[0] == 0x31 && b[1] == 0x50 && b[2] == 0x10, "bt: report id 0x31, sequence 5 << 4, tag 0x10");
    check(b[3] == (0x02 | 0x04 | 0x08) && b[5] == 0x40 && b[6] == 0x80 && b[13] == 0x02 && b[41] == 0x04 && b[47] == 1,
          "bt: the common part at +3");
    uint8_t seeded[1 + 74];
    seeded[0] = 0xa2;
    std::memcpy(seeded + 1, b, 74);
    const uint32_t crc = ds::crc32(0, seeded, sizeof seeded);
    check((b[74] | (b[75] << 8) | (b[76] << 16) | (static_cast<uint32_t>(b[77]) << 24)) == crc, "bt: CRC-32 of 0xa2 + bytes 0..73, little-endian at +74");
    check(crc == 0x2ee8deaau, "bt: the CRC is zlib's (Python: zlib.crc32(b'\\xa2' + report[:74]) = 0x2ee8deaa)");

    check(ds::is_dualsense("030000004c050000e60c000000016800") && ds::is_dualsense("050000004c050000e60c000000810000") &&
              ds::is_dualsense("030000004c050000f20d000000006800") && !ds::is_dualsense("030000004c050000cc09000000016800") &&
              !ds::is_dualsense("78696e70757401000000000000000000") && !ds::is_dualsense(""),
          "is_dualsense: the DualSense and the Edge (USB, Bluetooth), not a DualShock 4 or an XInput pad");

    // the Bluetooth input reports (#191)
    auto sign = [](uint8_t* r) {  // (an input report's CRC)
        const uint8_t seed = 0xa1;
        const uint32_t c = ds::crc32(ds::crc32(0, &seed, 1), r, 74);
        for (int i = 0; i < 4; ++i) r[74 + i] = static_cast<uint8_t>(c >> (8 * i));
    };
    auto only = [](const ds::Input& in, uint32_t mask) {  // the buttons held are exactly the mask's (by GLFW's numbers)
        for (int i = 0; i < 15; ++i)
            if (in.buttons[i] != ((mask >> i & 1) != 0)) return false;
        return true;
    };
    auto near_to = [](float a, float v) { return a > v - 0.01f && a < v + 0.01f; };
    uint8_t full[78] = {0x31, 0x01, 0x00, 0xff, 0x80, 0x80, 0x00, 0xff, 0x77, 0x28};  // left stick left and down, R2, cross, no hat
    sign(full);
    ds::Input in;
    check(ds::decode_bt(full, sizeof full, in) == 0x31 && only(in, 1u << 0), "0x31: cross alone is GLFW's a");
    check(near_to(in.axes[0], -1) && near_to(in.axes[1], 1) && near_to(in.axes[2], 0) && near_to(in.axes[3], 0) && near_to(in.axes[4], -1) &&
              near_to(in.axes[5], 1),
          "0x31: the sticks (down positive) and the triggers (rest -1)");
    const struct {
        int byte;
        uint8_t v;
        int button;
    } one[] = {{9, 0x28, 0}, {9, 0x48, 1}, {9, 0x18, 2}, {9, 0x88, 3}, {10, 0x01, 4}, {10, 0x02, 5}, {10, 0x10, 6}, {10, 0x20, 7}, {11, 0x01, 8},
               {10, 0x40, 9}, {10, 0x80, 10}, {9, 0x00, 11}, {9, 0x02, 12}, {9, 0x04, 13}, {9, 0x06, 14}};
    bool each = true, each_simple = true;
    for (const auto& o : one) {
        uint8_t r[78] = {0x31, 0, 128, 128, 128, 128, 0, 0, 0, 8};
        r[o.byte] = o.v;
        sign(r);
        each = each && ds::decode_bt(r, sizeof r, in) == 0x31 && only(in, 1u << o.button);
        uint8_t q[10] = {0x01, 128, 128, 128, 128, 8};
        q[o.byte - 4] = o.v;
        each_simple = each_simple && ds::decode_bt(q, sizeof q, in) == 0x01 && only(in, 1u << o.button);
    }
    check(each, "0x31: each button is its own GLFW button");
    check(each_simple, "0x01: each button is its own GLFW button");
    const uint32_t kHats[9] = {1u << 11, 3u << 11, 1u << 12, 3u << 12, 1u << 13, 3u << 13, 1u << 14, 1u << 14 | 1u << 11, 0};
    bool hats = true;
    for (int h = 0; h < 9; ++h) {
        const uint8_t q[10] = {0x01, 128, 128, 128, 128, static_cast<uint8_t>(h)};
        hats = hats && ds::decode_bt(q, sizeof q, in) == 0x01 && only(in, kHats[h]);
    }
    check(hats, "the hat's eight directions and none");
    uint8_t wide[78] = {0x01, 0x00, 0x80, 0x80, 0xff, 0x28, 0x00, 0xfc, 0xff, 0x00};  // (as Windows gives it: 78 bytes; [7] a counter)
    check(ds::decode_bt(wide, sizeof wide, in) == 0x01 && only(in, 1u << 0) && near_to(in.axes[0], -1) && near_to(in.axes[3], 1) &&
              near_to(in.axes[4], 1) && near_to(in.axes[5], -1),
          "0x01 padded to 78 bytes: the sticks, the triggers, the counter's bits no button");
    uint8_t bad[78];
    std::memcpy(bad, full, sizeof bad);
    bad[9] ^= 0x10;
    ds::Input kept = in;
    check(ds::decode_bt(bad, sizeof bad, in) == 0 && ds::decode_bt(full, 77, in) == 0 && ds::decode_bt(wide, 9, in) == 0 && ds::decode_bt(wide, 0, in) == 0 &&
              std::memcmp(&kept, &in, sizeof in) == 0,
          "a damaged or short report: refused, the state kept");
    ds::BtInput bt;
    check(!bt.state(0, in), "no report yet: GLFW's state");
    bt.feed(wide, sizeof wide, 10);
    check(!bt.state(20, in), "the simple mode: GLFW's state");
    bt.feed(bad, sizeof bad, 15);
    check(!bt.state(20, in), "a damaged 0x31: still GLFW's state");
    bt.feed(full, sizeof full, 30);
    check(bt.state(40, in) && only(in, 1u << 0), "from the first 0x31 on: the reports' state");
    check(bt.state(30 + ds::BtInput::kSilentMs + 1, in) && only(in, 0) && near_to(in.axes[0], 0) && near_to(in.axes[5], -1), "silent in the full mode: nothing held");
    bt.feed(full, sizeof full, 2000);
    check(bt.state(2000, in) && only(in, 1u << 0), "heard again: its state again");

    std::printf("%s\n", g_failed == 0 ? "all passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}
