#include "scratch_file.h"

#include "zohar/zp.h"

#include <system_error>

std::filesystem::path path_of_utf8(const std::string &utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

bool read_whole(std::FILE *f, size_t largest, std::vector<uint8_t> *out) {
    out->clear();
    if (!f)
        return false;
    std::vector<uint8_t> part(size_t{1} << 18);
    size_t got;
    while ((got = std::fread(part.data(), 1, part.size(), f)) > 0 && out->size() <= largest)
        out->insert(out->end(), part.begin(), part.begin() + static_cast<std::ptrdiff_t>(got));
    const bool ok = !std::ferror(f) && out->size() <= largest;
    std::fclose(f);
    return ok;
}

bool write_whole(std::FILE *f, const std::vector<uint8_t> &bytes) {
    if (!f)
        return false;
    bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    ok = std::fflush(f) == 0 && ok;
    return std::fclose(f) == 0 && ok;
}

ScratchFile::ScratchFile(const char *extension) {
    static int number = 0;
#if defined(__ANDROID__)
    /* The system has no folder for temporary files that an app may write to. */
    char folder[1024] = "";
    zp_path(ZP_PATH_CACHE, folder, sizeof(folder));
#else
    std::error_code none;
    const std::u8string system = (std::filesystem::temp_directory_path(none) / "").u8string();
    const std::string folder(system.begin(), system.end());
#endif
    path = std::string(folder) + "zohar-scratch-" + std::to_string(zp_time_ns()) + "-" + std::to_string(number++) +
           extension;
}

ScratchFile::~ScratchFile() {
    std::error_code ec;
    std::filesystem::remove(path_of_utf8(path), ec);
}

bool ScratchFile::fill(const std::vector<uint8_t> &bytes) const {
    return write_whole(std::fopen(path.c_str(), "wbx"), bytes);
}

int read_chosen(const std::string &chosen, size_t largest, std::vector<uint8_t> *out) {
    out->clear();
    if (!zp_is_document(chosen.c_str()))
        return read_whole(std::fopen(chosen.c_str(), "rb"), largest, out) ? Z_OK : Z_ERROR_IO;
    const ScratchFile copy(".tmp");
    const int copied = zp_copy_from_document(chosen.c_str(), copy.path.c_str());
    if (copied != Z_OK)
        return copied;
    return read_whole(std::fopen(copy.path.c_str(), "rb"), largest, out) ? Z_OK : Z_ERROR_IO;
}
