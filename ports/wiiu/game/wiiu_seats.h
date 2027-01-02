#pragma once
#include <cstdint>

namespace rac1 {
// Reserve both seats until the next solo read. A silent or disconnected
// controller leaves its player idle. The GamePad is offered after KPAD.
struct WiiuSeats {
    static constexpr uint64_t gamepad = 1ull << 48;
    uint64_t players[2] = {};

    static uint64_t controller(const uint8_t (&address)[6], int channel) {
        uint64_t id = 0;
        for (auto byte : address) id = (id << 8) | byte;
        // Some emulators do not supply a Bluetooth address.
        return id ? id : gamepad + 1 + channel;
    }

    int seat(uint64_t id) {
        for (int i = 0; i < 2; ++i) {
            if (!players[i]) players[i] = id;
            if (players[i] == id) return i + 1;
        }
        return 0;
    }
};
}
