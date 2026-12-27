/* Another graphics driver than the phone's (Android, arm64). Such a driver is a library that the player brings, for one
 * family of graphics chips: Turnip for Adreno. It is loaded into this program alone, in place of the one that the
 * system's Vulkan library would load, by the pinned libadrenotools. That library changes what the system's linker lets
 * a program load, so it stands in a file of its own (libzohar-driver.so), which nothing touches before a driver was
 * chosen. Elsewhere nothing here does anything. */
#ifndef ZOHAR_ZR_DRIVER_H
#define ZOHAR_ZR_DRIVER_H

#include "zohar/zbase.h"

ZOHAR_EXTERN_C_BEGIN

/* The driver for every graphics device made after this call: the library in folder, both in the program's private
 * storage, where the system lets it be run. Null for the phone's own. Before zr_context_create, on one thread. */
void zr_driver_use(const char *folder, const char *library);
/* Whether the chosen driver is loaded in this process, which it is only once a device was asked for. When it is not,
 * the system has gone on with its own. */
bool zr_driver_loaded(void);

ZOHAR_EXTERN_C_END

#endif
