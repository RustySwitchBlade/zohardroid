#include "zr_vk_driver.h"

#include "zohar/zr_driver.h"

#if defined(__ANDROID__) && defined(__aarch64__)

#include "zohar/zlog.h"
#include "zohar/zp.h"

#include <dlfcn.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace {

/* adrenotools_open_libvulkan of libadrenotools (include/adrenotools/driver.h) and its feature flag for a driver. */
using OpenVulkan = void *(*)(int mode, int features, const char *temporary, const char *hooks,
                             const char *driver_folder, const char *driver, const char *redirect, void **mapping);
constexpr int kCustomDriver = 1 << 0;

std::string g_folder, g_library;
void *g_vulkan = nullptr;
bool g_opened = false;

int log_channel() {
    static const int channel = zlog_channel("gpu");
    return channel;
}

void *open_vulkan() {
    /* The two libraries that the system's Vulkan library finds before the system's own: real files, which the package
     * has among the program's files (android/build.sh). */
    char program[1024];
    if (zp_path(ZP_PATH_EXECUTABLE, program, sizeof(program)) != Z_OK)
        return nullptr;
    const std::string hooks = std::string(program) + "driver/";
    void *tools = dlopen("libzohar-driver.so", RTLD_NOW | RTLD_LOCAL);
    const OpenVulkan open = tools ? reinterpret_cast<OpenVulkan>(dlsym(tools, "adrenotools_open_libvulkan")) : nullptr;
    if (!open) {
        const char *why = dlerror();
        zlog_write(log_channel(), ZLOG_ERROR, "the loader for another graphics driver is missing: %s", why ? why : "");
        return nullptr;
    }
    void *vulkan = open(RTLD_NOW | RTLD_LOCAL, kCustomDriver, nullptr, hooks.c_str(), g_folder.c_str(),
                        g_library.c_str(), nullptr, nullptr);
    if (!vulkan)
        zlog_write(log_channel(), ZLOG_ERROR, "the graphics driver %s cannot be loaded on this phone",
                   g_library.c_str());
    return vulkan;
}

} // namespace

void *zr_vk_driver::library() {
    if (g_library.empty())
        return nullptr;
    if (!g_opened) {
        g_opened = true;
        g_vulkan = open_vulkan();
    }
    return g_vulkan;
}

void zr_driver_use(const char *folder, const char *library) {
    g_folder = folder && library ? folder : "";
    g_library = folder && library ? library : "";
    if (!g_folder.empty() && g_folder.back() != '/')
        g_folder += '/';
    /* An opened library stays: the driver's threads may still be in it. */
    g_vulkan = nullptr;
    g_opened = false;
}

bool zr_driver_loaded(void) {
    if (g_library.empty())
        return false;
    std::FILE *f = std::fopen("/proc/self/maps", "r");
    if (!f)
        return false;
    /* By the last folder of the path and the name: the way to it can be written in several ways (/data/data,
     * /data/user/0, or below /mnt/expand for a program that was moved to a memory card). */
    const size_t end = g_folder.find_last_not_of('/');
    const size_t start = end == std::string::npos ? end : g_folder.rfind('/', end);
    const std::string name = (start == std::string::npos ? "/" : g_folder.substr(start)) + g_library;
    char line[2048];
    bool found = false;
    while (!found && std::fgets(line, sizeof(line), f)) {
        const char *at = std::strstr(line, name.c_str());
        found = at && (at[name.size()] == '\n' || at[name.size()] == 0);
    }
    std::fclose(f);
    return found;
}

#else

void *zr_vk_driver::library() {
    return nullptr;
}

void zr_driver_use(const char *, const char *) {}

bool zr_driver_loaded(void) {
    return false;
}

#endif
