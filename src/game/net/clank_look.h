#pragma once

#include <rac/net/session.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rac1::mp::clank_look {

inline constexpr char capability[] = "rac1.clank";
using Looks = std::array<std::string, 4>;

// Reliable, independent of the legacy roster look. Empty means the original.
// The session authenticates the sending member, never take that from the body.
inline bool valid(std::string_view look) {
    if (look.empty()) return true;
    if (look.size() < 18 || look.size() > rac::net::kMaxLookSize || look[16] != ':') return false;
    for (char c : look.substr(0, 16))
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) return false;
    for (unsigned char c : look.substr(17))
        if (c < 32 || c == 127 || c == ':' || c == '/' || c == '\\') return false;
    return true;
}

inline std::vector<uint8_t> encode(uint8_t slot, std::string_view look) {
    if (slot >= 4 || !valid(look)) return {};
    std::vector<uint8_t> body{slot, static_cast<uint8_t>(look.size())};
    body.insert(body.end(), look.begin(), look.end());
    return body;
}

inline bool receive(Looks& looks, std::span<const uint8_t> body, const rac::net::Roster& roster,
                    uint8_t self, uint8_t sender) {
    if (body.size() < 2 || body.size() > 2 + rac::net::kMaxLookSize ||
        body[0] >= looks.size() || body[1] != body.size() - 2 || sender == self) return false;
    const std::string_view look(reinterpret_cast<const char*>(body.data() + 2), body[1]);
    if (!valid(look)) return false;
    for (const auto& p : roster.players) {
        if (p.slot != body[0] || p.member == self) continue;
        // Only the session host can forward another member's choice.
        if (sender != (self == rac::net::kHostMember ? p.member : rac::net::kHostMember)) return false;
        if (looks[p.slot] == look) return false;
        looks[p.slot] = look;
        return true;
    }
    return false;
}

}  // namespace rac1::mp::clank_look
