#include <game/net/clank_look.h>

#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    using namespace rac1::mp::clank_look;
    rac::net::Roster roster;
    for (uint8_t i = 0; i < 3; ++i) {
        rac::net::SessionPlayer p;
        p.slot = p.member = i;
        roster.players.push_back(p);
    }
    Looks looks{};
    const std::string stamp = "0123456789abcdef:";
    const std::string longest = stamp + std::string(rac::net::kMaxLookSize - stamp.size(), 'a');
    auto msg = encode(1, longest);
    CHECK(msg.size() == 98);
    CHECK(receive(looks, msg, roster, 0, 1));
    CHECK(looks[1] == longest);
    CHECK(!receive(looks, msg, roster, 0, 1));  // unchanged
    const auto clear = encode(1, "");
    CHECK(!receive(looks, clear, roster, 0, 2));  // another guest's slot
    CHECK(!receive(looks, clear, roster, 1, 0));  // local slot
    CHECK(!receive(looks, clear, roster, 2, 1));  // untrusted relay
    CHECK(receive(looks, clear, roster, 2, 0));
    CHECK(looks[1].empty());
    for (size_t n = 0; n < msg.size(); ++n)
        CHECK(!receive(looks, std::span(msg).first(n), roster, 0, 1));
    CHECK(encode(1, longest + "x").empty());
    CHECK(encode(4, longest).empty());
    CHECK(!receive(looks, encode(3, longest), roster, 0, 1));  // absent
    for (int i : {0, 1, 2, 18, 19}) {
        auto bad = msg;
        bad[i] = i == 19 ? 0 : 255;
        CHECK(!receive(looks, bad, roster, 0, 1));
    }
    msg.push_back('b');
    ++msg[1];
    CHECK(!receive(looks, msg, roster, 0, 1));
    CHECK(!receive(looks, std::vector<uint8_t>(65536), roster, 0, 1));
    CHECK(!valid(stamp) && !valid(":original") && !valid(stamp + "a/b") && !valid(stamp + "a:b"));
    CHECK(looks == Looks{});
    CHECK(receive(looks, encode(1, stamp + "blue"), roster, 2, 0));
    CHECK(receive(looks, clear, roster, 0, 1));
    return 0;
}
