/* The sound of a movie stops: the output asks for nothing more, or the thread that mixes hangs. The frames of a movie
 * wait for the sound (engine/zgs_sound_clock.h). They must not wait for ever: the game stood still for good at the first
 * picture of a movie on a phone. The mixer's thread is held here in a tick of the voice bank, on the platform library's
 * dummy output. */
#include "ztest.h"

#include "engine/zgs_sound_clock.h"
#include "zohar/za.h"
#include "zohar/za_dev.h"
#include "zohar/zp.h"
#include "zohar/zrt.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

namespace {

ZaBank *bank;
std::atomic<bool> held{false};

ZaBank *test_bank() {
    return bank;
}

void tick(void *) {
    while (held.load())
        zp_sleep_until_ns(zp_time_ns() + 1000000ull);
}

std::atomic<int> frames{0};
std::atomic<bool> done{false};

double ms_of(uint64_t ns) {
    return static_cast<double>(ns) / 1e6;
}

} // namespace

int main() {
    const uint64_t field_ns = 16666667ull;
    int owner = 0;

    zp_init("zohar-test");
    bank = za_bank_create(ZA_SOUND_MEMORY_SIZE, 48);
    ZaDevice *device = za_dev_open(bank);
    if (!device) {
        std::printf("no audio output on this machine, skipped\n");
        zp_shutdown();
        return 77;
    }
    za_bank_set_tick(bank, 200, tick, nullptr);
    zp_sleep_until_ns(zp_time_ns() + 150000000ull);
    zrt_clock_set_field_period_ns(field_ns);
    zgs_sound_clock_follow(&owner, 1, test_bank);
    ZTEST_CHECK(zgs_sound_clock_following());

    std::thread game([] {
        while (!done.load()) {
            zrt_clock_wait_frame(1, nullptr);
            frames.fetch_add(1);
        }
    });
    const auto run = [](uint64_t ms) {
        const int before = frames.load();
        zp_sleep_until_ns(zp_time_ns() + ms * 1000000ull);
        return frames.load() - before;
    };
    const int plays = run(500);
    std::printf("the sound plays: %d frames in 500 ms\n", plays);
    ZTEST_CHECK(plays >= 25 && plays <= 35);

    /* The sound stops. The frames wait a moment for it and then go on by the timer. */
    held.store(true);
    const uint64_t stopped = zp_time_ns();
    const int first = run(2500);
    const int later = run(1000);
    std::printf("the sound stands for %.0f ms: %d frames in the first 2.5 s, %d in the second after it\n",
                ms_of(zp_time_ns() - stopped), first, later);
    ZTEST_CHECK(first > 30);
    ZTEST_CHECK(later >= 55 && later <= 65);
    if (!first && !later) {
        std::printf("the frames wait for ever\n");
        std::fflush(stdout);
        std::_Exit(1);
    }

    /* The sound plays again: the frames neither stand nor run after it, and go an eighth slower until it has caught up. */
    held.store(false);
    const int again = run(1000);
    std::printf("the sound plays again: %d frames in 1 s\n", again);
    ZTEST_CHECK(again >= 45 && again <= 70);
    /* And once more. */
    held.store(true);
    const int second = run(2500);
    held.store(false);
    std::printf("it stops once more: %d frames in 2.5 s\n", second);
    ZTEST_CHECK(second > 30);

    done.store(true);
    game.join();
    zgs_sound_clock_follow(&owner, 0, test_bank);
    za_dev_close(device);
    za_bank_destroy(bank);
    zp_shutdown();
    ZTEST_END();
}
