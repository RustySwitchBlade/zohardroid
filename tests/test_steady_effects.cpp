/* What "Steady 60 fps" goes without when the resolution cannot go down further (app/settings/steady_effects.h). */
#include "steady_effects.h"

#include "ztest.h"

namespace {

/* A phone whose chip takes a time for each part that is on, and for the rest. The pictures follow from it. */
struct Phone {
    double rest = 8, part[STEADY_PARTS] = {4.7, 3, 3, 0, 3.5, 2, 0};
    bool chosen[STEADY_PARTS] = {true, true, true, false, true, true, true};
    double processor = 10; /* ms of a picture */
    double vertices_there = 4; /* more of it with the vertices on the processor */
    double clock = 1; /* 2: half as fast */
    bool lines_left = false;

    SteadyLoad second(const SteadyEffects &s) const {
        SteadyLoad l;
        l.seconds = 1;
        l.lines_left = lines_left;
        double chip = rest;
        for (int k = 0; k < STEADY_PARTS; k++) {
            const bool drawn = chosen[k] && !steady_without(s, static_cast<SteadyPart>(k));
            l.parts[k].on = drawn;
            l.parts[k].ms = drawn ? part[k] * clock : 0;
            chip += drawn ? part[k] : 0;
        }
        l.graphics_ms = chip * clock;
        const double work = processor + (steady_without(s, STEADY_VERTICES) ? vertices_there : 0);
        const double longest = l.graphics_ms > work ? l.graphics_ms : work;
        l.pictures = longest > 1000.0 / 60 ? 1000.0 / longest : 60;
        return l;
    }
};

/* The seconds until the pictures are on time and stay so for ten, or -1. */
int seconds_to_60(SteadyEffects &s, const Phone &p, int most) {
    int good = 0;
    for (int k = 0; k < most; k++) {
        const SteadyLoad l = p.second(s);
        good = l.pictures >= 59.9 ? good + 1 : 0;
        if (good == 10)
            return k - 9;
        steady_effects_turn(s, l);
    }
    return -1;
}

} // namespace

int main() {
    /* The phone of issue 4: late with everything on. It is on time within seconds, and not without more than it takes. */
    {
        SteadyEffects s;
        Phone p;
        const int took = seconds_to_60(s, p, 60);
        ZTEST_CHECK(took >= 0 && took <= 10);
        ZTEST_CHECK(steady_without(s, STEADY_VERTICES) && steady_without(s, STEADY_OCCLUSION));
        ZTEST_CHECK(!steady_without(s, STEADY_LIGHT));
        ZTEST_CHECK(p.second(s).graphics_ms <= 0.94 * 1000 / 60);
        /* A movie at 30 pictures a second does not look like a slow processor. */
        SteadyLoad movie = p.second(s);
        movie.pictures = 30;
        movie.graphics_ms = 3;
        for (int k = 0; k < 600; k++)
            ZTEST_CHECK(!steady_effects_turn(s, movie));
        ZTEST_CHECK(steady_without(s, STEADY_VERTICES) && !s.vertices_stay);
        /* Nor does one that stumbles now and then, or runs a little slower. */
        for (int k = 0; k < 600; k++) {
            movie.pictures = k % 30 == 0 ? 28 : k % 30 == 1 ? 40 : k < 300 ? 30 : 25;
            ZTEST_CHECK(!steady_effects_turn(s, movie));
        }
        ZTEST_CHECK(steady_without(s, STEADY_VERTICES) && !s.vertices_stay);
    }
    /* A chip that keeps up loses nothing, whatever is on. */
    {
        SteadyEffects s;
        Phone p;
        p.rest = 1;
        p.part[STEADY_SHADOWS] = 1;
        for (int k = 0; k < 1000; k++)
            ZTEST_CHECK(!steady_effects_turn(s, p.second(s)));
        ZTEST_CHECK_EQ(s.without, 0u);
    }
    /* A chip that is nearly full and on time is left alone. */
    {
        SteadyEffects s;
        Phone p;
        p.rest = 16.2 - 4.7 - 3 - 3 - 3.5 - 2;
        ZTEST_CHECK_EQ(seconds_to_60(s, p, 60), 0);
        ZTEST_CHECK_EQ(s.without, 0u);
    }
    /* While fewer lines are left to try, only the vertices move, which nobody sees. */
    {
        SteadyEffects s;
        Phone p;
        p.lines_left = true;
        for (int k = 0; k < 100; k++)
            steady_effects_turn(s, p.second(s));
        ZTEST_CHECK_EQ(s.without, 1u << STEADY_VERTICES);
    }
    /* Vertices that take the chip little stay on it. */
    {
        SteadyEffects s;
        Phone p;
        p.part[STEADY_VERTICES] = 1;
        ZTEST_CHECK(seconds_to_60(s, p, 60) >= 0);
        ZTEST_CHECK(!steady_without(s, STEADY_VERTICES));
    }
    /* A processor that does not keep up with them gives them back, once and for all. */
    {
        SteadyEffects s;
        Phone p;
        p.vertices_there = 12;
        int moved = 0;
        bool there = false;
        for (int k = 0; k < 600; k++) {
            steady_effects_turn(s, p.second(s));
            const bool now = steady_without(s, STEADY_VERTICES);
            moved += now && !there;
            there = now;
        }
        ZTEST_CHECK_EQ(moved, 1);
        ZTEST_CHECK(!there && s.vertices_stay);
        ZTEST_CHECK(p.second(s).pictures >= 59.9);
        /* Also one that they make very slow. */
        s = SteadyEffects{};
        p.vertices_there = 40;
        for (int k = 0; k < 100; k++)
            steady_effects_turn(s, p.second(s));
        ZTEST_CHECK(!steady_without(s, STEADY_VERTICES) && s.vertices_stay);
    }
    /* A processor that is late by itself is no reason to leave an effect out. */
    {
        SteadyEffects s;
        Phone p;
        p.rest = 1;
        p.part[STEADY_VERTICES] = 0;
        p.chosen[STEADY_VERTICES] = false;
        p.chosen[STEADY_SHADOWS] = false;
        p.processor = 25;
        for (int k = 0; k < 100; k++)
            steady_effects_turn(s, p.second(s));
        ZTEST_CHECK_EQ(s.without, 0u);
    }
    /* A phone that cools gets its effects back, the last one that went first. */
    {
        SteadyEffects s;
        Phone p;
        p.clock = 1.2;
        ZTEST_CHECK(seconds_to_60(s, p, 60) >= 0);
        const uint32_t hot = s.without;
        p.clock = 0.5;
        uint32_t before = s.without;
        for (int k = 0; k < 600; k++) {
            if (!steady_effects_turn(s, p.second(s)))
                continue;
            const uint32_t back = before & ~s.without;
            ZTEST_CHECK(back != 0 && (s.without & ~before) == 0);
            ZTEST_CHECK(back > (s.without & ~1u)); /* none that went later is still away */
            before = s.without;
        }
        ZTEST_CHECK(hot != 0);
        ZTEST_CHECK_EQ(s.without & ~(1u << STEADY_VERTICES), 0u);
    }
    /* A part that never fits is tried ever more seldom: in an hour a handful of times, not every half minute. */
    {
        SteadyEffects s;
        Phone p;
        p.part[STEADY_SMOOTHING] = 0; /* no time of its own is known, so that its return looks as if it fitted */
        p.part[STEADY_GLOW] = 0;
        p.part[STEADY_SHADOWS] = 0;
        p.rest = 12;
        int changes = 0;
        for (int k = 0; k < 3600; k++) {
            SteadyLoad l = p.second(s);
            /* The light per pixel takes 6 ms that no pass of its own shows. */
            if (!steady_without(s, STEADY_LIGHT)) {
                l.graphics_ms += 6;
                l.pictures = 1000.0 / l.graphics_ms > 60 ? 60 : 1000.0 / l.graphics_ms;
            }
            changes += steady_effects_turn(s, l);
        }
        ZTEST_CHECK(changes < 40);
    }
    ZTEST_END();
}
