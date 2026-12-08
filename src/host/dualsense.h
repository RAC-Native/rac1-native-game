#pragma once
// src/host/dualsense.h — the DualSense's output report, written to the pad directly (#10). Host code, not a port.
//
// The kernel's force feedback (and XInput) give a pad two rumble strengths and nothing more. The DualSense takes one
// output report that also sets its adaptive triggers and its light bar, so the game writes that report itself, in
// the layout the kernel's hid-playstation (dualsense_output_report_common) and SDL (DS5EffectsState_t) use:
// - USB: report 0x02, 63 bytes: [0] 0x02, [1..47] the common part, the rest 0;
// - Bluetooth: report 0x31, 78 bytes: [0] 0x31, [1] the sequence number << 4, [2] the tag 0x10, [3..49] the common
//   part, [74..77] the CRC-32 (little-endian) of the byte 0xa2 followed by bytes 0..73.
// The common part (offsets from its start):
//   +0 valid_flag0: 0x01 compatible vibration (the old firmwares' rumble), 0x02 haptics select (the two actuators
//      driven as rumble motors, not by the audio haptics), 0x04 the right trigger's effect, 0x08 the left one's;
//   +1 valid_flag1: 0x04 the light bar's colour;
//   +2 the right actuator, +3 the left one (0..255; the kernel's weak and strong motors);
//   +10..+20 the right trigger's effect (R2), +21..+31 the left one's (L2): a mode and its parameters;
//   +38 valid_flag2: 0x04 compatible vibration 2 (the rumble of the firmwares from 2.21 on, and of the DualSense Edge);
//   +44..+46 the light bar's red, green, blue.
// The trigger effects used are the simple ones (as SDL's test program and the community's notes name them):
//   0x05 off; 0x01 resistance [position, force]; 0x02 a section [start, end, force] (the trigger stiff between the two
//   positions, then giving way: a weapon's click); 0x06 vibration [frequency in Hz, amplitude, position].
//
// Where the report goes:
// - Linux: the pad's hidraw node (/dev/hidraw*, found by the bus, vendor and product of GLFW's GUID in
//   /sys/class/hidraw/*/device/uevent). Steam's and the systems' udev rules (uaccess) usually give the seated user
//   access to a DualSense's node; without it the log says so and the kernel's force feedback is used instead;
// - Windows: the HID device (SetupAPI and hid.dll, loaded when first needed), WriteFile with the device's output
//   report length; XInput stays for the Xbox pads;
// - (testing) RAC1_DUALSENSE_OUT=<file>: the reports appended to that file instead (USB layout), and a DualSense taken
//   as connected, in headless runs too.

//
// The input, on Windows over Bluetooth (#191). The pad starts in its simple mode (input report 0x01). An output report
// 0x31, or the read of some feature reports, turns it to the full one (input report 0x31) until it is turned off, and
// DirectInput, which GLFW reads the pad through, does not decode that one: the pad then plays dead, or holds for ever
// what it held. So the game reads the HID device itself (a handle of its own) and takes the pad's state from it from the
// first 0x31 on; until then GLFW's state is used. Without that handle no output report is sent over Bluetooth.
// The input reports' layout (hid-playstation's dualsense_input_report, SDL's PS5StatePacket / PS5SimpleStatePacket):
// - 0x31, 78 bytes: [2..5] the sticks (left x, y, right x, y), [6] L2, [7] R2, [9] the hat (low 4 bits: 0 up, clockwise, 8
//   none), square 0x10, cross 0x20, circle 0x40, triangle 0x80, [10] L1 R1 L2 R2 Create Options L3 R3 (bit 0 on), [11] PS
//   0x01, [74..77] the CRC-32 (little-endian) of the byte 0xa1 followed by bytes 0..73;
// - 0x01 (simple), 10 bytes: [1..4] the sticks, [5..7] the buttons as 0x31's [9..11], [8] L2, [9] R2. (Windows pads it to
//   the device's longest report.)

#include <cstddef>
#include <cstdint>
#include <string>

namespace rac1::dualsense {

struct Trigger {
    uint8_t mode = 0x05;           // the report's mode byte (0x05 off)
    uint8_t p[10] = {};            // its parameters
};

struct State {
    uint8_t left = 0, right = 0;   // the actuators
    Trigger r2, l2;                // the triggers' effects
    bool triggers = false;         // the triggers' effects sent (valid_flag0 0x04 | 0x08)
    bool lightbar = false;         // the light bar's colour sent (valid_flag1 0x04)
    uint8_t red = 0, green = 0, blue = 0;
    bool vibration_v2 = true;      // the firmware's rumble (valid_flag2 0x04), else the old one (valid_flag0 0x01)
};

constexpr size_t kUsbSize = 63, kBtSize = 78;

// orig: (host) a trigger effect: 0 off, 1 resistance (a position, b force), 2 section (a start, b end, c force), 3
// vibration (a frequency in Hz, b amplitude, c position)
Trigger trigger(int kind, uint8_t a, uint8_t b, uint8_t c);

// orig: (host) the CRC-32 (IEEE 802.3, reflected, as zlib's crc32: initial 0xffffffff, final xor) of `n` bytes,
// continuing `crc` (0 to start)
uint32_t crc32(uint32_t crc, const uint8_t* p, size_t n);

// orig: (host) the 47 bytes of the common part
void common(const State& s, uint8_t* out);
// orig: (host) the USB report (kUsbSize bytes)
void report_usb(const State& s, uint8_t* out);
// orig: (host) the Bluetooth report (kBtSize bytes), `seq` its sequence number (0..15)
void report_bt(const State& s, uint8_t seq, uint8_t* out);

// orig: (host) whether GLFW's GUID `guid` is a DualSense (Sony 054c, product 0ce6, or 0df2 the Edge)
bool is_dualsense(const std::string& guid);

// orig: (host) the DualSense whose GLFW GUID is `guid` opened: false when there is no such device or no access (the
// reason logged once a pad)
bool open(const std::string& guid);
// orig: (host) the report for `s` written to the device opened (only when it differs from the last one written)
bool write(const State& s);
// orig: (host) the device let go
void close();
// orig: (host) the light bar's colour before the game took it (the kernel's LED, or its default blue)
void lightbar_neutral(uint8_t& r, uint8_t& g, uint8_t& b);

// --- The input over Bluetooth (above) ---
struct Input {
    bool buttons[15] = {};                        // by GLFW_GAMEPAD_BUTTON_*
    float axes[6] = {0, 0, 0, 0, -1.0f, -1.0f};   // by GLFW_GAMEPAD_AXIS_* (triggers rest at -1)
};
// orig: (host) a Bluetooth input report decoded: its id (0x01, 0x31), or 0 when it is neither or is damaged (`out` kept)
int decode_bt(const uint8_t* p, size_t n, Input& out);

// The reports as they come: whether they are to be used instead of GLFW's state, and the state they give
class BtInput {
public:
    static constexpr uint64_t kSilentMs = 500;  // the full mode sends all the time: a pad silent this long holds nothing
    // orig: (host) a report read at `ms`: decode_bt's result
    int feed(const uint8_t* p, size_t n, uint64_t ms);
    // orig: (host) the pad's state at `ms` in `out`; false while the pad is in the simple mode (GLFW's state holds)
    bool state(uint64_t ms, Input& out) const;
    bool full() const { return full_; }  // a 0x31 was read

private:
    Input in_;
    bool full_ = false;
    uint64_t last_ = 0;
};

// orig: (host) Windows, once a game frame (main thread): the DualSense in GLFW's slot (its GUID; "" none: let go) read when
// it is a Bluetooth one. True: `out` is its state, instead of GLFW's. Elsewhere, over USB or with RAC1_DUALSENSE_BT=0: false
bool input_poll(const std::string& guid, Input& out);
// orig: (host) the input's device let go
void input_close();

}  // namespace rac1::dualsense
