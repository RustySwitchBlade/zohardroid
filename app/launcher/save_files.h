/* The saves of a game as the launcher lists them, and their way in and out: the import of a memory card
 * image, a folder card, a .psu or a .max file, and the export of a slot (zohar/zsv_transfer.h); and of the
 * program's own slot files (.zsav), which alone can hold the automatic save, one by one or all of them in a .zip,
 * for another device. The words are in the interface language.
 *
 * A source and a target are paths or, on Android, documents (zp_is_document), which are read and written by way of
 * a file in the cache folder.
 *
 * Nothing here draws. program is the release the converted data are of, "" for the one the game's code
 * follows: each release has saves of its own. */
#ifndef ZOHAR_APP_SAVE_FILES_H
#define ZOHAR_APP_SAVE_FILES_H

#include "zohar/zsv_transfer.h"

#include <string>
#include <vector>

struct SaveFilesSlot {
    int slot = 0;
    std::string name;  /* by the number that the game's save screen shows */
    std::string state; /* when it was written, or why it is not read */
    bool can_export = false;
};

/* The automatic save first, when there is one, then each slot that holds something. Returns false when the
 * folder of the saves cannot be opened. */
bool save_files_list(const ZsvTransfer *t, const std::string &program, std::vector<SaveFilesSlot> *out);

struct SaveFilesResult {
    bool good = false;
    std::string message;
    int in_use = 0; /* import: the saves left out because their slot has one */
};
/* Takes every save of the game in source into the slot of its number. A slot that holds a save is only
 * replaced with replace. source is one of the files above, or a .zip with any of them in it. The slot of a .zsav is
 * told by its name, as the export and the saves folder give it. With game_runs the automatic save is left out: the
 * game writes its own over it. */
SaveFilesResult save_files_import(const ZsvTransfer *t, const std::string &program, const std::string &source,
                                  bool replace, bool game_runs = false);
/* Writes a slot to a file: a .psu file or, for the name of a card image or with card_image, into that
 * image. main_pack: the game's main pack, which has the icons. The automatic save becomes a .zsav, whatever
 * card_image says: it is not bound to a slot of a card. */
SaveFilesResult save_files_export(const ZsvTransfer *t, const std::string &program, int slot, const std::string &target,
                                  bool card_image, const std::string &main_pack);
/* Writes every used slot into one card image, as many as it has room for. The automatic save stays out. */
SaveFilesResult save_files_export_all(const ZsvTransfer *t, const std::string &program, const std::string &target,
                                      const std::string &main_pack);
/* Writes every save of the game, the automatic one first, into one new .zip of slot files. A damaged one is left out
 * and told. */
SaveFilesResult save_files_back_up(const ZsvTransfer *t, const std::string &program, const std::string &target);

#endif
