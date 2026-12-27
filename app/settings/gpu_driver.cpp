#include "gpu_driver.h"

#include "driver_package.h"

#include "zohar/zlog.h"
#include "zohar/zp.h"
#include "zohar/zr_driver.h"

#include <xxhash.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>

struct GpuDriverRun {
    std::string folder;
    GpuDriver driver;
    ZTrial *notes = nullptr;
    ZTrial *making = nullptr; /* of the device: closed once it is there */
    int log = 0;
    uint64_t since_ns = 0; /* the first turn, 0 before it */
    bool over = false;
};

namespace {

const char kChosen[] = "chosen.txt", kNotes[] = "driver.steps", kMaking[] = "device.steps", kStarts[] = "start.steps";
/* The start under way, and a step that is only ever marked as passed: the driver has worked at least once. */
const char kStart[] = "start", kWorked[] = "worked", kDevice[] = "device";
constexpr uint64_t kGoodAfterNs = 10000000000ull;

bool write_file(const std::string &path, const void *data, size_t size) {
    std::FILE *f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    bool ok = std::fwrite(data, 1, size, f) == size;
    ok = std::fflush(f) == 0 && ok;
    return std::fclose(f) == 0 && ok;
}

/* The id names a folder below ours: 16 digits of the package's hash and nothing else. */
bool is_id(const std::string &id) {
    return id.size() == 16 && id.find_first_not_of("0123456789abcdef") == std::string::npos;
}

void close(GpuDriverRun *run) {
    ztrial_close(run->notes);
    ztrial_close(run->making);
    delete run;
}

void passed(GpuDriverRun *run) {
    if (run->over)
        return;
    run->over = true;
    gpu_driver_made(run); /* in case nobody said so */
    ztrial_passed(run->notes, kStart, 1);
    ztrial_passed(run->notes, kWorked, 1);
}

} // namespace

std::string gpu_driver_folder() {
#if defined(__ANDROID__) && defined(__aarch64__)
    char folder[1024];
    if (zp_private_path(folder, sizeof(folder)))
        return std::string(folder) + "driver/";
#endif
    return "";
}

bool gpu_driver_possible(const char *adapter) {
    if (gpu_driver_folder().empty())
        return false;
    const char *any = std::getenv("ZOHAR_DRIVER_ANY");
    return (any && any[0] == '1') || (adapter && std::strstr(adapter, "Adreno"));
}

bool gpu_driver_chosen(const std::string &folder, GpuDriver *out) {
    *out = {};
    std::FILE *f = folder.empty() ? nullptr : std::fopen((folder + kChosen).c_str(), "rb");
    if (!f)
        return false;
    std::string *const fields[] = {&out->id, &out->library, &out->name, &out->version};
    bool whole = true;
    for (std::string *field : fields) {
        char line[512];
        whole = whole && std::fgets(line, sizeof(line), f) && std::strchr(line, '\n');
        if (whole)
            field->assign(line, std::strchr(line, '\n'));
    }
    std::fclose(f);
    std::error_code ec;
    whole = whole && is_id(out->id) && !out->library.empty() && out->library.find('/') == std::string::npos &&
            std::filesystem::is_regular_file(folder + out->id + "/" + out->library, ec);
    if (!whole)
        *out = {};
    return whole;
}

int gpu_driver_install(const std::string &folder, const std::vector<uint8_t> &package, int api, GpuDriver *out) {
    *out = {};
    DriverPackage read;
    switch (driver_package_read(package, &read)) {
    case DRIVER_PACKAGE_OK: break;
    case DRIVER_PACKAGE_CHIP: return GPU_DRIVER_CHIP;
    case DRIVER_PACKAGE_DAMAGED: return GPU_DRIVER_DAMAGED;
    default: return GPU_DRIVER_NO_PACKAGE;
    }
    if (read.min_api > api)
        return GPU_DRIVER_TOO_NEW;
    if (folder.empty())
        return GPU_DRIVER_NOT_WRITTEN;
    char id[17];
    std::snprintf(id, sizeof(id), "%016llx",
                  static_cast<unsigned long long>(XXH3_64bits(package.data(), package.size())));
    std::error_code ec;
    /* Whole under another name first: a folder with the driver's id has all of it. */
    const std::string fresh = folder + "new", place = folder + id;
    std::filesystem::remove_all(fresh, ec);
    std::filesystem::create_directories(fresh, ec);
    bool ok = !ec;
    for (const SmallZipFile &file : read.files) {
        const std::string path = fresh + "/" + file.name;
        ok = ok && write_file(path, file.bytes.data(), file.bytes.size());
        /* Nothing changes a library after it was checked. */
        if (ok)
            std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec,
                                         ec);
    }
    GpuDriver before;
    const bool had = gpu_driver_chosen(folder, &before);
    if (ok && !(had && before.id == id)) {
        std::filesystem::remove_all(place, ec);
        std::filesystem::rename(fresh, place, ec);
        ok = !ec;
    }
    const std::string text = std::string(id) + "\n" + read.library + "\n" + read.name + "\n" + read.version + "\n";
    const std::string chosen = folder + kChosen;
    ok = ok && write_file(chosen + ".tmp", text.data(), text.size());
    if (ok) {
        std::filesystem::rename(chosen + ".tmp", chosen, ec);
        ok = !ec;
    }
    std::filesystem::remove_all(fresh, ec);
    if (!ok) {
        std::filesystem::remove(chosen + ".tmp", ec);
        if (!(had && before.id == id))
            std::filesystem::remove_all(place, ec);
        return GPU_DRIVER_NOT_WRITTEN;
    }
    /* What it did before counts no more: the player wants to try it (again). */
    for (const char *notes : {kNotes, kMaking, kStarts})
        std::filesystem::remove(folder + notes, ec);
    if (had && before.id != id)
        std::filesystem::remove_all(folder + before.id, ec);
    return gpu_driver_chosen(folder, out) ? GPU_DRIVER_OK : GPU_DRIVER_NOT_WRITTEN;
}

void gpu_driver_remove(const std::string &folder) {
    std::error_code ec;
    if (!folder.empty())
        std::filesystem::remove_all(folder, ec);
}

GpuDriverRun *gpu_driver_begin(const std::string &folder, const ZTrialEnd &last, int log, std::string *gave_up) {
    gave_up->clear();
    zr_driver_use(nullptr, nullptr);
    GpuDriver driver;
    if (!gpu_driver_chosen(folder, &driver))
        return nullptr;
    GpuDriverRun *run = new GpuDriverRun();
    run->folder = folder;
    run->driver = driver;
    run->log = log;
    run->notes = ztrial_open(folder + kNotes, driver.id, last);
    const int crashes = ztrial_crashes(run->notes, kStart);
    /* Making the device takes a moment. A start that ended in it, closed by the player or anybody else, is taken for
     * one that nobody can explain: two in a row count as a crash (ztrial.h). */
    ZTrialEnd unknown = last;
    if (unknown.how == ZTRIAL_END_OTHER)
        unknown.how = ZTRIAL_END_UNKNOWN;
    run->making = ztrial_open(folder + kMaking, driver.id, unknown);
    if (crashes >= (ztrial_has_passed(run->notes, kWorked, 1) ? 2 : 1) || ztrial_crashes(run->making, kDevice) > 1 ||
        (ztrial_crashes(run->making, kDevice) > 0 && last.how != ZTRIAL_END_CRASH)) {
        zlog_write(log, ZLOG_WARN,
                   "the graphics driver %s (%s) crashed or hung at the start: the phone's own is used again",
                   driver.name.c_str(), driver.version.c_str());
        *gave_up = driver.name;
        close(run);
        gpu_driver_remove(folder);
        return nullptr;
    }
    if (!ztrial_begin(run->notes, kStart) || !ztrial_begin(run->making, kDevice)) {
        zlog_write(log, ZLOG_ERROR, "the graphics driver %s is not used: no note can be written that it is tried",
                   driver.name.c_str());
        close(run);
        return nullptr;
    }
    zlog_write(log, ZLOG_INFO, "the player's graphics driver: %s (%s), %s", driver.name.c_str(), driver.version.c_str(),
               driver.library.c_str());
    zr_driver_use((folder + driver.id + "/").c_str(), driver.library.c_str());
    return run;
}

std::string gpu_driver_failed(GpuDriverRun *run) {
    if (!run)
        return "";
    const std::string name = run->driver.name;
    zlog_write(run->log, ZLOG_WARN, "the graphics driver %s does not work here: the phone's own is used again",
               name.c_str());
    zr_driver_use(nullptr, nullptr);
    const std::string folder = run->folder;
    close(run);
    gpu_driver_remove(folder);
    return name;
}

void gpu_driver_made(GpuDriverRun *run) {
    if (!run || !run->making)
        return;
    ztrial_passed(run->making, kDevice, 1);
    ztrial_close(run->making);
    run->making = nullptr;
}

std::string gpu_driver_start_notes(const GpuDriverRun *run) {
    return run->folder + kStarts;
}

void gpu_driver_turn(GpuDriverRun *run, uint64_t now_ns) {
    if (!run || run->over)
        return;
    if (run->since_ns == 0)
        run->since_ns = now_ns;
    if (now_ns - run->since_ns >= kGoodAfterNs)
        passed(run);
}

void gpu_driver_end(GpuDriverRun *run) {
    if (!run)
        return;
    passed(run);
    close(run);
}
