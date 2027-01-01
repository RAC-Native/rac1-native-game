#include <game/render/extrap_clock.h>
#include <cstdio>

int main() {
    rac1::ps2fpu::enter_ee_rounding();
    rac1::extrap_pose::Clock c;
    int failures = 0;
    auto expect = [&](const char* name, float fraction, float expected, bool boundary = false) {
        float value = -1;
        bool crossed = false;
        const bool ok = c.advance(fraction, value, crossed);
        if (ok != (expected >= 0) || (ok && (value != expected || crossed != boundary))) {
            std::fprintf(stderr, "%s: %.8g crossing %d, advanced %d\n", name, value, crossed, ok);
            ++failures;
        }
    };
    c.speed = 2;
    expect("zero rate", .5f, -1);
    c.rate = .25f;
    expect("unchanged", 0, -1);
    expect("regular", .5f, .25f);
    c.blend = true;
    expect("clip change", .5f, .125f);
    c.speed = 0;
    expect("stopped", .5f, -1);
    c.speed = 1;
    c.next_rate = .5f;
    c.pos = .875f;
    expect("edge", .5f, 0, true);
    expect("rescale", 1, .25f, true);
    c.hero = true;
    c.table = true;
    c.scripted = 1;
    expect("script", .5f, .9375f);
    expect("script end", 1, 0, true);
    c.table = false;
    c.pos = .7421875f;
    expect("hero snap", 1, 0, true);
    c.reset = true;
    c.pos = .875f;
    expect("hero redirect", 1, 0, true);
    c.hero = c.reset = c.blend = false;
    c.speed = -1;
    c.reverse = true;
    c.pos = .125f;
    expect("backwards", 1, .75f, true);
    c.reverse = false;
    c.speed = 8;
    expect("missing second neighbour", 1, -1);
    return failures != 0;
}
