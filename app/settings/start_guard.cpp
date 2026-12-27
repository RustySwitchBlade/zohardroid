#include "start_guard.h"

#include "settings_autosave.h"

#include "zohar/zlog.h"
#include "zohar/zr_scene.h"
#include "zohar/zsettings.h"

#include <cstdio>
#include <cstring>
#include <vector>

struct StartGuard {
    ZTrial *notes = nullptr;
    ZcfgRegistry *settings = nullptr;
    std::string settings_path;
    std::vector<ZcfgOption *> replaced; /* for this run, until it has gone well */
    uint64_t since_ns = 0;              /* the first turn, 0 before it */
    bool over = false;
};

namespace {

const char kStep[] = "start";
constexpr int kCrashes = 2;
constexpr uint64_t kGoodAfterNs = 10000000000ull;

/* What the Graphics page of the settings shows, and the HDR output, for which the driver is asked for another kind of
 * window. The advanced ones choose how the same picture is made. */
bool graphics_choice(const ZcfgOption *o) {
    char section[64] = "";
    return (!std::strcmp(zsettings_group(o, section, sizeof(section)), "graphics") &&
            std::strcmp(section, "advanced")) ||
           !std::strcmp(zcfg_key(o), "video.hdr");
}

std::string text_of(const ZcfgOption *o) {
    switch (zcfg_type(o)) {
    case ZCFG_BOOL: return zcfg_get_bool(o) ? "true" : "false";
    case ZCFG_FLOAT: {
        char text[32]; /* the digits that give back the very number */
        std::snprintf(text, sizeof(text), "%.9g", static_cast<double>(zcfg_get_float(o)));
        return text;
    }
    case ZCFG_STRING: return zcfg_get_string(o);
    case ZCFG_ENUM: return zcfg_enum_name(o, zcfg_get_int(o));
    default: return std::to_string(zcfg_get_int(o));
    }
}

/* The option's default, or value where it is not below 0, for this run: the file keeps the player's. */
void replace(StartGuard *g, ZcfgOption *o, int value, int log) {
    const std::string before = text_of(o);
    if (value < 0)
        zcfg_reset(o);
    else
        zcfg_set_int(o, value);
    zcfg_hold_for_run(o, before.c_str());
    g->replaced.push_back(o);
    zlog_write(log, ZLOG_WARN, "%s: %s, in place of %s", zcfg_key(o), text_of(o).c_str(), before.c_str());
}

void passed(StartGuard *g) {
    if (g->over)
        return;
    g->over = true;
    ztrial_passed(g->notes, kStep, 0);
    for (ZcfgOption *o : g->replaced)
        zcfg_release_hold(o);
    if (!g->replaced.empty() && !g->settings_path.empty())
        settings_save(g->settings, g->settings_path);
}

} // namespace

StartGuard *start_guard_begin(ZcfgRegistry *settings, const std::string &settings_path, const std::string &file,
                              const ZTrialEnd &last, int log) {
    StartGuard *g = new StartGuard();
    g->settings = settings;
    g->settings_path = settings_path;
    g->notes = ztrial_open(file, "1", last);
    const int crashes = ztrial_crashes(g->notes, kStep);
    if (crashes > 0)
        zlog_write(log, ZLOG_WARN, "the game crashed while starting, %d in a row", crashes);
    /* The defaults after two crashes, the models on the processor too after three. When neither helped, the settings
     * are not to blame and stay the player's. An end that was no crash leaves the count, and so what this start does.
     */
    if (crashes == kCrashes || crashes == kCrashes + 1) {
        for (int i = 0; i < zcfg_count(settings); i++)
            if (ZcfgOption *o = zcfg_at(settings, i); graphics_choice(o) && !zcfg_is_default(o))
                replace(g, o, -1, log);
        ZcfgOption *stage = zcfg_find(settings, "video.vertex_stage");
        if ((crashes > kCrashes || g->replaced.empty()) && stage && zcfg_get_int(stage) != ZR_VERTEX_STAGE_PRECISE)
            replace(g, stage, ZR_VERTEX_STAGE_PRECISE, log);
        /* On by default on a phone, and new to its graphics driver: off is what the versions before did. */
        if (ZcfgOption *faster = zcfg_find(settings, "video.faster_drawing"); faster && zcfg_get_bool(faster))
            replace(g, faster, 0, log);
    }
    ztrial_begin(g->notes, kStep);
    return g;
}

bool start_guard_changed(const StartGuard *g) {
    return g && !g->replaced.empty();
}

void start_guard_turn(StartGuard *g, uint64_t now_ns) {
    if (!g || g->over)
        return;
    if (g->since_ns == 0)
        g->since_ns = now_ns;
    if (now_ns - g->since_ns >= kGoodAfterNs)
        passed(g);
}

void start_guard_end(StartGuard *g) {
    if (!g)
        return;
    passed(g);
    ztrial_close(g->notes);
    delete g;
}
