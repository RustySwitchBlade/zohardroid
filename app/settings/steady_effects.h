/* What "Steady 60 fps" (video.steady_60) goes without when fewer lines are not enough: which of the player's effects are
 * left out for now, in which order, and when each comes back. Only the decision, from the figures of a second: display.cpp
 * applies it. The player's settings keep their values. */
#ifndef ZOHAR_APP_STEADY_EFFECTS_H
#define ZOHAR_APP_STEADY_EFFECTS_H

#include <algorithm>
#include <cstdint>

/* In the order in which they go: first what is not seen at all, then what is missed least. */
enum SteadyPart {
    STEADY_VERTICES = 0, /* the models' vertices on the graphics chip: they go to the processor, with the same picture */
    STEADY_OCCLUSION,
    STEADY_SMOOTHING, /* the anti-aliasing */
    STEADY_FOCUS,     /* the depth of field */
    STEADY_SHADOWS,   /* the dynamic shadows: the original's come in their place */
    STEADY_GLOW,      /* the glow and the lens flares */
    STEADY_LIGHT,     /* the light per pixel and the materials: the original's light per vertex comes in its place */
    STEADY_PARTS
};

/* The figures of a second of play. */
struct SteadyLoad {
    double seconds = 0;
    double pictures = 0;    /* a second */
    double graphics_ms = 0; /* of a picture on the graphics chip, all of it */
    bool lines_left = false; /* the resolution can still go down, which comes before the effects */
    struct Part {
        bool on = false; /* it is drawn now */
        double ms = 0;   /* its own passes, in graphics_ms: 0 where it has none of its own */
    } parts[STEADY_PARTS];
};

struct SteadyEffects {
    uint32_t without = 0; /* the parts left out, a bit each */
    double late = 0, good = 0, slow = 0, settle = 3; /* seconds */
    double wait = 30;     /* the seconds without a late one after which a part comes back */
    double returned = 1e9; /* the seconds since one came back */
    double saved[STEADY_PARTS] = {}; /* what each took when it was left out, ms */
    bool vertices_stay = false; /* the processor was too slow for them */
};

inline bool steady_without(const SteadyEffects &s, SteadyPart part) {
    return (s.without >> part & 1u) != 0;
}

/* Takes the figures of a second and decides. True when without has changed. */
inline bool steady_effects_turn(SteadyEffects &s, const SteadyLoad &l) {
    constexpr double kPicture = 1000.0 / 60.0;
    constexpr double kSettle = 1.5;        /* the seconds after a change that count for nothing: pictures of both kinds */
    constexpr double kLeastVertices = 2.5; /* ms on the chip from which the vertices are worth moving */
    constexpr double kRoom = 0.88;         /* the part of a picture's time that the chip may take after a change */
    constexpr double kTrial = 300;         /* as kSteadyTrial in display.cpp: the clock follows the load */
    if (l.pictures <= 0 || l.graphics_ms <= 0)
        return false;
    s.returned += l.seconds;
    if (s.settle > 0) {
        s.settle -= l.seconds;
        return false;
    }
    const auto change = [&s](uint32_t without) {
        s.without = without;
        s.late = s.good = s.slow = 0;
        s.settle = kSettle;
        return true;
    };
    /* As display_steady_turn judges it: the chip is the reason only when it is busy most of the time. An effect that goes
     * is seen, unlike a step of the resolution: only for pictures that do come late, not for a chip that is nearly full. */
    const bool chip = l.graphics_ms > 0.78 * 1000.0 / l.pictures;
    const bool late = chip && l.pictures < 57.0;
    /* A movie and the scenes that the game itself draws at 30 say nothing about the processor. */
    if (!chip && l.pictures > 23.5 && l.pictures < 31.5) {
        s.slow = 0;
        return false;
    }
    if (steady_without(s, STEADY_VERTICES) && !chip && l.pictures < 57.0) {
        /* The chip has time again and the pictures are late all the same: the processor does not keep up with them. */
        s.slow += l.seconds;
        s.good = 0;
        if (s.slow < 4)
            return false;
        s.vertices_stay = true;
        return change(s.without & ~(1u << STEADY_VERTICES));
    }
    s.slow = 0;
    if (!late) {
        s.late = 0;
        s.good += l.seconds;
        if (s.good < s.wait)
            return false;
        /* The last one that went is the first that comes back. The vertices stay where they are: nobody sees it. */
        for (int part = STEADY_PARTS - 1; part > STEADY_VERTICES; part--) {
            if (!steady_without(s, static_cast<SteadyPart>(part)))
                continue;
            if (l.graphics_ms + s.saved[part] > kRoom * kPicture && (s.good < kTrial || l.graphics_ms > 0.94 * kPicture))
                return false;
            s.returned = 0;
            return change(s.without & ~(1u << part));
        }
        return false;
    }
    s.good = 0;
    s.late += l.seconds;
    if (s.late < 3)
        return false;
    uint32_t without = s.without;
    double left = l.graphics_ms;
    for (int part = 0; part < STEADY_PARTS && left > kRoom * kPicture; part++) {
        if (!l.parts[part].on || (without >> part & 1u) || (part > STEADY_VERTICES && l.lines_left) ||
            (part == STEADY_VERTICES && (s.vertices_stay || l.parts[part].ms < kLeastVertices)))
            continue;
        without |= 1u << part;
        s.saved[part] = l.parts[part].ms;
        /* A part without a time of its own takes some: the next is only asked for when it was not enough. */
        left -= l.parts[part].ms > 0 ? l.parts[part].ms : l.graphics_ms;
    }
    if (without == s.without)
        return false;
    /* What had just come back did not fit: the next try waits longer, so that nothing comes and goes all the time. */
    if (s.returned < 60)
        s.wait = std::min(s.wait * 2, 600.0);
    return change(without);
}

#endif
