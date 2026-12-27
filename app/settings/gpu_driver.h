/* The graphics driver of the player's choice (Android, zohar/zr_driver.h): where it is kept, and what happens when it
 * does not work. The player chooses a package (driver_package.h) in the launcher, which itself always runs on the
 * phone's own driver: so there is a way back from any driver. A game that crashes while it starts with the chosen one
 * goes on without it at its next start, and so does one that twice in a row did not get past making the graphics
 * device, however it ended: a driver that hangs there is closed by the player. On Android 10, which does not say how a
 * program ended, a crash counts only when it happens twice in a row. */
#ifndef ZOHAR_APP_GPU_DRIVER_H
#define ZOHAR_APP_GPU_DRIVER_H

#include "zohar/ztrial.h"

#include <cstdint>
#include <string>
#include <vector>

struct GpuDriver {
    std::string id;      /* its folder, by the package's content */
    std::string library; /* the main library */
    std::string name, version;
};

/* The folder of the drivers in the program's private storage, with a slash at its end. Empty where there are none:
 * every system but Android on arm64. */
std::string gpu_driver_folder();
/* Whether another driver can be chosen on a phone with this graphics chip, by the adapter's name. ZOHAR_DRIVER_ANY=1
 * allows every chip, for tests. */
bool gpu_driver_possible(const char *adapter);

/* The chosen driver. False for the phone's own. */
bool gpu_driver_chosen(const std::string &folder, GpuDriver *out);
enum GpuDriverResult {
    GPU_DRIVER_OK = 0,
    GPU_DRIVER_NO_PACKAGE, /* the file is no driver package */
    GPU_DRIVER_DAMAGED,
    GPU_DRIVER_CHIP,    /* for another kind of processor */
    GPU_DRIVER_TOO_NEW, /* it needs a newer Android */
    GPU_DRIVER_NOT_WRITTEN
};
/* Takes the driver of a package and chooses it, in place of the one before. api: the Android version of the phone.
 * With any other result everything stays as it was. */
int gpu_driver_install(const std::string &folder, const std::vector<uint8_t> &package, int api, GpuDriver *out);
/* Back to the phone's own. Deletes the other one. */
void gpu_driver_remove(const std::string &folder);

/* A game's start with the chosen driver. */
struct GpuDriverRun;
/* Before the graphics device is made: chooses the driver for it, unless it crashed at the last start (or the last two,
 * once it has worked). Then it is given up for good, and *gave_up gets its name. Null without a driver, and when the
 * note of the start cannot be written: without it a crash would be repeated at every start. */
GpuDriverRun *gpu_driver_begin(const std::string &folder, const ZTrialEnd &last, int log, std::string *gave_up);
/* No device could be made with it: the devices from now on have the phone's own, and the driver is given up. Returns
 * its name. Ends the run. */
std::string gpu_driver_failed(GpuDriverRun *run);
/* The device is there, made with the driver. */
void gpu_driver_made(GpuDriverRun *run);
/* The file for the notes of start_guard.h with this driver: they go with it, and are begun anew when it is chosen. */
std::string gpu_driver_start_notes(const GpuDriverRun *run);
/* Once a turn while the game runs, as start_guard_turn: ten seconds in, the driver has worked. */
void gpu_driver_turn(GpuDriverRun *run, uint64_t now_ns);
/* The session ends in order. Frees it. */
void gpu_driver_end(GpuDriverRun *run);

#endif
