/* Memory cards of a phone as a place for converted game data (data_folder.h): which are offered, which cannot hold the
 * data's files, and a card that was taken out. The cards come from ZOHAR_TEST_CARDS. */
#include "data_folder.h"

#include "zohar/zp.h"
#include "ztest.h"

#include <string>

int main() {
    zp_init("zohar-test");
    /* As Android 10 and 14 show the mounts to an application, the card's own line among others. */
    const std::string mounts =
        "tmpfs /mnt tmpfs rw,seclabel 0 0\n"
        "/dev/block/vold/public:179,1 /mnt/media_rw/1234-ABCD vfat rw,dirsync,nosuid 0 0\n"
        "/dev/block/vold/public:179,2 /mnt/media_rw/5678-EF01 exfat rw,dirsync,nosuid 0 0\n"
        "/dev/fuse /storage/1234-ABCD fuse rw,lazytime,nosuid 0 0\n"
        "/dev/fuse /storage/emulated fuse rw,lazytime 0 0";
    const std::string app = "/Android/data/io.github.projectzohar.android/files";
    ZTEST_CHECK(data_folder_mount_is_fat32(mounts, "/storage/1234-ABCD" + app));
    ZTEST_CHECK(data_folder_mount_is_fat32(mounts, "/storage/1234-ABCD"));
    ZTEST_CHECK(!data_folder_mount_is_fat32(mounts, "/storage/5678-EF01" + app));
    ZTEST_CHECK(!data_folder_mount_is_fat32(mounts, "/storage/9999-0000" + app));
    ZTEST_CHECK(!data_folder_mount_is_fat32(mounts, "/storage/emulated/0" + app));
    ZTEST_CHECK(!data_folder_mount_is_fat32(mounts, "/home/someone/1234-ABCD"));
    /* Samsung's driver for both kinds. */
    ZTEST_CHECK(data_folder_mount_is_fat32("/dev/block/vold/public:179,65 /mnt/media_rw/1234-ABCD sdfat rw,nosuid,uid=1023,fs=vfat:32,codepage=437 0 0", "/storage/1234-ABCD" + app));
    ZTEST_CHECK(!data_folder_mount_is_fat32("/dev/block/vold/public:179,65 /mnt/media_rw/1234-ABCD sdfat rw,nosuid,uid=1023,fs=exfat,codepage=437 0 0", "/storage/1234-ABCD" + app));
    ZTEST_CHECK(!data_folder_mount_is_fat32("", "/storage/1234-ABCD" + app));
    ZTEST_CHECK(!data_folder_mount_is_fat32("one two", "/storage/1234-ABCD" + app));

    /* A folder of that name on a computer is no card. */
    ZTEST_CHECK(!data_folder_card_missing("/storage/games/x1"));
    ztest_setenv("ZOHAR_TEST_CARDS", ("/storage/5678-EF01" + app + "\tSanDisk SD card\n/storage/0F0F-1111" + app + "/\t\n").c_str());
    const std::vector<DataCard> cards = data_folder_cards();
    ZTEST_CHECK_EQ(cards.size(), 2u);
    if (cards.size() == 2) {
        ZTEST_CHECK(cards[0].name == "SanDisk SD card");
        ZTEST_CHECK(cards[0].root == "/storage/5678-EF01" + app);
        ZTEST_CHECK(cards[1].name.empty());
        ZTEST_CHECK(cards[1].root == "/storage/0F0F-1111" + app);
        ZTEST_CHECK(data_folder_on_card(cards[0], "x1") == "/storage/5678-EF01" + app + "/data/x1");
    }
    /* Data on a card that is there, on one that is not, and in the phone. */
    ZTEST_CHECK(!data_folder_card_missing("/storage/5678-EF01" + app + "/data/x1"));
    ZTEST_CHECK(data_folder_card_missing("/storage/1234-ABCD" + app + "/data/x1"));
    ZTEST_CHECK(!data_folder_card_missing("/storage/emulated/0" + app + "/data/x1"));
    ZTEST_CHECK(!data_folder_card_missing("/home/someone/games/x1"));
    ZTEST_CHECK(!data_folder_card_missing(""));
    zp_shutdown();
    ZTEST_END();
}
