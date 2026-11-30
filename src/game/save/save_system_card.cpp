// The save system's calls on the game's side (save_system.h): the port's items of a slot through the virtual card.
#include <game/save/save_system.h>

#include <game/lib/libmc.h>
#include <runtime/kernel/ee_memory.h>

namespace rac1::save_system {

namespace {
// orig: (host) the card path of slot `slot`'s items: the game's directory (0x13d1d0, "/BASCUS-97199RATCHET": the name the
// game made from the disc's serial) + "/save<N>.pc"
std::string items_path(int slot) {
    std::string dir;
    for (uint32_t a = 0x0013d1d0; dir.size() < 64; ++a) {
        const char c = static_cast<char>(ee_read<uint8_t>(a));
        if (c == 0) break;
        dir += c;
    }
    return dir + "/save" + std::to_string(slot) + ".pc";
}
}  // namespace

// orig: (host) see save_system.h
bool items_write(int slot, const std::vector<uint8_t>& bytes) { return mc_card_file_write(items_path(slot), bytes); }

// orig: (host) see save_system.h
bool items_read(int slot, std::vector<uint8_t>& out) { return mc_card_file_read(items_path(slot), out); }

}  // namespace rac1::save_system
