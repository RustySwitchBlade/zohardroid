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
    uint64_t rendered;   /* the voice bank's frame count seen last (fallback without audio device) */
    uint64_t asked_at;   /* host time of the last reading, 0 before the first */
    double carried_ns;   /* scaled host time carried since rendered last changed */
    uint64_t first;      /* the frame count when the clock was taken */
    uint64_t last;       /* the value returned last */
    /* The device's position seen last, since when (host time) it stands there, when it was looked at last, and the host
     * time put in for a sound that stands: since it stopped now, and in all. */
    uint64_t dev_seen, dev_seen_at, dev_asked_at;
    double stood_ns;
    uint64_t made_up_ns;
    int stands;
} state;

/* The frames of a movie wait for its sound. When the output asks for no sound any more, or the thread that mixes it
 * hangs, they would wait for ever: the game stood still at a movie's first picture on a phone until the player closed it.
 * So a sound that has not moved for this long is taken for stopped, and the movie goes on by the host's timer. Longer than
 * any delay of a sound that plays. */
#define SOUND_STANDS_NS 1000000000ull

/* Readings further apart than this, with no sound mixed between them, span a pause of the
 * program: the frames wait for the clock at least once a frame while a movie plays. */
#define PAUSE_GAP_NS 100000000ull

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
        }
        {
            const uint64_t now = zp_time_ns();
            const uint64_t step = state.dev_asked_at != 0 && now > state.dev_asked_at ? now - state.dev_asked_at : 0;

            if (dev_now != state.dev_seen || state.dev_seen_at == 0 || step > PAUSE_GAP_NS) {
                /* It moves, or the program itself paused. */
                if (state.stands)
                    zlog_write(zlog_channel("audio"), ZLOG_INFO, "the sound of the movie plays again, %.1f s behind",
                               (double)(state.made_up_ns + (uint64_t)state.stood_ns) / 1e9);
                state.made_up_ns += (uint64_t)state.stood_ns;
                state.stood_ns = 0.0;
                state.stands = 0;
                state.dev_seen = dev_now;
                state.dev_seen_at = now;
            } else if (now - state.dev_seen_at >= SOUND_STANDS_NS) {
                if (!state.stands)
                    zlog_write(zlog_channel("audio"), ZLOG_WARN,
                               "the sound has stopped during a movie: the movie goes on without it");
                state.stands = 1;
                state.stood_ns += (double)step * za_dev_effective_rate();
            }
            state.dev_asked_at = now;
        }
        value = (dev_now > state.dev_first ? dev_now - state.dev_first : 0) + state.made_up_ns + (uint64_t)state.stood_ns;
        if (value < state.last)
            value = state.last;
        state.last = value;
        return value;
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
        state.first = state.rendered = za_bank_frames_rendered(voices);
        state.asked_at = zp_time_ns();
        state.carried_ns = 0.0;
        state.last = 0;
        state.dev_seen = state.dev_seen_at = state.dev_asked_at = state.made_up_ns = 0;
        state.stood_ns = 0.0;
        state.stands = 0;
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
