/* A whole frame that is late (late_at_once in zrt.cpp, ZOHAR_LATE_AT_ONCE=1, a phone's way): it ends at once and not at the
 * next field, a small delay is made up by the frames after it, and the field that would end it on an even one is not
 * waited for. */
#include "zohar/zp.h"
#include "zohar/zrt.h"
#include "ztest.h"

#include <cstdio>

namespace {

/* The time in milliseconds of frames of two fields of 8 ms whose work takes a and b milliseconds in turn. */
double frames_ms(int frames, double a, double b, int *late_frames) {
    int late = 0;
    zrt_clock_restart();
    zrt_clock_wait_frame(2, &late);
    const uint64_t start = zp_time_ns();
    uint64_t begun = start;
    for (int i = 0; i < frames; i++) {
        zp_sleep_until_ns(begun + static_cast<uint64_t>((i & 1 ? b : a) * 1e6));
        zrt_clock_wait_frame(2, &late);
        *late_frames += late > 0;
        if (late & 1) {
            const uint64_t before = zp_time_ns();
            zrt_clock_wait_field(&late);
            ZTEST_CHECK_EQ(late, 0);
            ZTEST_CHECK(zp_time_ns() - before < 4000000);
        }
        begun = zp_time_ns();
    }
    return static_cast<double>(begun - start) / 1e6;
}

} // namespace

int main() {
    zp_init("zohar-test");
    zrt_clock_set_field_period_ns(8000000);
    zrt_clock_set_mode(ZRT_CLOCK_TIMER);
    int on_time = 0, slow = 0, turns = 0;
    const double normal = frames_ms(10, 4, 4, &on_time), late = frames_ms(10, 26, 26, &slow), mixed = frames_ms(10, 20, 8, &turns);
    std::printf("10 frames of 16 ms: %.1f ms with 4 ms of work, %.1f ms with 26, %.1f ms with 20 and 8 in turn\n", normal, late, mixed);
    /* 26 ms of work ended at the field at 32 ms, and at 32 with the even field. */
    ZTEST_CHECK(normal > 155.0 && normal < 175.0);
    ZTEST_CHECK_EQ(on_time, 0);
    ZTEST_CHECK(late > 245.0 && late < 295.0);
    ZTEST_CHECK(slow >= 9);
    /* 20 ms are late by a quarter of the frame, which the next one makes up: 14 ms on average. The first frame counts as
     * late: none was on time before it. */
    ZTEST_CHECK(mixed > 150.0 && mixed < 185.0);
    ZTEST_CHECK(turns <= 1);
    zp_shutdown();
    ZTEST_END();
}
