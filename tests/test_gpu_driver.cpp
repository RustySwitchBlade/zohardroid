/* Another graphics driver (gpu_driver.h, driver_package.h): what is taken as a package, how it is kept, and when it is
 * given up. No driver is loaded here. */
#include "driver_package.h"
#include "gpu_driver.h"

#include "ztest.h"

#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

const char kMeta[] = "{\n  \"schemaVersion\": 1,\n  \"name\": \"Turnip \\\"T1\\\"\", \"description\": \"a\\nb\",\n"
                     "  \"author\": \"Someone\", \"list\": [1, {\"name\": \"inner\"}, []], \"none\": null,\n"
                     "  \"driverVersion\": \"27.0.0\", \"minApi\": 30, \"libraryName\": \"vulkan.test.so\"\n}\n";

std::vector<uint8_t> bytes_of(const std::string &text) {
    return {text.begin(), text.end()};
}

/* A header as a shared library for a processor has it (183 is arm64). */
std::vector<uint8_t> library(unsigned char machine = 183, unsigned char filling = 1) {
    std::vector<uint8_t> b(5000, filling);
    const unsigned char head[20] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, machine, 0};
    std::copy(head, head + sizeof(head), b.begin());
    return b;
}

std::vector<uint8_t> package(const std::string &meta, const std::vector<SmallZipFile> &files) {
    std::vector<SmallZipFile> all = {{"meta.json", bytes_of(meta)}};
    all.insert(all.end(), files.begin(), files.end());
    return small_zip_write(all);
}

int read(const std::vector<uint8_t> &zip) {
    DriverPackage unused;
    return driver_package_read(zip, &unused);
}

std::string with(std::string text, const std::string &from, const std::string &to) {
    const size_t at = text.find(from);
    ZTEST_CHECK(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

void packages() {
    DriverPackage p;
    const std::vector<uint8_t> good =
        package(kMeta, {{"vulkan.test.so", library()}, {"libhelp-1.so", library()}, {"README.txt", bytes_of("hello")}});
    ZTEST_CHECK_EQ(driver_package_read(good, &p), DRIVER_PACKAGE_OK);
    ZTEST_CHECK_STR(p.name.c_str(), "Turnip \"T1\"");
    ZTEST_CHECK_STR(p.version.c_str(), "27.0.0");
    ZTEST_CHECK_STR(p.author.c_str(), "Someone");
    ZTEST_CHECK_STR(p.library.c_str(), "vulkan.test.so");
    ZTEST_CHECK(p.min_api == 30 && p.files.size() == 2 && p.files[0].bytes == library());
    /* Without the name of the library the only one is meant. */
    const std::string nameless = with(kMeta, ", \"libraryName\": \"vulkan.test.so\"", "");
    ZTEST_CHECK_EQ(driver_package_read(package(nameless, {{"a.so", library()}}), &p), DRIVER_PACKAGE_OK);
    ZTEST_CHECK_STR(p.library.c_str(), "a.so");
    ZTEST_CHECK_EQ(read(package(nameless, {{"a.so", library()}, {"b.so", library()}})), DRIVER_PACKAGE_UNKNOWN);

    /* No package. */
    ZTEST_CHECK_EQ(read({}), DRIVER_PACKAGE_NO_ZIP);
    ZTEST_CHECK_EQ(read(library()), DRIVER_PACKAGE_NO_ZIP);
    std::vector<uint8_t> cut = good;
    cut.resize(cut.size() - 30);
    ZTEST_CHECK_EQ(read(cut), DRIVER_PACKAGE_NO_ZIP);
    ZTEST_CHECK_EQ(read(small_zip_write({{"vulkan.test.so", library()}})), DRIVER_PACKAGE_UNKNOWN);
    ZTEST_CHECK_EQ(read(package(kMeta, {})), DRIVER_PACKAGE_UNKNOWN);
    ZTEST_CHECK_EQ(read(package(kMeta, {{"other.so", library()}})), DRIVER_PACKAGE_UNKNOWN);
    for (const char *meta : {"", "[]", "{", "{\"name\": \"x\"", "{\"name\" \"x\"}", "{\"name\": \"x}", "{\"name\": }",
                             "{\"libraryName\": \"vulkan.test.so\"}", "nothing"})
        ZTEST_CHECK_EQ(read(package(meta, {{"vulkan.test.so", library()}})), DRIVER_PACKAGE_UNKNOWN);
    ZTEST_CHECK_EQ(read(package(std::string(100000, '['), {{"vulkan.test.so", library()}})), DRIVER_PACKAGE_UNKNOWN);

    /* A library for another processor, or something that is none. */
    ZTEST_CHECK_EQ(read(package(kMeta, {{"vulkan.test.so", library(62)}})), DRIVER_PACKAGE_CHIP);
    ZTEST_CHECK_EQ(read(package(kMeta, {{"vulkan.test.so", library()}, {"b.so", bytes_of("text")}})),
                   DRIVER_PACKAGE_CHIP);

    /* Names that would lead out of the folder are never a library of it. */
    for (const char *name : {"../vulkan.test.so", "/vulkan.test.so", "sub/vulkan.test.so", "..\\vulkan.test.so",
                             ".vulkan.test.so", "vulkan test.so"}) {
        const std::string meta =
            with(kMeta, "vulkan.test.so", with(name, name[2] == '\\' ? "\\" : "v", name[2] == '\\' ? "\\\\" : "v"));
        ZTEST_CHECK_EQ(read(package(meta, {{name, library()}})), DRIVER_PACKAGE_UNKNOWN);
    }
    /* A byte changed in the packed library. */
    std::vector<uint8_t> bad = good;
    bad[good.size() / 2] ^= 0x10;
    ZTEST_CHECK(read(bad) != DRIVER_PACKAGE_OK);
    /* Long and strange names stay one short line. */
    std::string longer = with(kMeta, "Turnip \\\"T1\\\"", "A\\u0041\\n" + std::string(200, 'x'));
    ZTEST_CHECK_EQ(driver_package_read(package(longer, {{"vulkan.test.so", library()}}), &p), DRIVER_PACKAGE_OK);
    ZTEST_CHECK(p.name.size() == 80 && p.name.compare(0, 4, "AA x") == 0);
}

int folders_in(const std::string &path) {
    int n = 0;
    for (const auto &entry : std::filesystem::directory_iterator(path))
        n += entry.is_directory();
    return n;
}

bool keeps_rights(const std::string &folder) {
    const std::string probe = folder + "probe";
    std::ofstream(probe) << "x";
    std::error_code ec;
    std::filesystem::permissions(probe, std::filesystem::perms::owner_read, ec);
    const auto rights = std::filesystem::status(probe, ec).permissions();
    std::filesystem::remove(probe, ec);
    return (rights & std::filesystem::perms::owner_write) == std::filesystem::perms::none;
}

void keeping(const std::string &folder) {
    GpuDriver d, now;
    const std::vector<uint8_t> first = package(kMeta, {{"vulkan.test.so", library()}});
    const std::vector<uint8_t> second = package(with(kMeta, "27.0.0", "28.1.0"), {{"vulkan.test.so", library(183, 2)}});
    ZTEST_CHECK(!gpu_driver_chosen(folder, &d));
    ZTEST_CHECK_EQ(gpu_driver_install(folder, first, 29, &d), GPU_DRIVER_TOO_NEW);
    ZTEST_CHECK(!gpu_driver_chosen(folder, &d));
    ZTEST_CHECK_EQ(gpu_driver_install("", first, 33, &d), GPU_DRIVER_NOT_WRITTEN);
    ZTEST_CHECK_EQ(gpu_driver_install(folder, first, 33, &d), GPU_DRIVER_OK);
    ZTEST_CHECK(gpu_driver_chosen(folder, &now) && now.id == d.id && now.library == "vulkan.test.so");
    ZTEST_CHECK_STR(now.version.c_str(), "27.0.0");
    /* Nothing changes a stored driver, where the file system keeps such rights (one of Windows on Linux does not). */
    if (keeps_rights(folder)) {
        const auto rights = std::filesystem::status(folder + d.id + "/vulkan.test.so").permissions();
        ZTEST_CHECK((rights & std::filesystem::perms::owner_write) == std::filesystem::perms::none);
    }
    /* The same again, then another one in its place. */
    ZTEST_CHECK_EQ(gpu_driver_install(folder, first, 33, &d), GPU_DRIVER_OK);
    ZTEST_CHECK_EQ(gpu_driver_install(folder, second, 33, &now), GPU_DRIVER_OK);
    ZTEST_CHECK(now.id != d.id && now.version == "28.1.0" && folders_in(folder) == 1);
    /* What is no driver leaves the one that is there. */
    ZTEST_CHECK_EQ(gpu_driver_install(folder, bytes_of("hello"), 33, &d), GPU_DRIVER_NO_PACKAGE);
    ZTEST_CHECK_EQ(gpu_driver_install(folder, package(kMeta, {{"vulkan.test.so", library(3)}}), 33, &d),
                   GPU_DRIVER_CHIP);
    ZTEST_CHECK(gpu_driver_chosen(folder, &d) && d.id == now.id);
    /* A note that does not fit the folder is no choice. */
    std::ofstream(folder + "chosen.txt") << "../../etc\nvulkan.test.so\nx\ny\n";
    ZTEST_CHECK(!gpu_driver_chosen(folder, &d));
    std::ofstream(folder + "chosen.txt") << now.id << "\n";
    ZTEST_CHECK(!gpu_driver_chosen(folder, &d));
    ZTEST_CHECK_EQ(gpu_driver_install(folder, first, 33, &d), GPU_DRIVER_OK);
    gpu_driver_remove(folder);
    ZTEST_CHECK(!gpu_driver_chosen(folder, &d) && !std::filesystem::exists(folder));
}

void crashes(const std::string &folder) {
    const std::vector<uint8_t> zip = package(kMeta, {{"vulkan.test.so", library()}});
    /* An hour from now, so that every start noted below came before it, on a slow disk too. */
    const auto end = [](int how) { return ZTrialEnd{how, static_cast<int64_t>(std::time(nullptr)) + 3600}; };
    const ZTrialEnd crash = end(ZTRIAL_END_CRASH), other = end(ZTRIAL_END_OTHER);
    GpuDriver d;
    std::string gone;
    ZTEST_CHECK(gpu_driver_begin(folder, crash, 0, &gone) == nullptr && gone.empty()); /* none is chosen */
    /* A run that is ended by the system or the player while it starts says nothing; a crash gives the driver up. */
    ZTEST_CHECK_EQ(gpu_driver_install(folder, zip, 33, &d), GPU_DRIVER_OK);
    ZTEST_CHECK(gpu_driver_begin(folder, crash, 0, &gone) != nullptr); /* that crash was before the driver */
    ZTEST_CHECK(gpu_driver_begin(folder, other, 0, &gone) != nullptr && gone.empty());
    ZTEST_CHECK(gpu_driver_begin(folder, crash, 0, &gone) == nullptr);
    ZTEST_CHECK_STR(gone.c_str(), "Turnip \"T1\"");
    ZTEST_CHECK(!gpu_driver_chosen(folder, &d));
    ZTEST_CHECK(gpu_driver_begin(folder, crash, 0, &gone) == nullptr && gone.empty()); /* told once */
    /* Chosen again it gets another chance. Once it has worked, for ten seconds or to the end, one crash is forgiven. */
    ZTEST_CHECK_EQ(gpu_driver_install(folder, zip, 33, &d), GPU_DRIVER_OK);
    GpuDriverRun *run = gpu_driver_begin(folder, crash, 0, &gone);
    gpu_driver_made(run);
    gpu_driver_made(run);
    gpu_driver_turn(run, 5);
    gpu_driver_turn(run, 9000000000ull);
    gpu_driver_turn(run, 10000000006ull);
    run = gpu_driver_begin(folder, crash, 0, &gone); /* a crash in the middle of play is none of the start */
    ZTEST_CHECK(run != nullptr);
    gpu_driver_made(run);
    run = gpu_driver_begin(folder, crash, 0, &gone);
    ZTEST_CHECK(run != nullptr && gone.empty());
    gpu_driver_end(run);
    run = gpu_driver_begin(folder, crash, 0, &gone);
    ZTEST_CHECK(run != nullptr);
    gpu_driver_made(run);
    ZTEST_CHECK(gpu_driver_begin(folder, crash, 0, &gone) != nullptr);
    ZTEST_CHECK(gpu_driver_begin(folder, crash, 0, &gone) == nullptr && !gone.empty());
    /* One that hangs while the device is made is closed by the player, which is no crash: twice in a row is enough.
     * Once the device is there, closing the game early says nothing, however often. */
    ZTEST_CHECK_EQ(gpu_driver_install(folder, zip, 33, &d), GPU_DRIVER_OK);
    for (int start = 0; start < 6; start++) {
        run = gpu_driver_begin(folder, other, 0, &gone);
        ZTEST_CHECK(run != nullptr && gone.empty());
        gpu_driver_made(run);
    }
    ZTEST_CHECK(gpu_driver_begin(folder, other, 0, &gone) != nullptr);
    ZTEST_CHECK(gpu_driver_begin(folder, other, 0, &gone) != nullptr && gone.empty());
    ZTEST_CHECK(gpu_driver_begin(folder, other, 0, &gone) == nullptr && !gone.empty());
    ZTEST_CHECK(!gpu_driver_chosen(folder, &d));
    /* The notes of the start guard go with the driver, and are begun anew with the next one or the same again. */
    ZTEST_CHECK_EQ(gpu_driver_install(folder, zip, 33, &d), GPU_DRIVER_OK);
    run = gpu_driver_begin(folder, other, 0, &gone);
    const std::string notes = gpu_driver_start_notes(run);
    std::ofstream(notes) << "x";
    gpu_driver_end(run);
    ZTEST_CHECK(std::filesystem::exists(notes));
    ZTEST_CHECK_EQ(gpu_driver_install(folder, zip, 33, &d), GPU_DRIVER_OK);
    ZTEST_CHECK(!std::filesystem::exists(notes));
    /* No note, no driver: a crash would come again at every start. It stays chosen for a better day. */
    std::filesystem::create_directory(folder + "driver.steps");
    ZTEST_CHECK(gpu_driver_begin(folder, other, 0, &gone) == nullptr && gone.empty());
    ZTEST_CHECK(gpu_driver_chosen(folder, &d));
    /* One that finds no graphics chip is given up at once. */
    ZTEST_CHECK_EQ(gpu_driver_install(folder, zip, 33, &d), GPU_DRIVER_OK);
    run = gpu_driver_begin(folder, other, 0, &gone);
    ZTEST_CHECK_STR(gpu_driver_failed(run).c_str(), "Turnip \"T1\"");
    ZTEST_CHECK(!gpu_driver_chosen(folder, &d));
    gpu_driver_turn(nullptr, 1);
    gpu_driver_end(nullptr);
    ZTEST_CHECK(gpu_driver_failed(nullptr).empty());
    /* This computer has no such drivers. */
    ZTEST_CHECK(gpu_driver_folder().empty() && !gpu_driver_possible("Adreno (TM) 650"));
}

} // namespace

int main(int argc, char **argv) {
    const std::string root = std::string(argc > 1 ? argv[1] : ".") + "/test_gpu_driver_root/";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    /* A real package, when one is given: not a part of the tests, since none is in the project. */
    if (argc > 2) {
        std::ifstream in(argv[2], std::ios::binary);
        const std::vector<uint8_t> zip(std::istreambuf_iterator<char>(in), {});
        GpuDriver d;
        const int result = gpu_driver_install(root, zip, 33, &d);
        std::printf("%s: %d, %s, %s, %s, %s\n", argv[2], result, d.name.c_str(), d.version.c_str(), d.library.c_str(),
                    d.id.c_str());
        return result;
    }
    packages();
    keeping(root);
    crashes(root);
    std::filesystem::remove_all(root, ec);
    ZTEST_END();
}
