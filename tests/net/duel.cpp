// The duel's rules (src/game/net/duel_rules.h) without the game: who fights, what counts, how it ends. Run with NDEBUG too.
#include "game/net/duel_rules.h"

#include <cstdio>
#include <cstdlib>

using namespace rac1::mp::duel;
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static Rules fight(uint32_t present = 3) {
    Rules r;
    REQUIRE(r.open(1, present));
    for (int n = 2; n <= kMax; ++n) r.answer(n, true);
    r.advance(0);
    REQUIRE(r.phase == Phase::kReady);
    REQUIRE(!r.hit(1, 2));  // (not before the countdown's end)
    for (uint32_t i = 0; i < kReady; ++i) r.advance(0);
    REQUIRE(r.fighting());
    return r;
}
static void defeat(Rules& r, int by, int on) {
    REQUIRE(r.hit(by, on));
    r.advance(Rules::bit(on));
    REQUIRE(!r.hit(by, on));  // (nothing more while he is down)
    r.advance(Rules::bit(on));
    r.advance(0);
}

int main() {
    {  // nobody else, refused, unanswered
        Rules r;
        REQUIRE(!r.open(1, 1) && r.phase == Phase::kOff);
        REQUIRE(r.open(1, 3) && !r.open(2, 3));
        r.answer(2, false);
        r.advance(0);
        REQUIRE(r.phase == Phase::kOff);
        REQUIRE(r.open(2, 3) && r.asked(1) && !r.asked(2));
        for (uint32_t i = 0; i < kAnswer; ++i) r.advance(0);
        REQUIRE(r.phase == Phase::kOff);
    }
    {  // to five, one point a defeat
        Rules r = fight();
        REQUIRE(!r.hit(1, 1) && !r.hit(1, 3) && !r.hit(0, 2) && !r.hit(1, 5));
        for (uint32_t i = 1; i < kGoal; ++i) {
            defeat(r, 1, 2);
            REQUIRE(r.score[0] == i && r.fighting());
        }
        defeat(r, 2, 1);
        defeat(r, 1, 2);
        REQUIRE(r.phase == Phase::kResult && r.winner == 1 && r.score[1] == 1);
        for (uint32_t i = 0; i < kResult; ++i) r.advance(0);
        REQUIRE(r.phase == Phase::kOff);
    }
    {  // a fall: the last hitter's while the hit is fresh, else nobody's
        Rules r = fight();
        r.advance(2);
        REQUIRE(r.score[0] == 0);
        r.advance(0);
        REQUIRE(r.hit(1, 2));
        for (uint32_t i = 0; i < kCredit; ++i) r.advance(0);
        r.advance(2);
        REQUIRE(r.score[0] == 0);
    }
    {  // both reach five on one tick: a draw; the time's end
        Rules r = fight();
        r.score = {4, 4, 0, 0};
        REQUIRE(r.hit(1, 2) && r.hit(2, 1));
        r.advance(3);
        REQUIRE(r.phase == Phase::kResult && r.winner == 0);
        r = fight();
        defeat(r, 2, 1);
        while (r.fighting()) r.advance(0);
        REQUIRE(r.winner == 2);
        r = fight();
        while (r.fighting()) r.advance(0);
        REQUIRE(r.winner == 0);
    }
    {  // leaving: three go on with two, the last one wins
        Rules r = fight(7);
        REQUIRE(r.hit(3, 1));
        r.leave(3);
        r.advance(1);
        REQUIRE(r.fighting() && r.score[2] == 0);
        r.leave(1);
        REQUIRE(r.phase == Phase::kResult && r.winner == 2);
        r.leave(2);
        REQUIRE(r.phase == Phase::kOff);
    }
    std::puts("duel: ok");
}
