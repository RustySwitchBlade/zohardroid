/* The play log (play_log.h). */
#include "play_log.h"

#include "perf_stats.h"
#include "problem_report.h"

#include "zohar/za_dev.h"
#include "zohar/zfs.h"
#include "zohar/zlog.h"
#include "zohar/zp.h"
#include "zohar/zr_gpu.h"
#include "zohar/zrt.h"

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>

namespace {

constexpr uint64_t kSecondNs = 1000000000ull;
constexpr uint64_t kPeriodNs = 30 * kSecondNs;
/* A turn of a game at 30 pictures a second has 33 ms: from three of them on a player sees a stop. */
constexpr uint64_t kLongNs = kSecondNs / 10;
/* Loading makes many long turns in a row: the first ones of a period have lines, the rest are counted. */
constexpr int kLongLines = 5;
/* A stutter: a turn as long as three pictures at 60 a second, and twice as long as the turns before it. */
constexpr uint64_t kStutterNs = 48000000ull;
constexpr double kStutterTimes = 2.0;
constexpr double kEnough = 0.4; /* the part of the time lost that makes a cause */
/* Stutters that come so close together are a slow place and no stutters: what is usual is learned anew. Each counts 1,
 * and every other turn takes a tenth of the count away: about every second turn is too many, every third is not. */
constexpr double kSlowPlace = 6.0, kCrowdFades = 0.9;
constexpr int kStutterLines = 8; /* of a period; the rest are counted */

/* What can hold a picture up, each measured where it happens: running totals in milliseconds. */
enum Hold {
    kShaders, /* draw states that no thread had compiled before the draw */
    kFiles,   /* reading and unpacking the game's data, on all threads */
    kUploads, /* larger writes to the graphics card's memory: textures, vertices */
    kDrawing, /* the renderer's own work: recording the picture and handing it over */
    kChip,    /* waiting for the graphics chip and for the screen */
    kHolds
};
const char *const kHoldNames[kHolds] = {"shaders", "files", "uploads", "drawing", "chip"};
struct Totals {
    double ms[kHolds] = {};
    double chip_ms[3] = {}; /* of kChip: for the frames before, for a picture of the window to draw on, for showing it */
    double processor_ms = 0; /* of all threads */
    uint64_t states = 0, read_bytes = 0, upload_bytes = 0, sound_late = 0;
};

Totals totals_now() {
    Totals t;
    ZrGpuBuildTiming built = {};
    zr_gpu_build_timing(&built);
    ZpkCounters files = {};
    zpk_counters(&files); /* turns the timing of the next reads on, which perf_stats_turn may have turned off before */
    ZrGpuUploadTiming uploads = {};
    zr_gpu_upload_timing(&uploads);
    uint64_t phase[ZR_GPU_PHASES] = {};
    zr_gpu_phase_ns(phase);
    ZaDevOutputCounters sound = {};
    za_dev_output_counters(&sound);
    t.ms[kShaders] = static_cast<double>(built.ns) / 1e6;
    t.ms[kFiles] = static_cast<double>(files.read_ns) / 1e6;
    t.ms[kUploads] = static_cast<double>(uploads.ns) / 1e6;
    t.ms[kDrawing] =
        static_cast<double>(phase[ZR_GPU_PHASE_ENCODE] + phase[ZR_GPU_PHASE_FINISH] + phase[ZR_GPU_PHASE_SUBMIT]) / 1e6;
    const int waits[3] = {ZR_GPU_PHASE_WAIT, ZR_GPU_PHASE_ACQUIRE, ZR_GPU_PHASE_PRESENT};
    for (int k = 0; k < 3; k++) {
        t.chip_ms[k] = static_cast<double>(phase[waits[k]]) / 1e6;
        t.ms[kChip] += t.chip_ms[k];
    }
    t.processor_ms = static_cast<double>(std::clock()) / CLOCKS_PER_SEC * 1000.0;
    t.states = built.states;
    t.read_bytes = files.bytes;
    t.upload_bytes = uploads.bytes;
    t.sound_late = sound.late_requests;
    return t;
}

} // namespace

struct PlayLog {
    ZrContext *render = nullptr;
    const ZGameModule *game = nullptr;
    const ZcfgOption *on = nullptr;
    int log = 0;
    bool paused = false;
    uint64_t last_ns = 0; /* the last turn, 0 when the next one has nothing to be measured from */
    /* The period of the next summary: played time only. */
    uint64_t played_ns = 0, longest_ns = 0, long_ns = 0;
    int long_turns = 0;
    uint64_t pictures_start = 0;
    std::clock_t cpu_start = 0;
    /* The second that runs, and the slowest whole one of the period. */
    uint64_t second_ns = 0, second_pictures = 0;
    double slowest = -1.0;
    /* The stutters: the totals at the last two turns, since the picture of a turn is drawn during the next one, and the
     * usual turn and what it usually spends (moving means). */
    Totals last, before;
    int turns_known = 0;
    double usual_ms = 0, usual_processor = 0, usual[kHolds] = {};
    int stutters = 0;
    double crowd = 0;           /* kSlowPlace */
    bool after_stutter = false; /* the last turn was one */
};

namespace {

void begin_period(PlayLog *p) {
    p->played_ns = p->longest_ns = p->long_ns = p->second_ns = 0;
    p->long_turns = p->stutters = 0;
    p->slowest = -1.0;
    p->pictures_start = p->second_pictures = zr_context_frames(p->render);
    p->cpu_start = std::clock();
}

std::string where(const PlayLog *p) {
    char text[256] = "";
    problem_where_text(p->game, text, sizeof(text));
    return text[0] ? text : "the game does not say where the play is";
}

void write_summary(PlayLog *p) {
    const double seconds = static_cast<double>(p->played_ns) / 1e9;
    if (seconds < 1.0)
        return;
    const double pictures = static_cast<double>(zr_context_frames(p->render) - p->pictures_start) / seconds;
    const double cpu = static_cast<double>(std::clock() - p->cpu_start) / CLOCKS_PER_SEC / seconds * 100.0;
    char stutters[48] = "";
    if (p->stutters > 0)
        std::snprintf(stutters, sizeof(stutters), ", %d stutters", p->stutters);
    char device[160] = "";
    const bool has_device = zp_device_state(device, sizeof(device));
    zlog_write(p->log, ZLOG_INFO,
               "%.0f s: %.1f pictures a second, slowest second %.0f, longest turn %.0f ms, %d long ones (%.1f s in all)%s, "
               "processor %.0f %%, memory %llu MiB%s%s. %s",
               seconds, pictures, p->slowest < 0.0 ? pictures : p->slowest, static_cast<double>(p->longest_ns) / 1e6,
               p->long_turns, static_cast<double>(p->long_ns) / 1e9, stutters, cpu,
               static_cast<unsigned long long>(perf_resident_kib() / 1024), has_device ? ", " : "", device,
               where(p).c_str());
}

void append(std::string &text, const char *format, ...) {
    char part[160];
    va_list args;
    va_start(args, format);
    std::vsnprintf(part, sizeof(part), format, args);
    va_end(args);
    text += part;
}

/* The line of a stutter: what this turn and the one before it spent beyond the usual, and the largest of it as the cause
 * where it makes up a good part of the time lost. After a stutter it is this turn alone: the one before had its own line.
 * The times are of several threads, so that their sum can pass the turn. */
void write_stutter(PlayLog *p, double turn_ms, const Totals &now) {
    const Totals &from = p->after_stutter ? p->last : p->before;
    const double turns = p->after_stutter ? 1.0 : 2.0;
    double over[kHolds];
    for (int k = 0; k < kHolds; k++)
        over[k] = std::max(0.0, now.ms[k] - from.ms[k] - turns * p->usual[k]);
    const double lost = turn_ms - p->usual_ms, processor = now.processor_ms - p->last.processor_ms;
    /* Compiling and uploads happen inside the drawing: they come first where they are enough by themselves. */
    int most = static_cast<int>(std::max_element(over, over + kHolds) - over);
    for (const int inner : {kUploads, kShaders})
        if (over[inner] >= kEnough * lost)
            most = inner;
    const char *cause = "the game's own work";
    if (over[most] >= kEnough * lost)
        cause = kHoldNames[most];
    else if (processor - p->usual_processor < 0.5 * lost)
        cause = "the program had to wait (the system, or a thread asleep)";
    std::string text;
    append(text, "%.0f ms, usually %.0f. Cause: ", turn_ms, p->usual_ms);
    text += cause;
    text += ". More than usual (ms):";
    for (int k = 0; k < kHolds; k++)
        append(text, "%s %s %.0f", k ? "," : "", kHoldNames[k], over[k]);
    append(text, "; processor %.0f ms", processor);
    if (most == kChip)
        append(text, ", waited %.0f ms for the frames before, %.0f for a free picture, %.0f to show it",
               now.chip_ms[0] - from.chip_ms[0], now.chip_ms[1] - from.chip_ms[1], now.chip_ms[2] - from.chip_ms[2]);
    if (now.states != from.states)
        append(text, ", %llu shaders made", static_cast<unsigned long long>(now.states - from.states));
    if (now.read_bytes != from.read_bytes)
        append(text, ", %.1f MB read", static_cast<double>(now.read_bytes - from.read_bytes) / 1e6);
    append(text, ", %.1f MB uploaded", static_cast<double>(now.upload_bytes - from.upload_bytes) / 1e6);
    if (now.sound_late != from.sound_late)
        append(text, ", the sound was late");
    zlog_write(p->log, ZLOG_INFO, "stutter: %s. %s", text.c_str(), where(p).c_str());
}

/* Whether this turn stands out and has a line of its own; else what the usual ones spend is learned from it. */
bool stutter_turn(PlayLog *p, uint64_t turn) {
    const Totals now = totals_now();
    const double ms = static_cast<double>(turn) / 1e6;
    /* The first turns only tell what is usual. */
    constexpr int kKnown = 20;
    bool told = false;
    const bool stutter = p->turns_known >= kKnown && turn >= kStutterNs && ms >= kStutterTimes * p->usual_ms;
    if (stutter) {
        /* A long one has its line also when small ones took theirs. */
        told = p->stutters++ < kStutterLines || (turn >= kLongNs && p->long_turns < kLongLines);
        if (told)
            write_stutter(p, ms, now);
    } else if (p->turns_known > 0) {
        const double share = p->turns_known < kKnown ? 1.0 / p->turns_known : 1.0 / 32;
        p->usual_ms += (ms - p->usual_ms) * share;
        p->usual_processor += (now.processor_ms - p->last.processor_ms - p->usual_processor) * share;
        for (int k = 0; k < kHolds; k++)
            p->usual[k] += (now.ms[k] - p->last.ms[k] - p->usual[k]) * share;
    }
    p->crowd = stutter ? p->crowd + 1.0 : p->crowd * kCrowdFades;
    p->after_stutter = stutter;
    if (p->crowd >= kSlowPlace) {
        p->turns_known = 0;
        p->crowd = 0;
    }
    p->turns_known = std::min(p->turns_known + 1, kKnown);
    p->before = p->last;
    p->last = now;
    return told;
}

} // namespace

PlayLog *play_log_create(ZrContext *render, const ZGameModule *game, const ZcfgOption *on) {
    PlayLog *p = new PlayLog;
    p->render = render;
    p->game = game;
    p->on = on;
    p->log = zlog_channel("play");
    zr_gpu_set_phase_timing(true);
    begin_period(p);
    return p;
}

void play_log_destroy(PlayLog *p) {
    if (p && p->on && zcfg_get_bool(p->on))
        write_summary(p);
    delete p;
}

void play_log_turn(PlayLog *p) {
    if (!p || p->paused)
        return;
    if (!p->on || !zcfg_get_bool(p->on)) {
        p->last_ns = 0;
        return;
    }
    const uint64_t now = zp_time_ns();
    if (p->last_ns == 0) {
        begin_period(p);
        p->last_ns = now;
        p->last = p->before = totals_now();
        p->turns_known = 0;
        p->crowd = 0;
        p->after_stutter = false;
        return;
    }
    const uint64_t turn = now - p->last_ns;
    p->last_ns = now;
    p->played_ns += turn;
    p->longest_ns = std::max(p->longest_ns, turn);
    const bool told = stutter_turn(p, turn);
    if (turn >= kLongNs) {
        p->long_ns += turn;
        if (p->long_turns++ < kLongLines && !told)
            zlog_write(p->log, ZLOG_INFO, "a turn of %.0f ms. %s", static_cast<double>(turn) / 1e6, where(p).c_str());
    }
    p->second_ns += turn;
    if (p->second_ns >= kSecondNs) {
        const uint64_t pictures = zr_context_frames(p->render);
        const double rate = static_cast<double>(pictures - p->second_pictures) * 1e9 / static_cast<double>(p->second_ns);
        p->slowest = p->slowest < 0.0 ? rate : std::min(p->slowest, rate);
        p->second_pictures = pictures;
        p->second_ns = 0;
    }
    if (p->played_ns >= kPeriodNs) {
        write_summary(p);
        begin_period(p);
    }
}

void play_log_pause(PlayLog *p, const char *why) {
    if (!p || p->paused)
        return;
    p->paused = true;
    if (!p->on || !zcfg_get_bool(p->on))
        return;
    write_summary(p);
    begin_period(p); /* a second pause can begin before the next turn: this one's play is written */
    zlog_write(p->log, ZLOG_INFO, "%s", why);
}

void play_log_resume(PlayLog *p) {
    if (!p || !p->paused)
        return;
    p->paused = false;
    p->last_ns = 0;
}
