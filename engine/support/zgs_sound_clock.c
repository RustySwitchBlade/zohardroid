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
    uint64_t ahead_ns;   /* how far the clock went on without the device */
    int alone;           /* it goes on without the device now */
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
#define CATCH_UP_PART 8

/* The device's time dev_now, or the host timer's while that stands still. Never runs backward. */
static uint64_t device_clock_ns(uint64_t dev_now, uint64_t now) {
    uint64_t value = dev_now > state.dev_first ? dev_now - state.dev_first : 0;

    if (value > state.dev_value) {
        const uint64_t late = (value - state.dev_value) / CATCH_UP_PART;
        if (state.alone)
            zlog_write(zlog_channel("audio"), ZLOG_INFO, "the sound of the movie plays again, %.1f s behind: it catches up",
                       (double)state.ahead_ns / 1e9);
        state.alone = 0;
        state.ahead_ns -= late < state.ahead_ns ? late : state.ahead_ns;
        state.dev_value = value;
        state.still_ns = 0;
    } else if (state.asked_at != 0 && now > state.asked_at && now - state.asked_at <= PAUSE_GAP_NS) {
        const uint64_t step = now - state.asked_at;
        state.still_ns += step;
        if (state.still_ns > SOUND_LOST_NS) {
            if (!state.alone)
                zlog_write(zlog_channel("audio"), ZLOG_WARN,
                           "the sound has stopped during a movie: the movie goes on without it");
            state.alone = 1;
            state.ahead_ns += (uint64_t)((double)step * za_dev_effective_rate());
        }
    }
    state.asked_at = now;
    value = state.dev_value + state.ahead_ns;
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
        state.dev_value = state.still_ns = state.ahead_ns = 0;
        state.alone = 0;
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

int zgs_sound_clock_following(void) {
    return state.owner != 0;
}
