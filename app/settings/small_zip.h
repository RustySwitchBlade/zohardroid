/* A small .zip in memory, for a backup of the saves (save_files.h) and for a graphics driver (driver_package.h). Every
 * file is written whole, with the time 0, packed when that makes it smaller. The reader takes the plain kinds that
 * other programs write (stored and deflated, no encryption, no parts, below 4 GB), checks each size against the bytes
 * that are there and each file against its CRC-32, and hands out names as words only: nothing is ever written to a
 * place that a name gives. */
#ifndef ZOHAR_APP_SMALL_ZIP_H
#define ZOHAR_APP_SMALL_ZIP_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct SmallZipFile {
    std::string name;
    std::vector<uint8_t> bytes;
};

/* The .zip of these files. Empty when one of them does not fit the format. */
std::vector<uint8_t> small_zip_write(const std::vector<SmallZipFile> &files);

/* Whether the bytes begin like a .zip. */
bool small_zip_is(const std::vector<uint8_t> &bytes);

/* Goes over the files of a .zip that wanted takes by name, at most the first most_files of them. They are unpacked, up
 * to largest bytes each and to total bytes together, and given to visit, or null in place of the bytes when the file is
 * damaged, beyond a limit or of an unknown kind. False when the bytes are no whole .zip. */
bool small_zip_read(const std::vector<uint8_t> &bytes, size_t largest, size_t total, size_t most_files,
                    const std::function<bool(const std::string &name)> &wanted,
                    const std::function<void(const std::string &name, const std::vector<uint8_t> *content)> &visit);

#endif
