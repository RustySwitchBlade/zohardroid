#include "driver_pick.h"

#include "gpu_driver.h"
#include "scratch_file.h"
#include "settings_rows.h"
#include "ui_strings.h"

#if defined(__ANDROID__)
#include <android/api-level.h>
#endif

#include <vector>

namespace {

enum DriverButton { DRIVER_BUTTON_FILE = 1, DRIVER_BUTTON_OWN, DRIVER_BUTTON_CLOSE };

/* The largest package that is read: the makers' own drivers have about 60 MB packed. */
const size_t kLargestPackage = size_t{200} << 20;

int android_version() {
#if defined(__ANDROID__)
    return android_get_device_api_level();
#else
    return 0;
#endif
}

void file_chosen(void *user, const char *path) {
    DriverFile *file = static_cast<DriverFile *>(user);
    std::lock_guard<std::mutex> lock(file->mutex);
    file->path = path ? path : "";
    file->ready = true;
}

const char *problem(int result) {
    return result == GPU_DRIVER_CHIP          ? "launcher.driver.chip"
           : result == GPU_DRIVER_DAMAGED     ? "launcher.driver.damaged"
           : result == GPU_DRIVER_TOO_NEW     ? "launcher.driver.too_new"
           : result == GPU_DRIVER_NOT_WRITTEN ? "launcher.driver.not_written"
                                              : "launcher.driver.no_package";
}

} // namespace

DriverPick::~DriverPick() {
    bool open = false;
    {
        std::lock_guard<std::mutex> lock(file->mutex);
        open = file->open;
    }
    if (!open)
        delete file;
}

bool driver_pick_open(DriverPick *d, int link) {
    if (link != SETTINGS_LINK_DRIVER)
        return false;
    std::lock_guard<std::mutex> lock(d->file->mutex);
    if (!d->file->open)
        d->stage = DRIVER_ASK;
    return true;
}

bool driver_pick_dialog(const DriverPick *d, HomeDialog *dialog) {
    if (d->stage == DRIVER_IDLE)
        return false;
    dialog->title = ui_text("launcher.driver.title");
    if (d->stage == DRIVER_RESULT) {
        dialog->message = d->message;
        dialog->message_good = d->good;
        dialog->buttons = {{DRIVER_BUTTON_CLOSE, ui_text("launcher.setup.close")}};
        return true;
    }
    dialog->text = ui_text("launcher.driver.text");
    dialog->buttons = {{DRIVER_BUTTON_FILE, ui_text("launcher.setup.choose_file")}};
    GpuDriver driver;
    if (gpu_driver_chosen(gpu_driver_folder(), &driver))
        dialog->buttons.push_back({DRIVER_BUTTON_OWN, ui_text("launcher.driver.use_own")});
    dialog->buttons.push_back({DRIVER_BUTTON_CLOSE, ui_text("launcher.setup.close")});
    return true;
}

bool driver_pick_answer(DriverPick *d, int choice, ZpWindow *window) {
    switch (choice) {
    case HOME_DIALOG_NONE: return false;
    case DRIVER_BUTTON_FILE: {
        d->stage = DRIVER_IDLE;
        {
            std::lock_guard<std::mutex> lock(d->file->mutex);
            if (d->file->open)
                return false;
            d->file->open = true;
            d->file->ready = false;
        }
        zp_open_file_dialog(window, ui_text("launcher.driver.title"), file_chosen, d->file);
        return false;
    }
    case DRIVER_BUTTON_OWN:
        gpu_driver_remove(gpu_driver_folder());
        d->message = ui_text("launcher.driver.own_again");
        d->good = true;
        d->stage = DRIVER_RESULT;
        return true;
    default: d->stage = DRIVER_IDLE; return false;
    }
}

bool driver_pick_poll(DriverPick *d) {
    std::string path;
    {
        std::lock_guard<std::mutex> lock(d->file->mutex);
        if (!d->file->ready)
            return false;
        d->file->ready = d->file->open = false;
        path.swap(d->file->path);
    }
    if (path.empty())
        return false;
    std::vector<uint8_t> package;
    GpuDriver driver;
    const int copied = read_chosen(path, kLargestPackage, &package);
    const int result = copied == Z_OK ? gpu_driver_install(gpu_driver_folder(), package, android_version(), &driver)
                       : copied == Z_ERROR_RANGE ? static_cast<int>(GPU_DRIVER_NOT_WRITTEN)
                                                 : static_cast<int>(GPU_DRIVER_DAMAGED);
    d->good = result == GPU_DRIVER_OK;
    d->message = d->good ? ui_format("launcher.driver.chosen", {driver.name}) : std::string(ui_text(problem(result)));
    d->stage = DRIVER_RESULT;
    return d->good;
}
