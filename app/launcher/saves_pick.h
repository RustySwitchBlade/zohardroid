/* Moving saves in and out from the settings screen's page of the saves (save_files.h): the dialog
 * sequence and the system file/folder chooser, shared by the launcher and the settings over a game. */
#ifndef ZOHAR_APP_SAVES_PICK_H
#define ZOHAR_APP_SAVES_PICK_H

#include "launcher_home.h"
#include "save_files.h"

#include "zohar/zgame.h"
#include "zohar/zp.h"

#include <functional>
#include <mutex>
#include <string>

/* What an export writes. */
enum SavesKind {
    SAVES_KIND_FILE = 0, /* one save, as a card's save file */
    SAVES_KIND_CARD,     /* one save or all of them, into a card image */
    SAVES_KIND_SLOT,     /* the automatic save, as a slot file */
    SAVES_KIND_BACKUP    /* every save, the automatic one too, in a .zip */
};

/* What the saves dialog shows. */
enum SavesStage {
    SAVES_IDLE = 0,
    SAVES_ASK_SOURCE,  /* a file or a folder */
    SAVES_ASK_KIND,    /* a save file or a card image */
    SAVES_ASK_REPLACE, /* slots that are in use */
    SAVES_RESULT
};

/* The system dialog's callback may run on another thread. */
struct SavesPick {
    std::mutex mutex;
    bool open = false, ready = false;
    std::string path; /* empty when cancelled */
};

/* Where a game's saves and main pack live, supplied by the caller. */
struct SavesTarget {
    /* The program of the game's converted data, whose saves are meant. Returns false without data. */
    std::function<bool(const ZGameModule *game, std::string *program)> program;
    /* The game's main pack, which has the icons for export. */
    std::function<std::string(const ZGameModule *game)> main_pack;
    bool game_runs = false; /* the settings over a game: it writes its automatic save over an imported one */
};

struct SavesScreen {
    SavesStage stage = SAVES_IDLE;
    const ZGameModule *game = nullptr;
    bool exporting = false;
    SavesKind kind = SAVES_KIND_FILE;
    bool all = false; /* export: every save */
    int slot = 0;
    std::string source; /* what is imported */
    SaveFilesResult result;
    /* Heap-allocated so an async OS dialog callback never use-after-frees on exit. */
    SavesPick *pick = new SavesPick;

    SavesScreen() = default;
    SavesScreen(const SavesScreen &) = delete;
    SavesScreen &operator=(const SavesScreen &) = delete;
    ~SavesScreen();
};

/* Frees the picker when no system dialog is open. Safe to call more than once. */
void saves_pick_destroy(SavesScreen *s);

/* Starts an import or export for SETTINGS_LINK_IMPORT, SETTINGS_LINK_EXPORT, SETTINGS_LINK_EXPORT_ALL or
 * SETTINGS_LINK_BACKUP.
 * Returns false for another link. */
bool saves_pick_open(SavesScreen *s, int link, const ZGameModule *game, int slot, ZpWindow *window);

/* Whether a saves dialog is on screen. */
bool saves_pick_active(const SavesScreen *s);

/* Clears any open saves prompt stage, leaving any running system dialog intact. */
void saves_pick_clear(SavesScreen *s);

/* The dialog over the settings screen. Returns false when there is nothing to show. */
bool saves_pick_dialog(const SavesScreen *s, HomeDialog *dialog);

/* Handles the player's choice in the saves dialog. Returns true when the save list may have changed
 * and the settings screen should reload. */
bool saves_pick_answer(SavesScreen *s, int choice, ZpWindow *window, const SavesTarget &target);

/* Every frame: runs the import or export for a path chosen in the system's dialog. Returns true
 * when a dialog has ended; sets *reload (if non-null) when the save list may have changed. */
bool saves_pick_poll(SavesScreen *s, const SavesTarget &target, bool *reload = nullptr);

/* Tests only (--launcher-open saves): injects a chosen path as if the system dialog had returned it. */
void saves_pick_inject(SavesScreen *s, const ZGameModule *game, bool exporting, SavesKind kind, bool all, int slot,
                       const std::string &path);

#endif
