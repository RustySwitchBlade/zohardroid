/* Per-game converted data folder: the settings files.data.<id>. */
#ifndef ZOHAR_APP_DATA_FOLDER_H
#define ZOHAR_APP_DATA_FOLDER_H

#include "zohar/zcfg.h"
#include "zohar/zgame.h"

#include <string>
#include <vector>

/* Registers files.data.<id> for each game: a custom folder where its converted packs live,
 * empty for the default <user data>/<id>. */
std::vector<ZcfgOption *> data_folder_register_options(ZcfgRegistry *settings, const std::vector<std::string> &game_ids);
ZcfgOption *data_folder_option(const ZcfgRegistry *settings, const char *game_id);

/* The default data folder for a game: <user data>/<id>, without a trailing separator. */
std::string data_folder_default(const char *game_id);

/* The data folder beside the program executable: <executable>/data/<id>, without a trailing separator. */
std::string data_folder_program(const char *game_id);

/* Whether two folder paths refer to the same location (normalizing separators, and case on Windows). */
bool data_folder_same(const std::string &a, const std::string &b);

/* Whether the program's own folder can be written to (false for read-only installs like /usr/bin). */
bool data_folder_program_writable();

/* A memory card of a phone as a place for converted data. */
struct DataCard {
    std::string root;   /* the application's own folder on it, without a trailing separator */
    std::string name;   /* what the system calls it, may be empty */
    bool large = true;  /* holds files over 4 GB, which a card formatted as FAT32 does not */
};
/* The cards in the phone now (asked for again after a second at the earliest). Empty on the other systems, but for tests:
 * ZOHAR_TEST_CARDS holds lines as zp_storage_cards gives them. */
std::vector<DataCard> data_folder_cards();
/* The data folder for a game on a card: <root>/data/<id>. */
std::string data_folder_on_card(const DataCard &card, const char *game_id);
/* Whether the folder lies on a memory card that is not in the phone. */
bool data_folder_card_missing(const std::string &folder);
/* Whether the file system of a folder below /storage is one that cannot hold files over 4 GB, by the table of mounts that
 * the system shows (text as in /proc/mounts). */
bool data_folder_mount_is_fat32(const std::string &mounts, const std::string &folder);
/* Whether a file in a folder on a memory card has stopped at 4 GB, for a card whose kind the system did not show. */
bool data_folder_hit_fat32(const std::string &folder);

/* Whether portable.txt currently exists beside the program executable. */
bool portable_mode_marker_exists();

/* Creates or removes portable.txt beside the program executable (takes effect on next launch).
 * Returns true on success. */
bool portable_mode_set(bool enabled);

/* The active data folder for a game: files.data.<id> when set, else the default folder. */
std::string data_folder_resolve(const ZGameModule *game, const ZcfgRegistry *settings);

/* The game's main pack path inside its active data folder. */
std::string data_folder_pack_path(const ZGameModule *game, const ZcfgRegistry *settings);

/* Normalizes a folder picked by the user for a game into the value to store in files.data.<id>
 * (empty when it matches the default folder). Appends /<id> unless the picked folder already ends
 * with <id> or already contains this game's own converted main pack without colliding with another
 * game's folder. */
std::string data_folder_choose_path(const ZGameModule *game, const std::string &picked,
                                    const std::vector<std::string> &other_folders);

/* Shortens a folder path in the middle to fit in the dialog while keeping its drive/root and end. */
std::string data_folder_display(const std::string &folder, size_t max_chars = 52);

#endif
