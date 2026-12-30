/* The frame clock that follows the sound of a movie (engine/zgs_sound_clock.h). */
#include "engine/zgs_sound_clock.h"

#include "zohar/za_dev.h"
#include "zohar/zlog.h"
#include "zohar/zp.h"
#include "zohar/zrt.h"

static struct {
    const void *owner; /* the movie the clock follows, or null */
    ZgsSoundClockBank bank;
    ZrtClockMode previous;
    int use_dev;         /* following za_dev_rendered_ns() instead of raw bank render bursts */
    uint64_t dev_first;  /* za_dev_rendered_ns() origin when the clock attached to the device */
    uint64_t dev_value;  /* the device's time since then, as read last */
    uint64_t still_ns;   /* host time for which the device's time has not moved */
    uint64_t ahead_ns;   /* how far the movie is ahead of its sound: the clock went on without the device */
    uint64_t apart_ns;   /* the same for the time in which the movie was paused */
    uint64_t back_ns;    /* how much of the device's time has come since it moves again */
    int alone;           /* the clock goes on without the device now */
    int paused;          /* zgs_sound_clock_pause */
    uint64_t rendered;   /* the voice bank's frame count seen last (fallback without audio device) */
    uint64_t asked_at;   /* host time of the last reading, 0 before the first */
    double carried_ns;   /* scaled host time carried since rendered last changed */
    uint64_t first;      /* the frame count when the clock was taken */
    uint64_t last;       /* the value returned last */
} state;

/* Readings further apart than this, with no sound mixed between them, span a pause of the
 * program: the frames wait for the clock at least once a frame while a movie plays. */
#define PAUSE_GAP_NS 100000000ull

/* A device whose time stands still for longer than this has lost its sound: the system no longer asks for any, which
 * Android can do without a word, or the thread that mixes it hangs. The clock goes on with the host timer then, or the
 * movie and with it the whole game would wait for ever: a phone stood still at a movie's first picture until the player
 * closed the game. When the sound is back it is late by that time, and the clock lets it catch up: it takes this part of
 * the sound's time off until the two are together again. */
#define SOUND_LOST_NS 300000000ull
#define SOUND_BACK_NS 400000000ull
#define SOUND_BLOCK_NS 120000000ull
#define CATCH_UP_PART 8

/* The device's time dev_now, or the host timer's while that stands still. Never runs backward. */
static uint64_t device_clock_ns(uint64_t dev_now, uint64_t now) {
    uint64_t value = dev_now > state.dev_first ? dev_now - state.dev_first : 0;
    const uint64_t moved = value > state.dev_value ? value - state.dev_value : 0;
    /* A longer gap between two readings is a pause of the program. */
    const uint64_t passed = state.asked_at != 0 && now > state.asked_at && now - state.asked_at <= PAUSE_GAP_NS
                                ? now - state.asked_at
                                : 0;
    /* While the movie is paused neither it nor its sound goes on: what the clock is ahead by then is nothing that the
     * sound has to catch up. */
    uint64_t *lead = state.paused ? &state.apart_ns : &state.ahead_ns;

    state.asked_at = now;
    state.dev_value += moved;
    state.still_ns = moved != 0 ? 0 : state.still_ns + passed;
    if (!state.alone) {
        if (moved != 0) {
            /* Not in fast forward or slow motion, whose control compares the picture's pace with the sound's. */
            const uint64_t late = moved / CATCH_UP_PART;
            if (!state.paused && za_dev_speed_scale() == 1.0)
                state.ahead_ns -= late < state.ahead_ns ? late : state.ahead_ns;
        } else if (state.still_ns > SOUND_LOST_NS) {
            state.alone = 1;
            state.back_ns = 0;
            zlog_write(zlog_channel("audio"), ZLOG_WARN, "the sound has stopped during a movie: the movie goes on without it");
        }
    } else {
        const uint64_t step = (uint64_t)((double)passed * za_dev_effective_rate());
        const uint64_t back = moved > step ? moved - step : 0;
        *lead += step > moved ? step - moved : 0;
        *lead -= back < *lead ? back : *lead;
        /* An output that was just opened takes a few blocks at once, also when the system then asks for no more. */
        state.back_ns = state.still_ns > SOUND_BLOCK_NS ? 0 : state.back_ns + moved;
        if (state.back_ns >= SOUND_BACK_NS) {
            state.alone = 0;
            zlog_write(zlog_channel("audio"), ZLOG_INFO, "the sound of the movie plays again, %.1f s behind: it catches up",
                       (double)state.ahead_ns / 1e9);
        }
    }
    value = state.dev_value + state.ahead_ns + state.apart_ns;
    if (value < state.last)
        value = state.last;
    state.last = value;
    return value;
}

/* The time source of the frame clock: when a real-time audio device is open, follows
 * za_dev_rendered_ns() directly so fast-forwarded movies advance smoothly with ZaStretch's
 * output timeline (avoiding 88-126 ms lookahead bursts from za_bank_frames_rendered and staying
 * locked to speed_control.cpp). When no device is open (e.g. unit tests), falls back to the
 * voice bank's mixed frame count carried on with the host timer. Never runs backward. */
static uint64_t sound_clock_ns(void *user) {
    uint64_t dev_now = za_dev_rendered_ns();
    uint64_t value;

    (void)user;
    if (dev_now != 0) {
        if (!state.use_dev) {
            state.use_dev = 1;
            state.dev_first = dev_now > state.last ? dev_now - state.last : 0;
            state.dev_value = state.last;
        }
        return device_clock_ns(dev_now, zp_time_ns());
    }
    {
        ZaBank *bank = state.bank != 0 ? state.bank() : 0;
        uint64_t now = zp_time_ns();
        uint64_t rendered = bank != 0 ? za_bank_frames_rendered(bank) : state.rendered;

        if (rendered != state.rendered) {
            state.rendered = rendered;
            state.carried_ns = 0.0;
        } else if (state.asked_at != 0 && now > state.asked_at) {
            uint64_t step = now - state.asked_at;
            if (step <= PAUSE_GAP_NS)
                state.carried_ns += (double)step * za_dev_effective_rate();
        }
        state.asked_at = now;
        value = (rendered - state.first) * 1000000000ull / ZA_OUTPUT_RATE + (uint64_t)state.carried_ns;
        if (value < state.last)
            value = state.last;
        state.last = value;
        return value;
    }
}

void zgs_sound_clock_follow(const void *owner, int follow, ZgsSoundClockBank bank) {
    ZaBank *voices = bank != 0 ? bank() : 0;

    if (follow) {
        uint64_t dev_now;
        if (state.owner != 0 || owner == 0 || voices == 0 || zrt_clock_mode() == ZRT_CLOCK_STEP)
            return;
        dev_now = za_dev_rendered_ns();
        state.owner = owner;
        state.bank = bank;
        state.previous = zrt_clock_mode();
        state.use_dev = dev_now != 0;
        state.dev_first = dev_now;
        state.dev_value = state.still_ns = state.ahead_ns = state.apart_ns = state.back_ns = 0;
        state.alone = state.paused = 0;
        state.first = state.rendered = za_bank_frames_rendered(voices);
        state.asked_at = zp_time_ns();
        state.carried_ns = 0.0;
        state.last = 0;
        zrt_clock_set_audio_source(sound_clock_ns, 0);
        zrt_clock_set_mode(ZRT_CLOCK_AUDIO);
        return;
    }
    if (state.owner == 0 || (owner != 0 && owner != state.owner))
        return;
    state.owner = 0;
    /* The mode is given back unless somebody else changed it in the meantime. */
    if (zrt_clock_mode() == ZRT_CLOCK_AUDIO)
        zrt_clock_set_mode(state.previous);
    zrt_clock_set_audio_source(0, 0);
}

void zgs_sound_clock_pause(const void *owner, int paused) {
    if (state.owner != 0 && (owner == 0 || owner == state.owner))
        state.paused = paused != 0;
}

int zgs_sound_clock_following(void) {
    return state.owner != 0;
}
