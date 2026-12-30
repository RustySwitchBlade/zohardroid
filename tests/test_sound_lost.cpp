/* The system stops asking the sound output for sound without a word, as Android can after a long time in the
 * background. A movie, whose frames last as long as its sound, goes on without it (engine/zgs_sound_clock.h), the
 * output is opened again (za_dev_service), and the sound catches up. On the platform library's dummy output. */
#include "engine/zgs_sound_clock.h"
#include "zohar/za.h"
#include "zohar/za_dev.h"
#include "zohar/zp.h"
#include "zohar/zrt.h"
#include "ztest.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <thread>

namespace {

constexpr uint64_t kField = 16666667ull;
ZaBank *bank;

ZaBank *test_bank(void) {
    return bank;
}

std::atomic<bool> held{false};
/* A tick of the voice bank that does not come back while held. */
void tick(void *) {
    while (held.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

struct Frames {
    double all_ms, longest_ms, sound_ms;
};
/* The next count frames of the movie: how long they took, and how much sound was given meanwhile. The limits below are
 * wide: a busy computer wakes the threads late, the dummy output's too, whose sound then goes slower. */
Frames play(int count, bool service) {
    const uint64_t start = zp_time_ns(), sound = za_dev_rendered_ns();
    uint64_t before = start, longest = 0;
    for (int i = 0; i < count; i++) {
        zrt_clock_wait_frame(1, 0);
        if (service)
            za_dev_service(false);
        const uint64_t now = zp_time_ns();
        longest = std::max(longest, now - before);
        before = now;
    }
    const Frames f = {static_cast<double>(before - start) / 1e6, static_cast<double>(longest) / 1e6,
                      static_cast<double>(za_dev_rendered_ns() - sound) / 1e6};
    std::fprintf(stderr, "%d frames: %.0f ms, the longest %.0f ms, sound %.0f ms\n", count, f.all_ms, f.longest_ms, f.sound_ms);
    return f;
}

} // namespace

int main() {
    /* A frame that waits for ever must not hold the tests up. */
    std::thread([] {
        std::this_thread::sleep_for(std::chrono::seconds(100));
        std::fprintf(stderr, "a frame waits for ever\n");
        std::_Exit(1);
    }).detach();
    zp_init("zohar-test");
    bank = za_bank_create(ZA_SOUND_MEMORY_SIZE, 48);
    ZaDevice *device = za_dev_open(bank);
    if (!device) {
        std::printf("no audio output on this machine, skipped\n");
        za_bank_destroy(bank);
        zp_shutdown();
        return 77;
    }
    for (int i = 0; i < 200 && za_dev_rendered_ns() == 0; i++)
        zp_sleep_until_ns(zp_time_ns() + 5000000ull);
    ZTEST_CHECK(za_dev_rendered_ns() != 0);

    int movie = 0;
    zrt_clock_set_field_period_ns(kField);
    zgs_sound_clock_follow(&movie, 1, test_bank);
    ZTEST_CHECK(zgs_sound_clock_following());
    play(5, true);
    Frames f = play(30, true);
    ZTEST_CHECK(f.sound_ms > 400 && f.sound_ms < 600);

    /* No more sound: one frame waits for a moment, the others go on. */
    za_dev_test_go_quiet(device);
    f = play(60, false);
    ZTEST_CHECK(f.longest_ms > 150 && f.longest_ms < 1500);
    ZTEST_CHECK(f.all_ms < 5000);
    const uint64_t silent = za_bank_frames_rendered(bank);
    f = play(30, false);
    ZTEST_CHECK(f.all_ms < 2500);
    ZTEST_CHECK_EQ(za_bank_frames_rendered(bank), silent);
    ZTEST_CHECK(!za_dev_sound_lost()); /* nobody looked after it */

    /* Looked after again, the output is opened again within two seconds, and the frames go on through it. */
    f = play(150, true);
    ZTEST_CHECK(f.longest_ms < 1500);
    ZTEST_CHECK(za_bank_frames_rendered(bank) > silent);
    ZTEST_CHECK(!za_dev_sound_lost());
    ZTEST_CHECK(!za_dev_closing());

    /* The clock was ahead of the sound: it lets it catch up, an eighth slower, and the frames stay even. */
    f = play(120, true);
    ZTEST_CHECK(f.longest_ms < 1000);
    ZTEST_CHECK(f.sound_ms > 2150);

    /* The next movie starts on a silent output: it plays as well. */
    zgs_sound_clock_follow(&movie, 0, test_bank);
    za_dev_test_go_quiet(device);
    zp_sleep_until_ns(zp_time_ns() + 200000000ull);
    zgs_sound_clock_follow(&movie, 1, test_bank);
    f = play(60, false);
    ZTEST_CHECK(f.longest_ms < 1500 && f.all_ms < 5000);

    f = play(75, true);
    ZTEST_CHECK(za_dev_sound_lost()); /* for more than a second */
    f = play(75, true);
    ZTEST_CHECK(f.longest_ms < 1500);

    /* The same while the movie stands on its pause screen: its sound stood too, and has nothing to catch up. */
    zgs_sound_clock_follow(&movie, 0, test_bank);
    zgs_sound_clock_follow(&movie, 1, test_bank);
    play(5, true);
    zgs_sound_clock_pause(&movie, 1);
    za_dev_test_go_quiet(device);
    f = play(150, true);
    ZTEST_CHECK(f.longest_ms < 1500);
    play(30, true);
    ZTEST_CHECK(!za_dev_sound_lost());
    zgs_sound_clock_pause(&movie, 0);
    f = play(120, true);
    ZTEST_CHECK(f.sound_ms > 1850 && f.sound_ms < 2120);

    /* The thread that mixes hangs: looking after the output does not wait for it, and the sound plays on after it. */
    za_bank_set_tick(bank, 200, tick, nullptr);
    f = play(30, true);
    held.store(true);
    f = play(300, true);
    ZTEST_CHECK(f.longest_ms < 1500 && f.all_ms < 12000);
    held.store(false);
    const uint64_t hung = za_bank_frames_rendered(bank);
    f = play(60, true);
    ZTEST_CHECK(f.longest_ms < 1500);
    ZTEST_CHECK(za_bank_frames_rendered(bank) > hung);
    za_bank_set_tick(bank, 0, nullptr, nullptr);

    /* A pause of the program is no silence: nothing is opened again. */
    zgs_sound_clock_follow(&movie, 0, test_bank);
    za_dev_pause_outputs(true);
    const uint64_t paused = za_bank_frames_rendered(bank);
    for (int i = 0; i < 110; i++) {
        za_dev_service(false);
        zp_sleep_until_ns(zp_time_ns() + 16000000ull);
    }
    ZTEST_CHECK(za_bank_frames_rendered(bank) <= paused + 8192);
    za_dev_pause_outputs(false);

    za_dev_close(device);
    za_bank_destroy(bank);
    zp_shutdown();
    ZTEST_END();
}
