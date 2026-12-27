/* The automatic save of Episode I (x1_autosave.h). */
#include "x1_autosave.h"

#include "x1_debug_actions.h"
#include "x1_module.h"
#include "x1_save_picture.h"
#include "x1_saves.h"
#include "x1_text.h"
#include "main/menu_system.h"
#include "main/save_block.h"
#include "main/xgl_cd.h"
#include "main/xgl_mc.h"

#include "zohar/zlog.h"
#include "zohar/zsv.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

/* The date of the save this game was loaded from, all zero for a new game, and whether it has written the autosave. The
 * live block's own date is no measure: a save by hand sets it, and a new game keeps the one of the game before. */
static XglClock loaded_from;
static bool written;

void x1_autosave_game_begins(const unsigned char *block) {
    memset(&loaded_from, 0, sizeof(loaded_from));
    if (block != 0)
        memcpy(&loaded_from, block + X1_SAVE_DATE, sizeof(loaded_from));
    written = false;
}

const char *x1_autosave_wait_reason(void) {
    const char *reason = x1_debug_gate_wait_reason();

    if (reason != 0)
        return reason;
    switch (x1_GameAutosaveWait()) {
    case X1_AUTOSAVE_WAIT_SCRIPT: return "x1.debug.wait.script";
    case X1_AUTOSAVE_WAIT_BATTLE: return "x1.debug.wait.battle";
    case X1_AUTOSAVE_WAIT_DISC: return "x1.autosave.wait.disc";
    case X1_AUTOSAVE_WAIT_MENU: return "x1.debug.wait.menu";
    default: return 0;
    }
}

int x1_autosave_write(void) {
    static unsigned char block[MC_SAVE_DATA_SIZE];
    ZsvStore *store = x1_saves_store();
    ZsvSection sections[1];
    int result;
    int count;

    if (!store)
        return Z_ERROR_NOT_FOUND;
    x1_FileAutosaveBuild(block);
    /* The sharper picture taken with the block's thumbnail (x1_save_picture.h), then forgotten. */
    count = zgs_save_picture_sections(x1_save_picture_game(), block, MC_SAVE_DATA_SIZE, sections, 1);
    result = zsv_slot_write_sections(store, ZSV_SLOT_AUTOSAVE, block, MC_SAVE_DATA_SIZE, sections, count);
    zgs_save_picture_release(x1_save_picture_game());
    if (result != Z_OK)
        zlog_write(zlog_channel("x1"), ZLOG_ERROR, "autosave: the save cannot be written (%d)", result);
    else
        written = true;
    return result;
}

/* Whether date a is later than b, field by field: the date of a new game (loaded_from) is all zero. */
static bool later(const XglClock *a, const XglClock *b) {
    const int of_a[6] = {a->year, a->month, a->day, a->hour, a->minute, a->second};
    const int of_b[6] = {b->year, b->month, b->day, b->hour, b->minute, b->second};
    int i;

    for (i = 0; i < 6; i++)
        if (of_a[i] != of_b[i])
            return of_a[i] > of_b[i];
    return false;
}

bool x1_autosave_behind(void) {
    static unsigned char kept[MC_SAVE_DATA_SIZE];
    const int state = x1_autosave_slot_state(0);
    XglClock kept_date, kept_time;

    if (state == ZSV_SLOT_ABSENT)
        return false;
    if (state != ZSV_SLOT_VALID || x1_autosave_read(kept, sizeof(kept)) != Z_OK)
        return true;
    memcpy(&kept_time, kept + X1_SAVE_PLAY_TIME, sizeof(kept_time));
    if (x1_xglClockDayTime2UInt(&kept_time) > x1_debug_play_seconds())
        return true;
    memcpy(&kept_date, kept + X1_SAVE_DATE, sizeof(kept_date));
    return !written && later(&kept_date, &loaded_from);
}

/* The play time counts the time of day from a reference reading on (main/party.c, PartyTimeUpDate). The reference moves
 * by as long as the game was held. */
void x1_play_held(bool held) {
    static unsigned int from;
    static bool counting;
    XglClock now;
    unsigned int seconds;

    x1_xglClockForget();
    x1_xglClockRead(&now);
    seconds = x1_xglClockDayTime2UInt(&now);
    if (held) {
        from = seconds;
        counting = x1__CountTime.month != 0; /* zero before the first game of a session */
        return;
    }
    /* Also when the clock was put back meanwhile: the difference wraps and moves the reference back. */
    if (counting)
        x1_xglClockUInt2DayTime(&x1__CountTime, x1_xglClockDayTime2UInt(&x1__CountTime) + (seconds - from));
    counting = false;
}

int x1_autosave_slot_state(uint64_t *write_time) {
    ZsvStore *store = x1_saves_store();
    ZsvSlotInfo info;

    if (write_time)
        *write_time = 0;
    if (!store || zsv_slot_info(store, ZSV_SLOT_AUTOSAVE, &info) != Z_OK)
        return ZSV_SLOT_ABSENT;
    if (write_time)
        *write_time = info.write_time;
    return info.state;
}

int x1_autosave_entry_shown(void) {
    const ZGameRunArgs *session = x1_session();

    if (x1_autosave_slot_state(0) != ZSV_SLOT_ABSENT)
        return 1;
    return session && session->autosave_on && session->autosave_on(session->service_user);
}

int x1_save_anywhere_on(void) {
    const ZGameRunArgs *session = x1_session();

    return session && session->save_anywhere_on && session->save_anywhere_on(session->service_user);
}

int x1_autosave_read(void *block, unsigned size) {
    ZsvStore *store = x1_saves_store();

    if (!store)
        return Z_ERROR_NOT_FOUND;
    return zsv_slot_read(store, ZSV_SLOT_AUTOSAVE, block, size);
}

int x1_autosave_newer_than(int slot) {
    ZsvStore *store = x1_saves_store();
    ZsvSlotInfo info;
    uint64_t written;

    if (x1_autosave_slot_state(&written) != ZSV_SLOT_VALID)
        return 0;
    if (!store || zsv_slot_info(store, slot, &info) != Z_OK || info.state != ZSV_SLOT_VALID)
        return 1;
    return written >= info.write_time;
}

/* The texts drawn inside the game are the game's own, from its text tables (games/x1/text), not the program's
 * interface strings: they do not follow the interface language. */
void x1_autosave_entry_texts(char *label, char *empty, char *locked, int size) {
    snprintf(label, (size_t)size, "%s", x1_text(X1_TEXT_MAIN_AUTOSAVE_SLOT_LABEL));
    snprintf(empty, (size_t)size, "%s", x1_text(X1_TEXT_MAIN_AUTOSAVE_SLOT_EMPTY));
    snprintf(locked, (size_t)size, "%s", x1_text(X1_TEXT_MAIN_AUTOSAVE_SLOT_LOCKED));
}

void x1_autosave_age_text(char *out, int size) {
    uint64_t written;
    uint64_t now = (uint64_t)time(0);
    uint64_t age;

    out[0] = 0;
    if (size < 2 || x1_autosave_slot_state(&written) != ZSV_SLOT_VALID)
        return;
    age = now > written ? now - written : 0;
    if (age < 60)
        snprintf(out, (size_t)size, "%s", x1_text(X1_TEXT_MAIN_AUTOSAVE_AGE_NOW));
    else if (age < 3600)
        snprintf(out, (size_t)size, x1_text(X1_TEXT_MAIN_AUTOSAVE_AGE_MINUTES), (int)(age / 60));
    else if (age < 86400)
        snprintf(out, (size_t)size, x1_text(X1_TEXT_MAIN_AUTOSAVE_AGE_HOURS), (int)(age / 3600));
    else
        snprintf(out, (size_t)size, x1_text(X1_TEXT_MAIN_AUTOSAVE_AGE_DAYS), (int)(age / 86400));
}
