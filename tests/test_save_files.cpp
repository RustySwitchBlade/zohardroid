/* The saves as the launcher lists and moves them (save_files.h), with a small game of the test's own: the
 * list, an import into free and used slots, and an export to both kinds of file and back. */
#include "save_files.h"
#include "small_zip.h"
#include "ui_strings.h"

#include "zohar/zsv.h"
#include "zohar/zsv_card.h"
#include "ztest.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

std::string folder;   /* of the store that opens next */
size_t icon_size = 0; /* of the icon beside the block, 0 for none */

int block_check(const void *block, size_t size) {
    if (size != 64)
        return Z_ERROR_FORMAT;
    return static_cast<const unsigned char *>(block)[0] == 7 ? Z_OK : Z_ERROR_CORRUPT;
}

ZsvStore *store_open(const char *program) {
    return folder.empty() ? nullptr : zsv_store_open(folder.c_str(), "test", program ? program : "A", 20);
}

int folder_files(const char *main_pack, int, const uint8_t *block, uint32_t size, ZsvCardFile *files, int max,
                 int *count) {
    if (max < 1 || !main_pack[0])
        return Z_ERROR_NOT_FOUND;
    files[0].data = const_cast<uint8_t *>(block);
    files[0].size = size;
    *count = 1;
    if (icon_size) {
        static std::vector<uint8_t> icon;
        icon.assign(icon_size, 1);
        if (max < 2)
            return Z_ERROR_RANGE;
        std::snprintf(files[1].name, sizeof(files[1].name), "icon.ico");
        files[1].data = icon.data();
        files[1].size = static_cast<uint32_t>(icon.size());
        *count = 2;
    }
    return Z_OK;
}

const ZsvTransfer kGame = {"TEST-00000Game", 1, 12, block_check, store_open, folder_files};

void write_slot(int slot, unsigned char first) {
    unsigned char block[64] = {first, static_cast<unsigned char>(slot)};
    ZsvStore *store = store_open(nullptr);
    ZTEST_CHECK(store && zsv_slot_write(store, slot, block, sizeof(block)) == Z_OK);
    zsv_store_close(store);
}

/* The two bytes of a slot that write_slot chose, or 0 without a save. */
int slot_value(int slot) {
    unsigned char block[64] = {};
    ZsvStore *store = store_open(nullptr);
    const int result = zsv_slot_read(store, slot, block, sizeof(block));
    zsv_store_close(store);
    return result == Z_OK ? block[0] * 256 + block[1] : 0;
}

std::string file_bytes(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

void put_bytes(const std::string &path, const std::string &bytes) {
    std::ofstream(path, std::ios::binary) << bytes;
}

struct Packed {
    const char *name;
    std::string bytes;
};

void make_zip(const std::string &path, const std::vector<Packed> &files) {
    std::vector<SmallZipFile> in;
    for (const Packed &file : files)
        in.push_back({file.name, std::vector<uint8_t>(file.bytes.begin(), file.bytes.end())});
    const std::vector<uint8_t> zip = small_zip_write(in);
    put_bytes(path, std::string(zip.begin(), zip.end()));
}

/* What the reader gives of a .zip: the names with their sizes, "-" for a file that cannot be read, or "no zip". */
std::string zip_list(const std::vector<uint8_t> &bytes, size_t largest = 1000000, size_t most = 100,
                     size_t total = 1000000) {
    std::string out;
    const bool whole = small_zip_read(
        bytes, largest, total, most, [](const std::string &name) { return name != "skip"; },
        [&out](const std::string &name, const std::vector<uint8_t> *content) {
            out += name + ":" + (content ? std::to_string(content->size()) : "-") + " ";
        });
    return whole ? out : "no zip";
}

void zips() {
    std::vector<uint8_t> noise(3000);
    uint32_t x = 1;
    for (uint8_t &b : noise)
        b = static_cast<uint8_t>((x = x * 1664525u + 1013904223u) >> 24);
    const std::vector<uint8_t> even(50000, 5);
    const std::vector<uint8_t> zip = small_zip_write({{"noise", noise}, {"even", even}, {"skip", noise}, {"none", {}}});
    ZTEST_CHECK(small_zip_is(zip) && zip.size() > 6000 && zip.size() < 8000);
    ZTEST_CHECK_STR(zip_list(zip).c_str(), "noise:3000 even:50000 none:0 ");
    ZTEST_CHECK(small_zip_read(
        zip, 1000000, 1000000, 100, [](const std::string &) { return true; },
        [&](const std::string &name, const std::vector<uint8_t> *content) {
            ZTEST_CHECK(content && *content == (name == "even"   ? even
                                                : name == "none" ? std::vector<uint8_t>()
                                                                 : noise));
        }));
    ZTEST_CHECK_STR(zip_list(zip, 40000).c_str(), "noise:3000 even:- none:0 ");
    ZTEST_CHECK_STR(zip_list(zip, 1000000, 1).c_str(), "noise:3000 ");
    /* All of them together have a limit too, and files that nobody wants do not count. */
    ZTEST_CHECK_STR(zip_list(zip, 1000000, 100, 52999).c_str(), "noise:3000 even:- none:0 ");
    ZTEST_CHECK_STR(zip_list(zip, 1000000, 100, 53000).c_str(), "noise:3000 even:50000 none:0 ");
    ZTEST_CHECK_STR(zip_list(zip, 1000000, 3).c_str(), "noise:3000 even:50000 none:0 ");
    /* A comment after the end is allowed. */
    std::vector<uint8_t> more = zip;
    more[more.size() - 2] = 3;
    more.insert(more.end(), {'a', 'b', 'c'});
    ZTEST_CHECK_STR(zip_list(more).c_str(), "noise:3000 even:50000 none:0 ");
    ZTEST_CHECK_STR(zip_list({}).c_str(), "no zip");
    ZTEST_CHECK_STR(zip_list(small_zip_write({})).c_str(), "");
    /* A cut at any place, and any byte changed: never read as something else, and never past the end. */
    for (size_t n = 0; n < zip.size(); n += n < 200 || n + 300 > zip.size() ? 1 : 37)
        ZTEST_CHECK_STR(
            zip_list(std::vector<uint8_t>(zip.begin(), zip.begin() + static_cast<std::ptrdiff_t>(n))).c_str(),
            "no zip");
    int refused = 0;
    for (size_t n = 0; n<zip.size(); n += n + 300> zip.size() ? 1 : 7)
        for (const int bit : {1, 0x80, 0xFF}) {
            std::vector<uint8_t> bad = zip;
            bad[n] = static_cast<uint8_t>(bad[n] ^ bit);
            small_zip_read(
                bad, 1000000, 1000000, 100, [](const std::string &) { return true; },
                [&](const std::string &, const std::vector<uint8_t> *content) {
                    refused += !content;
                    ZTEST_CHECK(!content || *content == noise || *content == even || content->empty());
                });
        }
    ZTEST_CHECK(refused > 100);
}

int files_in(const std::string &path) {
    int n = 0;
    for ([[maybe_unused]] const auto &entry : std::filesystem::directory_iterator(path))
        n++;
    return n;
}

/* The slot files: the automatic save alone, all saves in a .zip, and both back on another device. */
void slot_files(const std::string &root) {
    std::error_code ec;
    std::vector<SaveFilesSlot> slots;
    ZsvCardCheckReport card = {};
    /* The automatic save alone. Its name gets the ending, and one that is there is kept as with the others. */
    folder = root + "old";
    write_slot(ZSV_SLOT_AUTOSAVE, 7);
    write_slot(1, 7);
    write_slot(12, 7);
    SaveFilesResult r = save_files_export(&kGame, "", ZSV_SLOT_AUTOSAVE, root + "autosave A", true, "");
    ZTEST_CHECK(r.good);
    ZTEST_CHECK_STR(r.message.c_str(), ("Exported to " + root + "autosave A.zsav.").c_str());
    ZTEST_CHECK(file_bytes(root + "autosave A.zsav") == file_bytes(folder + "/autosave.zsav"));
    ZTEST_CHECK(save_files_export(&kGame, "", ZSV_SLOT_AUTOSAVE, root + "autosave A", true, "").good);
    ZTEST_CHECK(std::filesystem::exists(root + "autosave A (2).zsav"));
    /* All of them. */
    r = save_files_back_up(&kGame, "", root + "all saves");
    ZTEST_CHECK(r.good);
    ZTEST_CHECK_STR(r.message.c_str(), ("Exported 3 of 3 saves to " + root + "all saves.zip.").c_str());
    ZTEST_CHECK(save_files_back_up(&kGame, "", root + "all saves.zip").good);
    ZTEST_CHECK(!std::filesystem::exists(root + "all saves.zip.tmp"));

    /* On a new device all are back, byte for byte, the time of each save included. */
    folder = root + "new";
    r = save_files_import(&kGame, "", root + "all saves.zip", false);
    ZTEST_CHECK(r.good);
    ZTEST_CHECK_STR(r.message.c_str(), "Imported 3 of 3 saves.");
    for (const char *name : {"/autosave.zsav", "/slot001.zsav", "/slot012.zsav"})
        ZTEST_CHECK(!file_bytes(folder + name).empty() && file_bytes(folder + name) == file_bytes(root + "old" + name));
    ZTEST_CHECK_EQ(files_in(folder), 3);

    /* Saves that are there stay until the player says otherwise, and then stay as the backup. */
    write_slot(ZSV_SLOT_AUTOSAVE, 7);
    unsigned char mine[64] = {7, 99};
    ZsvStore *store = store_open(nullptr);
    ZTEST_CHECK_EQ(zsv_slot_write(store, ZSV_SLOT_AUTOSAVE, mine, sizeof(mine)), Z_OK);
    zsv_store_close(store);
    ZTEST_CHECK_EQ(slot_value(ZSV_SLOT_AUTOSAVE), 7 * 256 + 99);
    r = save_files_import(&kGame, "", root + "autosave A.zsav", false);
    ZTEST_CHECK(!r.good && r.in_use == 1);
    ZTEST_CHECK_EQ(slot_value(ZSV_SLOT_AUTOSAVE), 7 * 256 + 99);
    ZTEST_CHECK(save_files_import(&kGame, "", root + "autosave A (2).zsav", true).good);
    ZTEST_CHECK_EQ(slot_value(ZSV_SLOT_AUTOSAVE), 7 * 256 + 255);
    {
        std::fstream file(folder + "/autosave.zsav", std::ios::binary | std::ios::in | std::ios::out);
        file.seekp(70);
        file.write("damage", 6);
    }
    ZTEST_CHECK_EQ(slot_value(ZSV_SLOT_AUTOSAVE), 7 * 256 + 99);
    /* A damaged slot file is exported from its backup, and one without a good backup is told. */
    ZTEST_CHECK(save_files_export(&kGame, "", ZSV_SLOT_AUTOSAVE, root + "autosave B.zsav", false, "").good);
    ZTEST_CHECK(file_bytes(root + "autosave B.zsav") == file_bytes(folder + "/autosave.zsav.bak"));
    std::filesystem::remove(folder + "/autosave.zsav.bak", ec);
    r = save_files_export(&kGame, "", ZSV_SLOT_AUTOSAVE, root + "autosave C.zsav", false, "");
    ZTEST_CHECK(!r.good && !r.message.empty() && !std::filesystem::exists(root + "autosave C.zsav"));
    r = save_files_back_up(&kGame, "", root + "without.zip");
    ZTEST_CHECK(!r.good && r.message.find("Exported 2 of 3 saves") == 0);

    /* While the game runs its automatic save is left out, and the others come in. */
    folder = root + "running";
    r = save_files_import(&kGame, "", root + "all saves.zip", false, true);
    ZTEST_CHECK(!r.good && r.in_use == 0 && r.message.find("Imported 2 of 3 saves.") == 0);
    ZTEST_CHECK(r.message.find("the game is running") != std::string::npos);
    ZTEST_CHECK(slot_value(ZSV_SLOT_AUTOSAVE) == 0 && slot_value(12) != 0);

    /* What a slot file must not be: of another release, damaged, of a block the game refuses, or without the slot in
     * its name. Each leaves the folder as it was. */
    folder = root + "refused";
    const std::string good = file_bytes(root + "old/slot001.zsav");
    store = zsv_store_open((root + "japan").c_str(), "test", "B", 20);
    ZTEST_CHECK_EQ(zsv_slot_write(store, 1, mine, sizeof(mine)), Z_OK);
    zsv_store_close(store);
    r = save_files_import(&kGame, "", root + "japan/slot001.zsav", true);
    ZTEST_CHECK(!r.good && r.message.find("another release") != std::string::npos);
    folder = root + "wrong";
    write_slot(3, 9);
    folder = root + "refused";
    ZTEST_CHECK(!save_files_import(&kGame, "", root + "wrong/slot003.zsav", true).good);
    std::string cut = good;
    cut.resize(80);
    put_bytes(root + "slot001 cut.zsav", cut);
    ZTEST_CHECK(!save_files_import(&kGame, "", root + "slot001 cut.zsav", true).good);
    for (const char *name : {"save.zsav", "slot1.zsav", "slot013.zsav", "slot000.zsav", "slot0001.zsav", "slot.zsav"}) {
        put_bytes(root + name, good);
        r = save_files_import(&kGame, "", root + name, true);
        ZTEST_CHECK(!r.good && r.message.find("name does not start") != std::string::npos);
    }
    ZTEST_CHECK_EQ(files_in(folder), 0);
    put_bytes(root + "Slot002 (1).ZSAV", good);
    ZTEST_CHECK(save_files_import(&kGame, "", root + "Slot002 (1).ZSAV", false).good);
    ZTEST_CHECK_EQ(slot_value(2), 7 * 256 + 1);

    /* A .zip as people pass them on: a save file and a card in folders, beside other files, whose names cannot lead
     * out of the folder of the saves. */
    folder = root + "old";
    ZTEST_CHECK(save_files_export(&kGame, "", 1, root + "a.psu", false, "pack").good);
    ZTEST_CHECK(save_files_export(&kGame, "", 12, root + "b.ps2", true, "pack").good);
    ZTEST_CHECK(zsv_card_check_image((root + "b.ps2").c_str(), &card) == Z_OK && card.folders == 1);
    make_zip(root + "mixed.zip", {{"readme.txt", "ZSV1 is no save here"},
                                  {"saves/A.PSU", file_bytes(root + "a.psu")},
                                  {"cards\\b.ps2", file_bytes(root + "b.ps2")},
                                  {"../../slot007.zsav", good},
                                  {"__MACOSX/._slot008.zsav", "x"},
                                  {"slot009.zsav.bak", good}});
    folder = root + "mixed";
    r = save_files_import(&kGame, "", root + "mixed.zip", false);
    ZTEST_CHECK(r.good && r.message == "Imported 3 of 3 saves.");
    ZTEST_CHECK(slot_value(1) && slot_value(7) && slot_value(12));
    ZTEST_CHECK_EQ(files_in(folder), 3);
    make_zip(root + "broken.zip", {{"slot004.zsav", cut}, {"slot005.zsav", good}, {"card.ps2", "no card"}});
    r = save_files_import(&kGame, "", root + "broken.zip", false);
    ZTEST_CHECK(!r.good && r.message.find("Imported 1 of 3 saves. Damaged or not readable: 2.") == 0);
    make_zip(root + "empty.zip", {{"readme.txt", "nothing"}});
    r = save_files_import(&kGame, "", root + "empty.zip", false);
    ZTEST_CHECK(!r.good && r.message.find("no saves of this game") != std::string::npos);
    std::string half = file_bytes(root + "all saves.zip");
    half.resize(half.size() / 2);
    put_bytes(root + "half.zip", half);
    r = save_files_import(&kGame, "", root + "half.zip", true);
    ZTEST_CHECK(!r.good && r.message.find("damaged") != std::string::npos);

    /* A slot is taken once: with two files for it in a .zip, or the same .zip twice, the player's own save stays as
     * the backup. */
    const auto backup_value = [&](int slot) {
        unsigned char block[64] = {};
        uint32_t size = 0;
        char name[32];
        std::snprintf(name, sizeof(name), "/slot%03d.zsav.bak", slot);
        ZsvStore *of = store_open(nullptr);
        const int result = zsv_file_read(of, (folder + name).c_str(), block, sizeof(block), &size);
        zsv_store_close(of);
        return result == Z_OK ? block[0] * 256 + block[1] : 0;
    };
    folder = root + "other";
    unsigned char theirs[64] = {7, 50};
    store = store_open(nullptr);
    ZTEST_CHECK_EQ(zsv_slot_write(store, 1, theirs, sizeof(theirs)), Z_OK);
    zsv_store_close(store);
    ZTEST_CHECK(save_files_export(&kGame, "", 1, root + "one more.psu", false, "pack").good);
    make_zip(root + "double.zip", {{"a/slot001.zsav", good},
                                   {"b/slot001.zsav", file_bytes(folder + "/slot001.zsav")},
                                   {"one more.psu", file_bytes(root + "one more.psu")}});
    folder = root + "mine";
    store = store_open(nullptr);
    ZTEST_CHECK_EQ(zsv_slot_write(store, 1, mine, sizeof(mine)), Z_OK);
    zsv_store_close(store);
    r = save_files_import(&kGame, "", root + "double.zip", false);
    ZTEST_CHECK(!r.good && r.in_use == 1 && slot_value(1) == 7 * 256 + 99);
    for (int again = 0; again < 3; again++) {
        r = save_files_import(&kGame, "", root + "double.zip", true);
        ZTEST_CHECK(r.good && r.message == "Imported 1 of 1 saves.");
        ZTEST_CHECK_EQ(slot_value(1), 7 * 256 + 1);
        ZTEST_CHECK_EQ(backup_value(1), 7 * 256 + 99);
    }
    /* The same save from a card: asked about like any other, and then left as it is. */
    for (const bool replace : {false, true}) {
        r = save_files_import(&kGame, "", root + "a.psu", replace);
        ZTEST_CHECK(replace ? r.good : r.in_use == 1);
        ZTEST_CHECK_EQ(backup_value(1), 7 * 256 + 99);
    }

    /* A slot that holds anything is asked about: a damaged save, and a file that the program may not open. */
    folder = root + "asks";
    write_slot(1, 7);
    std::filesystem::resize_file(folder + "/slot001.zsav", 70, ec);
    for (const char *source : {"old/slot001.zsav", "one more.psu"}) {
        r = save_files_import(&kGame, "", root + source, false);
        ZTEST_CHECK(!r.good && r.in_use == 1);
    }
    ZTEST_CHECK_EQ(std::filesystem::file_size(folder + "/slot001.zsav", ec), 70);
    std::filesystem::remove(folder + "/slot001.zsav", ec);
    std::filesystem::create_directory(folder + "/slot001.zsav", ec); /* stands in for one that cannot be opened */
    ZTEST_CHECK(save_files_list(&kGame, "", &slots) && slots.size() == 1 && !slots[0].can_export);
    ZTEST_CHECK_EQ(save_files_import(&kGame, "", root + "one more.psu", false).in_use, 1);

    /* Nothing to back up writes no file. A target that cannot be written is told. */
    folder = root + "nothing";
    ZTEST_CHECK(!save_files_back_up(&kGame, "", root + "none.zip").good);
    ZTEST_CHECK(!std::filesystem::exists(root + "none.zip"));
    folder = root + "old";
    r = save_files_back_up(&kGame, "", root + "no such folder/x.zip");
    ZTEST_CHECK(!r.good && r.message.find("could not be written") != std::string::npos);
}

} // namespace

int main(int argc, char **argv) {
    const std::string root = std::string(argc > 1 ? argv[1] : ".") + "/test_save_files_root/";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    ui_strings_register();
    std::vector<SaveFilesSlot> slots;

    /* Without a folder the list says so and nothing is moved. */
    ZTEST_CHECK(!save_files_list(&kGame, "", &slots));
    ZTEST_CHECK(!save_files_import(&kGame, "", root + "card.mcd", false).good);

    /* The list: the automatic save first, then the slots by the game's own numbers. */
    folder = root + "from";
    ZTEST_CHECK(save_files_list(&kGame, "", &slots) && slots.empty());
    write_slot(4, 7);
    write_slot(1, 7);
    write_slot(ZSV_SLOT_AUTOSAVE, 7);
    ZTEST_CHECK(save_files_list(&kGame, "", &slots));
    ZTEST_CHECK_EQ(slots.size(), 3);
    ZTEST_CHECK(slots[0].slot == ZSV_SLOT_AUTOSAVE && slots[0].can_export);
    ZTEST_CHECK_STR(slots[1].name.c_str(), "Slot 1");
    ZTEST_CHECK_STR(slots[2].name.c_str(), "Slot 4");
    ZTEST_CHECK(slots[1].can_export && slots[2].slot == 4);
    ZTEST_CHECK_EQ(slots[1].state.size(), std::strlen("2026-01-31 12:00"));

    /* A date that the system's calendar does not have: the save's time is not part of what is checked. */
    write_slot(5, 7);
    {
        std::fstream file(folder + "/slot005.zsav", std::ios::binary | std::ios::in | std::ios::out);
        file.seekp(32);
        file.write("ÿÿÿÿÿÿÿ", 8);
        ZTEST_CHECK(file.good());
    }
    ZTEST_CHECK(save_files_list(&kGame, "", &slots) && slots.size() == 4);
    ZTEST_CHECK(slots[3].can_export && slots[3].state == "\xE2\x80\x94");
    std::filesystem::remove(folder + "/slot005.zsav", ec);

    /* The kind of file follows its name, then the kind chosen. */
    ZTEST_CHECK(save_files_export(&kGame, "", 1, root + "one", false, "pack").good);
    ZTEST_CHECK(std::filesystem::exists(root + "one.psu"));
    const auto written = std::filesystem::last_write_time(root + "one.psu", ec);
    ZTEST_CHECK(save_files_export(&kGame, "", 4, root + "one", false, "pack").good);
    ZTEST_CHECK(std::filesystem::exists(root + "one (2).psu"));
    ZTEST_CHECK(std::filesystem::last_write_time(root + "one.psu", ec) == written);
    ZTEST_CHECK(save_files_export(&kGame, "", 1, root + "card.MCD", false, "pack").good);
    ZTEST_CHECK(save_files_export(&kGame, "", 4, root + "card.MCD", false, "pack").good);
    ZTEST_CHECK(std::filesystem::file_size(root + "card.MCD", ec) > 8000000);
    ZTEST_CHECK(save_files_export(&kGame, "", 1, root + "named", true, "pack").good);
    ZTEST_CHECK(std::filesystem::exists(root + "named.ps2"));
    /* A card image that is there is taken by the name it has. */
    std::filesystem::rename(root + "named.ps2", root + "named", ec);
    ZTEST_CHECK(save_files_export(&kGame, "", 4, root + "named", true, "pack").good);
    ZTEST_CHECK(!std::filesystem::exists(root + "named.ps2"));
    /* A card named .ps2 is a card image, and takes every save exported to it. */
    ZTEST_CHECK(save_files_export(&kGame, "", 1, root + "phone.ps2", false, "pack").good);
    ZTEST_CHECK(save_files_export(&kGame, "", 4, root + "phone.ps2", false, "pack").good);
    ZTEST_CHECK(!std::filesystem::exists(root + "phone.ps2.psu"));
    ZsvCardCheckReport card = {};
    ZTEST_CHECK_EQ(zsv_card_check_image((root + "phone.ps2").c_str(), &card), Z_OK);
    ZTEST_CHECK_EQ(card.folders, 2);
    /* The card image chosen in the dialog while the name still has the other kind's extension. */
    ZTEST_CHECK(save_files_export(&kGame, "", 1, root + "kept.psu", true, "pack").good);
    ZTEST_CHECK(!std::filesystem::exists(root + "kept.psu"));
    ZTEST_CHECK_EQ(zsv_card_check_image((root + "kept.ps2").c_str(), &card), Z_OK);
    ZTEST_CHECK(save_files_export(&kGame, "", 4, root + "kept.psu", true, "pack").good);
    ZTEST_CHECK(std::filesystem::exists(root + "kept (2).ps2"));
    ZTEST_CHECK(zsv_card_check_image((root + "kept.ps2").c_str(), &card) == Z_OK && card.folders == 1);
    const SaveFilesResult none = save_files_export(&kGame, "", 1, root + "none.psu", false, "");
    ZTEST_CHECK(!none.good && !none.message.empty() && !std::filesystem::exists(root + "none.psu"));

    /* Every used slot in one card, without the automatic save. */
    SaveFilesResult all = save_files_export_all(&kGame, "", root + "all", "pack");
    ZTEST_CHECK(all.good);
    ZTEST_CHECK_STR(all.message.c_str(), ("Exported 2 of 2 saves to " + root + "all.ps2.").c_str());
    ZTEST_CHECK(zsv_card_check_image((root + "all.ps2").c_str(), &card) == Z_OK && card.folders == 2);
    /* Again into the same card: the saves there are replaced. */
    ZTEST_CHECK(save_files_export_all(&kGame, "", root + "all.ps2", "pack").good);
    ZTEST_CHECK(zsv_card_check_image((root + "all.ps2").c_str(), &card) == Z_OK && card.folders == 2);
    /* A damaged save is told and does not keep the others back. */
    write_slot(6, 9);
    all = save_files_export_all(&kGame, "", root + "some.ps2", "pack");
    ZTEST_CHECK(!all.good && all.message.find("Exported 2 of 3 saves") == 0);
    /* More saves than the card has room for: as many as fit, and the card stays whole. */
    folder = root + "many";
    for (int slot = 1; slot <= 12; slot++)
        write_slot(slot, 7);
    icon_size = 1000000;
    all = save_files_export_all(&kGame, "", root + "full.ps2", "pack");
    icon_size = 0;
    ZTEST_CHECK(!all.good && all.message.find("Exported 8 of 12 saves") == 0);
    ZTEST_CHECK(all.message.find("no room for the others") != std::string::npos);
    ZTEST_CHECK(zsv_card_check_image((root + "full.ps2").c_str(), &card) == Z_OK && card.folders == 8);
    /* Nothing to export writes no file. */
    folder = root + "nothing";
    ZTEST_CHECK(!save_files_export_all(&kGame, "", root + "nothing.ps2", "pack").good);
    ZTEST_CHECK(!std::filesystem::exists(root + "nothing.ps2"));

    /* A used slot is kept until the player says otherwise; the others are in all the same. */
    folder = root + "to";
    ZTEST_CHECK(save_files_import(&kGame, "", root + "one.psu", false).good);
    SaveFilesResult r = save_files_import(&kGame, "", root + "card.MCD", false);
    ZTEST_CHECK(!r.good && r.in_use == 1);
    ZTEST_CHECK(save_files_list(&kGame, "", &slots) && slots.size() == 2);
    r = save_files_import(&kGame, "", root + "card.MCD", true);
    ZTEST_CHECK(r.good && r.in_use == 0);
    folder = root + "phone";
    ZTEST_CHECK(save_files_import(&kGame, "", root + "phone.ps2", false).good);
    ZTEST_CHECK(save_files_list(&kGame, "", &slots) && slots.size() == 2);
    ZTEST_CHECK(!save_files_import(&kGame, "", root + "absent.psu", false).good);

    zips();
    slot_files(root);
    ZTEST_END();
}
