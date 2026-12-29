#include "achievement_options.h"

namespace {

const char *const kPositions[ACHIEVEMENT_AT_COUNT] = {"top_left",    "top_center",    "top_right",
                                                      "bottom_left", "bottom_center", "bottom_right"};

/* On a phone the gamepad on the screen lies over the corners: all in the middle at the bottom, where they stack. */
#if defined(__ANDROID__)
const int kPopupsAt = ACHIEVEMENT_AT_BOTTOM_CENTER, kOthersAt = ACHIEVEMENT_AT_BOTTOM_CENTER;
#else
const int kPopupsAt = ACHIEVEMENT_AT_TOP_LEFT, kOthersAt = ACHIEVEMENT_AT_BOTTOM_RIGHT;
#endif

/* The sizes in percent of the usual one, which a computer's screen is made for. A phone's is small in the hand. */
const char *const kSizes[] = {"50", "75", "100", "125", "150", "175", "200", "250", "300"};
const float kScales[] = {0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f, 3.0f};
const int kSizeCount = sizeof(kSizes) / sizeof(kSizes[0]);
static_assert(kSizeCount == sizeof(kScales) / sizeof(kScales[0]), "one scale per name");
#if defined(__ANDROID__)
const int kUsualSize = 5; /* 175 */
#else
const int kUsualSize = 2; /* 100 */
#endif

} // namespace

float achievement_scale(const AchievementOptions *options) {
    return kScales[zcfg_get_int(options->size)];
}

void achievement_register_options(ZcfgRegistry *r, AchievementOptions *out) {
    ZcfgMeta now = {nullptr, ZCFG_APPLY_NOW};
    ZcfgMeta restart = {"settings.achievements.enabled", ZCFG_APPLY_RESTART};
    out->enabled = zcfg_register_bool(r, "achievements.enabled", false, &restart);
    now.description_key = "settings.achievements.popups";
    out->popups = zcfg_register_bool(r, "achievements.popups", true, &now);
    now.description_key = "settings.achievements.popup_position";
    out->position = zcfg_register_enum(r, "achievements.popup_position", kPopupsAt, kPositions,
                                       ACHIEVEMENT_AT_COUNT, &now);
    now.description_key = "settings.achievements.indicators";
    out->indicators = zcfg_register_bool(r, "achievements.indicators", true, &now);
    now.description_key = "settings.achievements.indicator_position";
    out->indicator_position = zcfg_register_enum(r, "achievements.indicator_position", kOthersAt,
                                                 kPositions, ACHIEVEMENT_AT_COUNT, &now);
    now.description_key = "settings.achievements.progress";
    out->progress = zcfg_register_bool(r, "achievements.progress", true, &now);
    now.description_key = "settings.achievements.progress_position";
    out->progress_position = zcfg_register_enum(r, "achievements.progress_position", kOthersAt,
                                                kPositions, ACHIEVEMENT_AT_COUNT, &now);
    now.description_key = "settings.achievements.size";
    out->size = zcfg_register_enum(r, "achievements.size", kUsualSize, kSizes, kSizeCount, &now);
    now.description_key = "settings.achievements.sound";
    out->sound = zcfg_register_bool(r, "achievements.sound", true, &now);
    now.description_key = nullptr;
    out->user = zcfg_register_string(r, "achievements.user", "", &now);
}
