/* The notes of steps that can crash the program (zohar/ztrial.h): what a start makes of a step that the last one left
 * under way, for each way that one can have ended, and the graphics settings after crashes while starting
 * (app/settings/start_guard.h). */
#include "display.h"
#include "settings_autosave.h"
#include "start_guard.h"
#include "ui_strings.h"

#include "zohar/zcfg.h"
#include "zohar/zr_gpu.h"
#include "zohar/zr_scene.h"
#include "zohar/ztrial.h"
#include "ztest.h"

#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

namespace {

std::string g_file;

ZTrialEnd ended(int how, int64_t seconds_from_now = 60) {
    ZTrialEnd end;
    end.how = how;
    end.when = static_cast<int64_t>(std::time(nullptr)) + seconds_from_now;
    return end;
}

/* A start that finds what the last one left, tries the step and ends in it. Returns the crashes it found. */
int start(const ZTrialEnd &last, const char *owner = "driver 1") {
    ZTrial *t = ztrial_open(g_file, owner, last);
    const int crashes = ztrial_crashes(t, "light");
    ZTEST_CHECK(ztrial_begin(t, "light"));
    ztrial_close(t);
    return crashes;
}

void fresh() {
    std::remove(g_file.c_str());
}

void write_text(const char *text) {
    std::FILE *f = std::fopen(g_file.c_str(), "wb");
    std::fputs(text, f);
    std::fclose(f);
}

void test_notes() {
    const ZTrialEnd crash = ended(ZTRIAL_END_CRASH), other = ended(ZTRIAL_END_OTHER), unknown;

    /* A crash counts at the next start, each one, until the step passes. */
    fresh();
    ZTEST_CHECK_EQ(start(crash), 0); /* nothing was under way */
    ZTEST_CHECK_EQ(start(crash), 1);
    ZTEST_CHECK_EQ(start(crash), 2);
    ZTrial *t = ztrial_open(g_file, "driver 1", crash);
    ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), 3);
    ZTEST_CHECK_EQ(ztrial_crashes(t, "shadows"), 0);
    ztrial_passed(t, "light", 7);
    ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), 0);
    ztrial_close(t);
    /* A crash later on is not one of a step that is over, and a pass holds for its version alone. */
    t = ztrial_open(g_file, "driver 1", crash);
    ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), 0);
    ZTEST_CHECK(ztrial_has_passed(t, "light", 7));
    ZTEST_CHECK(!ztrial_has_passed(t, "light", 8));
    ZTEST_CHECK(!ztrial_has_passed(t, "shadows", 0));
    ztrial_close(t);

    /* A step that did not work, twice in a row, is as good as a crash, however the program ended after it, until it
     * passes. */
    fresh();
    for (int i = 0; i < 2; i++) {
        t = ztrial_open(g_file, "driver 1", i ? crash : other);
        ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), 0);
        ztrial_begin(t, "light");
        ztrial_failed(t, "light");
        ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), i);
        ztrial_close(t);
    }
    for (const ZTrialEnd &end : {crash, other, unknown}) {
        t = ztrial_open(g_file, "driver 1", end);
        ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), 1);
        ZTEST_CHECK(!ztrial_has_passed(t, "light", 0));
        ztrial_close(t);
    }
    t = ztrial_open(g_file, "driver 1", other);
    ztrial_passed(t, "light", 7);
    ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), 0);
    ztrial_close(t);

    /* The count stays for the starts that leave the step out. */
    fresh();
    start(crash);
    for (int i = 0; i < 3; i++) {
        t = ztrial_open(g_file, "driver 1", i ? other : crash);
        ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), 1);
        ztrial_close(t);
    }
    /* Not for another driver, and not again for the first one after it. */
    t = ztrial_open(g_file, "driver 2", other);
    ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), 0);
    ztrial_begin(t, "light");
    ztrial_passed(t, "light", 7);
    ztrial_close(t);
    t = ztrial_open(g_file, "driver 1", other);
    ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), 0);
    ZTEST_CHECK(!ztrial_has_passed(t, "light", 7));
    ztrial_close(t);

    /* The player or the system closed the program in the middle of it, any number of times. */
    fresh();
    for (int i = 0; i < 5; i++)
        ZTEST_CHECK_EQ(start(other), 0);

    /* Nobody knows how it ended, or knows only of an end before the step began: the second in a row counts. */
    for (const ZTrialEnd &end : {unknown, ended(ZTRIAL_END_CRASH, -3600), ended(ZTRIAL_END_OTHER, -3600)}) {
        fresh();
        ZTEST_CHECK_EQ(start(end), 0);
        ZTEST_CHECK_EQ(start(end), 0);
        ZTEST_CHECK_EQ(start(end), 1);
        ZTEST_CHECK_EQ(start(end), 1);
        ZTEST_CHECK_EQ(start(end), 2);
    }

    /* Several lines of a driver's words are one owner. */
    fresh();
    start(crash, "driver\nBuild: 1\r\n");
    ZTEST_CHECK_EQ(start(crash, "driver\nBuild: 1\r\n"), 1);
    const std::string much(5000, 'x');
    fresh();
    start(crash, much.c_str());
    ZTEST_CHECK_EQ(start(crash, much.c_str()), 1);

    /* Damaged files are empty ones, and a line that was cut short is left out. */
    for (const char *text :
         {"", "zohar", "zohar trials 1\n", "zohar trials 1\ndriver 1", "zohar trials 9\ndriver 1\nlight 1 5 0 0 0\n",
          "zohar trials 1\ndriver 1\nlight 1 5\n", "zohar trials 1\ndriver 1\nlight 7 5 0 0 0\n",
          "zohar trials 1\ndriver 1\nlight 1 -5 0 0 0\n", "zohar trials 1\ndriver 1\nlight 0 5 0 0 1"}) {
        write_text(text);
        t = ztrial_open(g_file, "driver 1", crash);
        ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), 0);
        ztrial_close(t);
    }
    write_text("zohar trials 1\ndriver 1\nlight 0 5 0 0 1\nshad");
    t = ztrial_open(g_file, "driver 1", crash);
    ZTEST_CHECK_EQ(ztrial_crashes(t, "light"), 5);
    ztrial_close(t);

    /* A folder that is not there: nothing is kept and nothing breaks. */
    t = ztrial_open(g_file + ".none/steps", "driver 1", crash);
    ZTEST_CHECK(!ztrial_begin(t, "light"));
    ztrial_passed(t, "light", 1);
    ztrial_close(t);
    ZTEST_CHECK_EQ(ztrial_crashes(nullptr, "light"), 0);
    ZTEST_CHECK(!ztrial_begin(nullptr, "light"));
    ztrial_passed(nullptr, "light", 1);
    ztrial_failed(nullptr, "light");
    ztrial_close(nullptr);
}

void test_last_end() {
    ztest_unsetenv("ZOHAR_LAST_END");
    ZTEST_CHECK_EQ(ztrial_last_end().how, ZTRIAL_END_UNKNOWN);
    ztest_setenv("ZOHAR_LAST_END", "crash,1766747890");
    ZTEST_CHECK_EQ(ztrial_last_end().how, ZTRIAL_END_CRASH);
    ZTEST_CHECK_EQ(ztrial_last_end().when, 1766747890);
    ztest_setenv("ZOHAR_LAST_END", "other,12");
    ZTEST_CHECK_EQ(ztrial_last_end().how, ZTRIAL_END_OTHER);
    for (const char *text : {"", "crash", "crashed,5", ",5"}) {
        ztest_setenv("ZOHAR_LAST_END", text);
        ZTEST_CHECK_EQ(ztrial_last_end().how, ZTRIAL_END_UNKNOWN);
    }
    ztest_unsetenv("ZOHAR_LAST_END");
}

void test_known_drivers() {
    const char *words = "Driver Build: db7e7066a2 Compiler Version: EV031.32.02.10";
    ZTEST_CHECK(zr_gpu_lighting_known_bad("Adreno (TM) 650", words));
    ZTEST_CHECK(!zr_gpu_lighting_known_bad("Adreno (TM) 650", "Compiler Version: EV031.50.02.10"));
    ZTEST_CHECK(!zr_gpu_lighting_known_bad("Adreno (TM) 650", ""));
    ZTEST_CHECK(!zr_gpu_lighting_known_bad("Adreno (TM) 740", words));
    ZTEST_CHECK(!zr_gpu_lighting_known_bad("Mali-G715", "v1.r54p1"));
    ZTEST_CHECK(zr_gpu_lighting_known_bad("PowerVR Rogue GE8300", "1.11@5425693"));
    ZTEST_CHECK(!zr_gpu_lighting_known_bad("PowerVR Rogue GE8300", "1.15@6133109"));
    ZTEST_CHECK(!zr_gpu_lighting_known_bad("PowerVR Rogue GE8320", "1.11@5425693"));
    ZTEST_CHECK(zr_gpu_vertex_stage_known_bad("PowerVR Rogue GE8300"));
    ZTEST_CHECK(zr_gpu_vertex_stage_known_bad("PowerVR Rogue GE8320"));
    ZTEST_CHECK(zr_gpu_vertex_stage_known_bad("PowerVR Rogue GM9446"));
    ZTEST_CHECK(!zr_gpu_vertex_stage_known_bad("PowerVR B-Series BXM-8-256"));
    ZTEST_CHECK(!zr_gpu_vertex_stage_known_bad("Mali-G715"));
}

struct Settings {
    ZcfgRegistry *registry = nullptr;
    DisplayOptions options;
};

Settings read_settings(const std::string &path) {
    static std::vector<ZcfgRegistry *> made; /* a session ends without taking its own apart */
    Settings s;
    s.registry = zcfg_registry_create();
    made.push_back(s.registry);
    display_register_options(s.registry, &s.options);
    if (!s.options.faster_drawing) { /* a phone's */
        const ZcfgMeta meta = {"settings.video.faster_drawing", ZCFG_APPLY_RESTART};
        s.options.faster_drawing = zcfg_register_bool(s.registry, "video.faster_drawing", true, &meta);
    }
    zcfg_load(s.registry, path.c_str());
    return s;
}

/* A start with what the file holds. Without a start_guard_end after it, it is one that ended while starting. */
StartGuard *begin(const std::string &path, const ZTrialEnd &last, Settings *s) {
    static std::vector<StartGuard *> made;
    *s = read_settings(path);
    StartGuard *g = start_guard_begin(s->registry, path, g_file, last, 0);
    made.push_back(g);
    return g;
}

/* Whether the player's choices of test_start_guard are in force. */
bool chosen(const Settings &s) {
    return zcfg_get_int(s.options.shadows) == ZR_SHADOWS_DYNAMIC &&
           zcfg_get_int(s.options.materials) == ZR_MATERIALS_PBR && zcfg_get_int(s.options.hdr) == ZR_HDR_AUTO &&
           zcfg_get_int(s.options.resolution) == DISPLAY_RESOLUTION_1080P &&
           zcfg_get_float(s.options.shadow_softness) == 1.7f &&
           zcfg_get_float(s.options.shadow_strength) == 0.123456789f && zcfg_get_int(s.options.aspect) == 1 &&
           zcfg_get_int(s.options.vertex_stage) == ZR_VERTEX_STAGE_FAST && zcfg_get_bool(s.options.faster_drawing);
}

/* Whether the safe ones are: the picture's shape is none of them. */
bool safe(const Settings &s, int stage) {
    return zcfg_get_int(s.options.shadows) == ZR_SHADOWS_ORIGINAL &&
           zcfg_get_int(s.options.materials) == ZR_MATERIALS_CLASSIC && zcfg_get_int(s.options.hdr) == ZR_HDR_OFF &&
           zcfg_get_int(s.options.resolution) == DISPLAY_RESOLUTION_ORIGINAL &&
           zcfg_is_default(s.options.shadow_softness) && zcfg_get_int(s.options.aspect) == 1 &&
           zcfg_get_int(s.options.vertex_stage) == stage && !zcfg_get_bool(s.options.faster_drawing);
}

void test_start_guard(const std::string &folder) {
    const ZTrialEnd crash = ended(ZTRIAL_END_CRASH), other = ended(ZTRIAL_END_OTHER);
    const uint64_t second = 1000000000ull;
    const std::string path = folder + "/start-guard.toml";
    std::remove(path.c_str());
    fresh();
    Settings s = read_settings(path);
    zcfg_set_int(s.options.shadows, ZR_SHADOWS_DYNAMIC);
    zcfg_set_int(s.options.materials, ZR_MATERIALS_PBR);
    zcfg_set_int(s.options.hdr, ZR_HDR_AUTO);
    zcfg_set_int(s.options.resolution, DISPLAY_RESOLUTION_1080P);
    zcfg_set_float(s.options.shadow_softness, 1.7f);
    zcfg_set_float(s.options.shadow_strength, 0.123456789f); /* typed by hand */
    zcfg_set_int(s.options.aspect, 1);
    ZTEST_CHECK_EQ(zcfg_save(s.registry, path.c_str()), Z_OK);

    /* Closed by the player, however often, and one crash: the settings stay. */
    for (const ZTrialEnd &end : {other, other, other, crash}) {
        ZTEST_CHECK(!start_guard_changed(begin(path, end, &s)));
        ZTEST_CHECK(chosen(s));
    }
    /* The second in a row: safe ones, for this start alone. The player closes that one and the next: the same again,
     * nothing more. */
    for (const ZTrialEnd &end : {crash, other, other}) {
        ZTEST_CHECK(start_guard_changed(begin(path, end, &s)));
        ZTEST_CHECK(safe(s, ZR_VERTEX_STAGE_FAST));
        /* A save meanwhile, as for a change of the volume, keeps the player's too. */
        ZTEST_CHECK_EQ(settings_save(s.registry, path), Z_OK);
        ZTEST_CHECK(chosen(read_settings(path)));
    }
    /* They did not help: the models too. That did not help either: the player's own. */
    ZTEST_CHECK(start_guard_changed(begin(path, crash, &s)));
    ZTEST_CHECK(safe(s, ZR_VERTEX_STAGE_PRECISE));
    StartGuard *g = begin(path, crash, &s);
    ZTEST_CHECK(!start_guard_changed(g));
    ZTEST_CHECK(chosen(s));
    g = begin(path, crash, &s);
    ZTEST_CHECK(!start_guard_changed(g));
    ZTEST_CHECK(chosen(read_settings(path)));

    /* Ten seconds of play and the crashes are forgotten: the next one is the first. */
    start_guard_turn(g, 100 * second);
    start_guard_turn(g, 109 * second);
    start_guard_turn(g, 111 * second);
    ZTEST_CHECK(!start_guard_changed(begin(path, crash, &s))); /* it was not in the start */
    g = begin(path, crash, &s);
    ZTEST_CHECK(!start_guard_changed(g));
    start_guard_turn(g, 100 * second);
    start_guard_turn(g, 109 * second); /* not yet */

    /* The safe ones help: after ten seconds the file has them, and what the player changed meanwhile. */
    g = begin(path, crash, &s);
    ZTEST_CHECK(start_guard_changed(g));
    zcfg_set_int(s.options.resolution, DISPLAY_RESOLUTION_720P);
    start_guard_turn(g, 100 * second);
    ZTEST_CHECK(chosen(read_settings(path)));
    start_guard_turn(g, 111 * second);
    s = read_settings(path);
    ZTEST_CHECK_EQ(zcfg_get_int(s.options.resolution), DISPLAY_RESOLUTION_720P);
    zcfg_reset(s.options.resolution);
    ZTEST_CHECK(safe(s, ZR_VERTEX_STAGE_FAST));

    /* Settings at their defaults: the models at once. An end in order is as good as ten seconds. */
    zcfg_reset(s.options.aspect);
    ZTEST_CHECK_EQ(zcfg_save(s.registry, path.c_str()), Z_OK);
    begin(path, crash, &s);
    ZTEST_CHECK(!start_guard_changed(begin(path, crash, &s)));
    g = start_guard_begin(s.registry, path, g_file, crash, 0);
    ZTEST_CHECK(start_guard_changed(g));
    ZTEST_CHECK_EQ(zcfg_get_int(read_settings(path).options.vertex_stage), ZR_VERTEX_STAGE_FAST);
    start_guard_end(g);
    ZTEST_CHECK_EQ(zcfg_get_int(read_settings(path).options.vertex_stage), ZR_VERTEX_STAGE_PRECISE);
    ZTEST_CHECK(!zcfg_get_bool(read_settings(path).options.faster_drawing));
    ZTEST_CHECK(!start_guard_changed(begin(path, crash, &s)));

    start_guard_end(nullptr);
    start_guard_turn(nullptr, 1);
    ZTEST_CHECK(!start_guard_changed(nullptr));
    std::remove(path.c_str());
}

} // namespace

int main(int argc, char **argv) {
    const std::string folder = argc > 1 ? argv[1] : ".";
    g_file = folder + "/test-ztrial.steps";
    ui_strings_register();
    test_notes();
    test_last_end();
    test_known_drivers();
    test_start_guard(folder);
    std::remove(g_file.c_str());
    ZTEST_END();
}
