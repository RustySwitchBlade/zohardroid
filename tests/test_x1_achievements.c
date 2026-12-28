/* Episode I: the place that the achievement set sees over a scene change. The console set the event of a jump at once
 * and the map number many frames later, when the new scene had loaded; sets test the new event on the old map. */
#include "x1_achievements.h"
#include "main/game_loop_state.h"
#include "x1_overlay.h"
#include "ztest.h"

#include <stdint.h>

enum { OVERLAY_FIELD = 1, OVERLAY_TITLE = 2 };
enum { EVENT = 0x00338698, MAP = 0x003386D0, ENTRANCE = 0x003386D2 };

static int value(uint32_t address) {
    uint8_t bytes[2] = {0};

    ZTEST_CHECK_EQ(x1_achievements.read(address, bytes, 2), 2);
    return bytes[0] | bytes[1] << 8;
}

static void place(int event, int map, int entrance) {
    x1_GameLoopState.current_event_id = event;
    x1_GameLoopState.map_number = (short)map;
    x1_GameLoopState.entrance = (short)entrance;
}

int main(void) {
    x1_overlay_load(OVERLAY_FIELD);

    /* Before the first check the values are the game's. */
    place(260, 41, 3);
    ZTEST_CHECK_EQ(value(MAP), 41);
    x1_achievements.new_frame();
    ZTEST_CHECK_EQ(value(MAP), 41);

    /* An event that keeps the map. */
    place(0x10000000 | 1032, 41, 3);
    x1_achievements.new_frame();
    ZTEST_CHECK_EQ(value(EVENT), 1032);
    ZTEST_CHECK_EQ(value(MAP), 41);
    x1_achievements.new_frame();

    /* The jump and the load within one frame: one check sees the new event on the old map. */
    place(1040, 16, 5);
    x1_achievements.new_frame();
    ZTEST_CHECK_EQ(value(EVENT), 1040);
    ZTEST_CHECK_EQ(value(MAP), 41);
    ZTEST_CHECK_EQ(value(ENTRANCE), 5);
    x1_achievements.new_frame();
    ZTEST_CHECK_EQ(value(MAP), 16);

    /* A map that changes without a new event shows at once. */
    place(1040, 17, 5);
    x1_achievements.new_frame();
    ZTEST_CHECK_EQ(value(MAP), 17);

    /* Two jumps in two frames: each check sees the map of the scene just before, not the one before that. */
    place(1050, 18, 1);
    x1_achievements.new_frame();
    ZTEST_CHECK_EQ(value(MAP), 17);
    place(1060, 19, 1);
    x1_achievements.new_frame();
    ZTEST_CHECK_EQ(value(MAP), 18);
    x1_achievements.new_frame();
    ZTEST_CHECK_EQ(value(MAP), 19);

    /* Back to the title and a save of another place: its first check sees its own map, not the one left. */
    place(1032, 41, 3);
    x1_achievements.new_frame();
    x1_achievements.new_frame();
    ZTEST_CHECK_EQ(value(MAP), 41);
    x1_overlay_load(OVERLAY_TITLE);
    ZTEST_CHECK(x1_achievements.at_title());
    x1_achievements.new_frame();
    x1_overlay_load(OVERLAY_FIELD);
    ZTEST_CHECK(!x1_achievements.at_title());
    place(1040, 16, 5);
    x1_achievements.new_frame();
    ZTEST_CHECK_EQ(value(EVENT), 1040);
    ZTEST_CHECK_EQ(value(MAP), 16);

    /* Every value of the battle that sets ask for can be read, in a battle and outside. A read that fails once ends an
     * achievement for the session. */
    for (int overlay = OVERLAY_TITLE; overlay >= OVERLAY_FIELD; overlay--) {
        static const uint32_t places[][2] = {
            {0x00A57B58, 2}, {0x00A57B74, 4}, {0x00A57B78, 4}, {0x00A57B84, 2}, {0x00A57EA4, 1}, {0x00A57EC4, 2},
            {0x00A57EC8, 1}, {0x00A57ECA, 1}, {0x00A57F3C, 4}, {0x00A581A4, 1}, {0x00A58344, 2}, {0x00A58648, 2},
            {0x00A58910, 2}, {0x00A58944, 2}, {0x00A58948, 2}, {0x00A58C48, 2}, {0x00A59B18, 1}, {0x00A59B2C, 1},
            {0x00A5A2E4, 1}, {0x00436FFC, 1}, {0x0041E414, 2}, {0x0033868C, 2}, {0x004236D4, 1}};
        x1_overlay_load(overlay);
        for (unsigned int i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
            uint8_t bytes[4];
            ZTEST_CHECK_EQ(x1_achievements.read(places[i][0], bytes, places[i][1]), places[i][1]);
        }
    }

    ZTEST_END();
}
