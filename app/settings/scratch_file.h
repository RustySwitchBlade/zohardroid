/* Whole files in memory, and files of our own for a moment: for what the player chooses in the system's dialogs, which
 * on Android are documents and not paths (zp_is_document), and for what is unpacked. */
#ifndef ZOHAR_APP_SCRATCH_FILE_H
#define ZOHAR_APP_SCRATCH_FILE_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

std::filesystem::path path_of_utf8(const std::string &utf8);

/* The rest of an open file, which is closed. False when it cannot be read whole or is larger than largest. */
bool read_whole(std::FILE *f, size_t largest, std::vector<uint8_t> *out);
/* Writes to an open file and closes it. */
bool write_whole(std::FILE *f, const std::vector<uint8_t> &bytes);

/* A path for a new file, which is deleted with this. */
class ScratchFile {
  public:
    explicit ScratchFile(const char *extension);
    ~ScratchFile();
    ScratchFile(const ScratchFile &) = delete;
    ScratchFile &operator=(const ScratchFile &) = delete;
    /* The file is there only after this, or after something else has written it. It must be a new one. */
    bool fill(const std::vector<uint8_t> &bytes) const;
    std::string path;
};

/* A chosen path or document whole. Z_OK, Z_ERROR_IO when it cannot be read or is too large, and Z_ERROR_RANGE when
 * there is no room for the copy of a document. */
int read_chosen(const std::string &chosen, size_t largest, std::vector<uint8_t> *out);

#endif
