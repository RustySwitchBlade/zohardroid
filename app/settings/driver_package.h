/* A graphics driver as its makers pass it on for Android programs (ADPKG, tools/ADPKG.md of libadrenotools): a .zip
 * with meta.json, which names the driver and its main library, and the libraries beside it. Everything is checked here
 * before a byte of it is written: the package comes from anywhere, and its libraries are run. */
#ifndef ZOHAR_APP_DRIVER_PACKAGE_H
#define ZOHAR_APP_DRIVER_PACKAGE_H

#include "small_zip.h"

#include <cstdint>
#include <string>
#include <vector>

struct DriverPackage {
    std::string name, version, author; /* as the maker wrote them, one line each, cut to a sensible length */
    std::string library;               /* the main library, a plain file name */
    int min_api = 0;                   /* the Android version it needs, as the system counts them */
    std::vector<SmallZipFile> files;   /* the libraries, by plain file names */
};

enum DriverPackageResult {
    DRIVER_PACKAGE_OK = 0,
    DRIVER_PACKAGE_NO_ZIP,  /* no .zip, or a damaged one */
    DRIVER_PACKAGE_UNKNOWN, /* a .zip without a driver, or not as they are described */
    DRIVER_PACKAGE_CHIP,    /* its libraries are for another kind of processor */
    DRIVER_PACKAGE_DAMAGED  /* one of its files cannot be unpacked */
};

int driver_package_read(const std::vector<uint8_t> &zip, DriverPackage *out);

#endif
