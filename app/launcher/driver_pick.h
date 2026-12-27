/* The choice of another graphics driver from the Graphics settings of the launcher (gpu_driver.h): the dialog and the
 * system's file chooser. Not over a game, whose device is made already. */
#ifndef ZOHAR_APP_DRIVER_PICK_H
#define ZOHAR_APP_DRIVER_PICK_H

#include "launcher_home.h"

#include "zohar/zp.h"

#include <mutex>
#include <string>

enum DriverStage { DRIVER_IDLE = 0, DRIVER_ASK, DRIVER_RESULT };

/* The system dialog's callback may run on another thread, and after the launcher has gone. */
struct DriverFile {
    std::mutex mutex;
    bool open = false, ready = false;
    std::string path; /* empty when cancelled */
};

struct DriverPick {
    DriverStage stage = DRIVER_IDLE;
    std::string message;
    bool good = false;
    DriverFile *file = new DriverFile;

    DriverPick() = default;
    DriverPick(const DriverPick &) = delete;
    DriverPick &operator=(const DriverPick &) = delete;
    ~DriverPick();
};

/* Asks what to do, for SETTINGS_LINK_DRIVER. Returns false for another link. */
bool driver_pick_open(DriverPick *d, int link);
/* The dialog to show, if there is one. */
bool driver_pick_dialog(const DriverPick *d, HomeDialog *dialog);
/* The player's answer. Returns true when the settings page has changed. */
bool driver_pick_answer(DriverPick *d, int choice, ZpWindow *window);
/* Every frame: takes the chosen file. Returns true when the settings page has changed. */
bool driver_pick_poll(DriverPick *d);

#endif
