#include "zr_kept.h"
#include "zr_vk_cache.h"
#include "zr_vk_driver.h"

#include "zohar/zlog.h"
#include "zohar/zp.h"
#include "zohar/zr_phone.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>
#include <xxhash.h>

#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <vector>

/* The linker's names for the function that --wrap=dlsym replaces. */
extern "C" void *__real_dlsym(void *handle, const char *name);
extern "C" void *__wrap_dlsym(void *handle, const char *name);

namespace {

using Clock = std::chrono::steady_clock;

/* While pipelines are being built the file is written this often: a start that is ended halfway keeps most of
 * what it built. */
constexpr auto kSaveEvery = std::chrono::seconds(20);
constexpr auto kLookEvery = std::chrono::seconds(2);
/* What older versions of the shaders left behind stays in the file. From this size on it is begun anew. */
constexpr uint64_t kLargestFile = 192ull << 20;
/* A start with a loaded file counts as a good one once the device has lived this long or ended in order. After so
 * many starts in a row that did not, the file is suspected and thrown away. */
constexpr auto kGoodAfter = std::chrono::seconds(20);
constexpr int kBadStarts = 2;

/* What the driver must have in common with the one that wrote the file. The driver checks its own header in the
 * data too; not every one is known to survive data that is cut short. */
struct FileHeader {
    char magic[8];
    uint32_t vendor, device, driver, api;
    uint8_t uuid[VK_UUID_SIZE];
    uint64_t size, checksum;
};
const char kMagic[8] = {'Z', 'V', 'K', 'C', 'A', 'C', 'H', '1'};

struct Cache {
    VkDevice device = VK_NULL_HANDLE;
    VkPipelineCache handle = VK_NULL_HANDLE;
    PFN_vkGetPipelineCacheData get_data = nullptr;
    PFN_vkDestroyPipelineCache destroy = nullptr;
    FileHeader header = {};
    std::string path;                 /* empty: nothing is written */
    std::atomic<uint64_t> made{0};    /* pipelines built with the cache */
    std::atomic<uint64_t> made_ns{0}; /* the time the driver took for them, summed over the threads */
    uint64_t saved_size = 0;          /* of the data in the file */
    std::thread saver;
    std::mutex mutex;
    std::condition_variable wake, done;
    bool stop = false, marked = false; /* marked: the file is on trial (kGoodAfter) */
    bool good = false;                 /* it has passed: the program left the front or ended in order */
    uint64_t asked = 0, answered = 0;  /* saves asked for with save_soon and save_now */
};

std::mutex g_mutex; /* making and ending a device, and g_name */
std::string g_name = "game";
std::atomic<Cache *> g_cache{nullptr};

std::atomic<PFN_vkGetInstanceProcAddr> g_instance_proc{nullptr};
std::atomic<PFN_vkGetDeviceProcAddr> g_device_proc{nullptr};
std::atomic<VkInstance> g_instance{VK_NULL_HANDLE};
std::atomic<PFN_vkCreateDevice> g_create_device{nullptr};
std::atomic<PFN_vkDestroyDevice> g_destroy_device{nullptr};
std::atomic<PFN_vkCreateGraphicsPipelines> g_graphics{nullptr};
std::atomic<PFN_vkCreateComputePipelines> g_compute{nullptr};
std::atomic<PFN_vkResetCommandPool> g_reset_pool{nullptr};
std::atomic<PFN_vkCreateFramebuffer> g_create_framebuffer{nullptr};
std::atomic<PFN_vkDestroyFramebuffer> g_destroy_framebuffer{nullptr};
std::atomic<PFN_vkCreateImage> g_create_image{nullptr};
std::atomic<PFN_vkCreateImageView> g_create_view{nullptr};
std::atomic<PFN_vkDestroyImageView> g_destroy_view{nullptr};
std::atomic<PFN_vkDestroyRenderPass> g_destroy_render_pass{nullptr};
std::atomic<PFN_vkGetSwapchainImagesKHR> g_window_images{nullptr};
std::atomic<PFN_vkCreateSwapchainKHR> g_create_swapchain{nullptr};
std::atomic<PFN_vkDestroySwapchainKHR> g_destroy_swapchain{nullptr};

int log_channel() {
    static const int channel = zlog_channel("gpu");
    return channel;
}

/* Holds the number of starts in a row with this file that have not come to a good end yet. */
std::string mark_path(const std::string &path) {
    return path + ".trial";
}

int read_mark(const std::string &path) {
    int starts = 0;
    if (std::FILE *f = std::fopen(mark_path(path).c_str(), "rb")) {
        if (std::fscanf(f, "%d", &starts) != 1)
            starts = 0;
        std::fclose(f);
    }
    return starts;
}

bool write_mark(const std::string &path, int starts) {
    std::FILE *f = std::fopen(mark_path(path).c_str(), "wb");
    if (!f)
        return false;
    std::fprintf(f, "%d", starts);
    return std::fclose(f) == 0;
}

void remove_file(const std::string &path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

/* The file's data when it belongs to this driver and is whole, else nothing. */
std::vector<uint8_t> read_cache(const std::string &path, const FileHeader &wanted) {
    std::vector<uint8_t> data;
    std::FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return data;
    FileHeader h = {};
    const char *why = nullptr;
    if (std::fread(&h, sizeof(h), 1, f) != 1 || std::memcmp(h.magic, kMagic, sizeof(kMagic)) != 0)
        why = "it is not one of this program";
    else if (h.vendor != wanted.vendor || h.device != wanted.device || h.driver != wanted.driver ||
             h.api != wanted.api || std::memcmp(h.uuid, wanted.uuid, sizeof(h.uuid)) != 0)
        why = "the graphics driver is another one now";
    else if (h.size == 0 || h.size > kLargestFile)
        why = "it has grown too large";
    if (!why) {
        data.resize(static_cast<size_t>(h.size));
        if (std::fread(data.data(), 1, data.size(), f) != data.size() ||
            XXH3_64bits(data.data(), data.size()) != h.checksum)
            why = "it is damaged";
    }
    std::fclose(f);
    if (why) {
        zlog_write(log_channel(), ZLOG_INFO, "saved shaders: the file is thrown away, %s", why);
        data.clear();
        remove_file(path);
    }
    return data;
}

/* Writes what the cache holds, unless the file has it all. False when that failed and is worth another try. On the
 * saver's thread. */
bool save(Cache &c) {
    const auto start = Clock::now();
    std::vector<uint8_t> data;
    VkResult result = VK_INCOMPLETE;
    for (int attempt = 0; attempt < 4 && result == VK_INCOMPLETE; attempt++) {
        size_t size = 0;
        if (c.get_data(c.device, c.handle, &size, nullptr) != VK_SUCCESS || size == 0)
            return false;
        if (size == c.saved_size)
            return true;
        data.resize(size + (size >> 4)); /* others go on building meanwhile */
        size = data.size();
        result = c.get_data(c.device, c.handle, &size, data.data());
        data.resize(size);
    }
    if (result != VK_SUCCESS || data.empty())
        return false;
    if (data.size() > kLargestFile) {
        /* The next start begins a new file, with what it needs and nothing older. */
        remove_file(c.path);
        zlog_write(log_channel(), ZLOG_INFO, "saved shaders: %.1f MiB are too many, the next start begins anew",
                   static_cast<double>(data.size()) / 1048576.0);
        c.saved_size = data.size();
        return true;
    }
    FileHeader h = c.header;
    h.size = data.size();
    h.checksum = XXH3_64bits(data.data(), data.size());
    const std::string next = c.path + ".new";
    std::FILE *f = std::fopen(next.c_str(), "wb");
    bool ok = f != nullptr;
    if (f) {
        ok = std::fwrite(&h, sizeof(h), 1, f) == 1 && std::fwrite(data.data(), 1, data.size(), f) == data.size();
        ok = std::fclose(f) == 0 && ok;
    }
    std::error_code ec;
    if (ok)
        std::filesystem::rename(next, c.path, ec);
    if (!ok || ec) {
        remove_file(next);
        zlog_write(log_channel(), ZLOG_WARN, "saved shaders: %s cannot be written", c.path.c_str());
        return false;
    }
    c.saved_size = data.size();
    zlog_write(log_channel(), ZLOG_INFO, "saved shaders: %.1f MiB written, %.0f ms",
               static_cast<double>(data.size()) / 1048576.0,
               std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    return true;
}

void end_trial(Cache &c) {
    if (!c.marked)
        return;
    c.marked = false;
    remove_file(mark_path(c.path));
}

void saver_main(Cache *c) {
    zp_thread_set_name("shader saver");
    setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10);
    const auto start = Clock::now();
    auto last = start;
    uint64_t seen = 0;
    std::unique_lock<std::mutex> lock(c->mutex);
    for (;;) {
        c->wake.wait_for(lock, kLookEvery, [c]() { return c->stop || c->asked != c->answered; });
        const bool stop = c->stop;
        const uint64_t asked = c->asked;
        const bool wanted = stop || asked != c->answered;
        const bool good = stop || c->good;
        lock.unlock();
        if (good || Clock::now() - start >= kGoodAfter)
            end_trial(*c);
        const uint64_t made = c->made.load(std::memory_order_relaxed);
        if (made != seen && (wanted || Clock::now() - last >= kSaveEvery)) {
            zlog_write(log_channel(), ZLOG_INFO, "saved shaders: %llu pipelines made so far, %.1f s of the driver's time",
                       static_cast<unsigned long long>(made),
                       static_cast<double>(c->made_ns.load(std::memory_order_relaxed)) / 1e9);
            if (save(*c))
                seen = made;
            last = Clock::now();
        }
        lock.lock();
        c->answered = asked;
        c->done.notify_all();
        if (stop)
            return;
    }
}

/* Whether the driver cannot be given back what it compiled. PowerVR's for the Rogue chips takes the data, and then the
 * programs do other things than they did (seen on a GE8300 with driver 1.11, Umidigi A3S, at every start but the
 * first): letters as brown blocks, areas black or as noise, a crash in the driver, or a program that never ends. That
 * one stops the graphics chip, and the whole phone with it, until the system gives up on it. A file for each pipeline
 * alone did not help, so there is none: the programs are compiled at every start. ZOHAR_VK_CACHE_FILE=0 or 1 overrides
 * it. */
bool no_file(const VkPhysicalDeviceProperties &p) {
    constexpr uint32_t kPowerVr = 0x1010;
    if (const char *env = std::getenv("ZOHAR_VK_CACHE_FILE"))
        return !std::strcmp(env, "0");
    return p.vendorID == kPowerVr && std::strstr(p.deviceName, "Rogue");
}

/* Makes the cache of a new device. Without one the program runs as it would have. */
void begin(VkPhysicalDevice physical, VkDevice device) {
    const PFN_vkGetInstanceProcAddr instance_proc = g_instance_proc.load();
    const PFN_vkGetDeviceProcAddr device_proc = g_device_proc.load();
    const VkInstance instance = g_instance.load();
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_cache.load() || !instance_proc || !device_proc || !instance)
        return;
    /* ZOHAR_VK_CACHE=0: as without this file, to compare or to find a fault. */
    if (const char *env = std::getenv("ZOHAR_VK_CACHE"); env && !std::strcmp(env, "0"))
        return;
    const auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
        instance_proc(instance, "vkGetPhysicalDeviceProperties"));
    const auto create =
        reinterpret_cast<PFN_vkCreatePipelineCache>(device_proc(device, "vkCreatePipelineCache"));
    auto c = std::make_unique<Cache>();
    c->device = device;
    c->get_data = reinterpret_cast<PFN_vkGetPipelineCacheData>(device_proc(device, "vkGetPipelineCacheData"));
    c->destroy = reinterpret_cast<PFN_vkDestroyPipelineCache>(device_proc(device, "vkDestroyPipelineCache"));
    if (!properties || !create || !c->get_data || !c->destroy)
        return;

    VkPhysicalDeviceProperties p = {};
    properties(physical, &p);
    std::memcpy(c->header.magic, kMagic, sizeof(kMagic));
    c->header.vendor = p.vendorID;
    c->header.device = p.deviceID;
    c->header.driver = p.driverVersion;
    c->header.api = p.apiVersion;
    std::memcpy(c->header.uuid, p.pipelineCacheUUID, sizeof(c->header.uuid));

    const auto start = Clock::now();
    std::vector<uint8_t> data;
    char root[1024];
    if (zp_path(ZP_PATH_CACHE, root, sizeof(root)) == Z_OK) {
        const std::string folder = std::string(root) + "shaders";
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        if (!ec) {
            c->path = folder + "/" + g_name + ".vkcache";
            if (no_file(p)) {
                remove_file(c->path);
                remove_file(mark_path(c->path));
                c->path.clear();
                zlog_write(log_channel(), ZLOG_INFO,
                           "saved shaders: none, this graphics driver cannot use its own again: they are compiled at "
                           "every start");
            } else if (read_mark(c->path) >= kBadStarts) {
                zlog_write(log_channel(), ZLOG_WARN,
                           "saved shaders: the program ended early with them %d times in a row; they are thrown away",
                           kBadStarts);
                remove_file(c->path);
                remove_file(mark_path(c->path));
            }
            if (!c->path.empty())
                data = read_cache(c->path, c->header);
            if (!c->path.empty() && data.empty())
                remove_file(mark_path(c->path)); /* it was that of a file that is gone */
        }
    }

    VkPipelineCacheCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    if (!data.empty()) {
        c->marked = write_mark(c->path, read_mark(c->path) + 1);
        info.initialDataSize = data.size();
        info.pInitialData = data.data();
    }
    VkResult result = create(device, &info, nullptr, &c->handle);
    if (result != VK_SUCCESS && !data.empty()) {
        data.clear();
        info.initialDataSize = 0;
        info.pInitialData = nullptr;
        result = create(device, &info, nullptr, &c->handle);
    }
    if (result != VK_SUCCESS || c->handle == VK_NULL_HANDLE) {
        end_trial(*c);
        zlog_write(log_channel(), ZLOG_WARN, "saved shaders: the driver makes no cache (%d)", static_cast<int>(result));
        return;
    }
    c->saved_size = data.size();
    if (data.empty() && !c->path.empty())
        zlog_write(log_channel(), ZLOG_INFO, "saved shaders: none yet for %s, they are compiled and saved",
                   g_name.c_str());
    else if (!data.empty())
        zlog_write(log_channel(), ZLOG_INFO, "saved shaders: %.1f MiB loaded for %s, %.0f ms",
                   static_cast<double>(data.size()) / 1048576.0, g_name.c_str(),
                   std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    if (!c->path.empty())
        c->saver = std::thread(saver_main, c.get());
    g_cache.store(c.release(), std::memory_order_release);
}

/* Saves and ends the cache of a device that goes. The library builds nothing with it any more. */
void end(VkDevice device) {
    std::lock_guard<std::mutex> lock(g_mutex);
    Cache *c = g_cache.load();
    if (!c || c->device != device)
        return;
    g_cache.store(nullptr);
    if (c->saver.joinable()) {
        {
            std::lock_guard<std::mutex> hold(c->mutex);
            c->stop = true;
        }
        c->wake.notify_all();
        c->saver.join();
    }
    c->destroy(device, c->handle, nullptr);
    delete c;
}

/* The cache for a call of the library that names none. */
Cache *cache_for(VkDevice device, VkPipelineCache given) {
    Cache *c = given == VK_NULL_HANDLE ? g_cache.load(std::memory_order_acquire) : nullptr;
    return c && c->device == device ? c : nullptr;
}

/* Pipelines with which PowerVR's driver ends the program when it is given a cache, so that they are made without one
 * there. Seen on a GE8300 with driver 1.11 (Umidigi A3S):
 * - without a fragment stage (those that draw depth alone), found in a cache loaded from a file: the driver reads the
 *   missing stage, at every start but the first;
 * - with a color slot that the pass does not use (gaps between the extra outputs), which the library gives an empty
 *   write mask. With reflections, occlusion or dynamic shadows on, that is most of the scene's programs, and they are
 *   compiled at every start there: slow, but it starts.
 * On the Rogue chips, which load no file any more, only the second case still matters. */
bool crashes_from_cache(const Cache *c, uint32_t n, const VkGraphicsPipelineCreateInfo *infos) {
    constexpr uint32_t kPowerVr = 0x1010;
    if (c->header.vendor != kPowerVr)
        return false;
    for (uint32_t i = 0; i < n; i++) {
        bool fragment = false;
        for (uint32_t k = 0; k < infos[i].stageCount; k++)
            fragment = fragment || infos[i].pStages[k].stage == VK_SHADER_STAGE_FRAGMENT_BIT;
        const VkPipelineColorBlendStateCreateInfo *color = infos[i].pColorBlendState;
        bool unused = false;
        for (uint32_t k = 0; color && k < color->attachmentCount; k++)
            unused = unused || color->pAttachments[k].colorWriteMask == 0;
        if (!fragment || unused)
            return true;
    }
    return false;
}

void count(Cache *c, VkResult result, uint32_t pipelines, Clock::time_point start) {
    if (!c || result != VK_SUCCESS)
        return;
    c->made_ns.fetch_add(static_cast<uint64_t>(std::chrono::nanoseconds(Clock::now() - start).count()),
                         std::memory_order_relaxed);
    c->made.fetch_add(pipelines, std::memory_order_relaxed);
}

VKAPI_ATTR VkResult VKAPI_CALL create_graphics(VkDevice device, VkPipelineCache cache, uint32_t n,
                                               const VkGraphicsPipelineCreateInfo *infos,
                                               const VkAllocationCallbacks *allocator, VkPipeline *out) {
    Cache *c = cache_for(device, cache);
    if (c && crashes_from_cache(c, n, infos))
        c = nullptr;
    const auto start = Clock::now();
    const VkResult result = g_graphics.load()(device, c ? c->handle : cache, n, infos, allocator, out);
    count(c, result, n, start);
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL create_compute(VkDevice device, VkPipelineCache cache, uint32_t n,
                                              const VkComputePipelineCreateInfo *infos,
                                              const VkAllocationCallbacks *allocator, VkPipeline *out) {
    Cache *c = cache_for(device, cache);
    const auto start = Clock::now();
    const VkResult result = g_compute.load()(device, c ? c->handle : cache, n, infos, allocator, out);
    count(c, result, n, start);
    return result;
}

/* The library has a pool for each list of commands under way. It uses them again and again and never frees one, and
 * after a plain reset the driver keeps the memory of each: for every one of its command buffers the most it ever took.
 * On a Mali that added up to 48 MB more with each minute of play. So a pool gives its memory back once in so many
 * resets (about four seconds of play). ZOHAR_POOL_RELEASE overrides the number, 0 for never. */
constexpr int kReleaseEvery = 60;
/* Never destroyed: the render thread may still finish a frame while the process ends. */
std::mutex &g_pools_mutex = *new std::mutex;
/* The resets of each since it last gave its memory back. */
std::unordered_map<VkCommandPool, int> &g_pools = *new std::unordered_map<VkCommandPool, int>;

VKAPI_ATTR VkResult VKAPI_CALL reset_pool(VkDevice device, VkCommandPool pool, VkCommandPoolResetFlags flags) {
    static const int every = [] {
        const char *env = std::getenv("ZOHAR_POOL_RELEASE");
        return env ? std::atoi(env) : kReleaseEvery;
    }();
    if (every > 0) {
        std::lock_guard<std::mutex> lock(g_pools_mutex);
        /* Not all at once: each new pool starts a little further on. */
        const auto [at, added] = g_pools.try_emplace(pool, static_cast<int>(g_pools.size()) * 37 % every);
        if (++at->second >= every) {
            at->second = 0;
            flags |= VK_COMMAND_POOL_RESET_RELEASE_RESOURCES_BIT;
        }
    }
    return g_reset_pool.load()(device, pool, flags);
}

/* The library makes a framebuffer for each pass of each picture, and a view for each picture of the window, and destroys
 * them when the picture is done. PowerVR's driver makes the memory of a pass with its framebuffer: on a GE8300 that is
 * over a millisecond of the processor for each pass. So there they are kept, and the next picture gets them again. The
 * way is ZOHAR_KEEP_FRAMEBUFFERS, 1 for other drivers too. */
struct Store {
    std::mutex mutex;
    ZrKept framebuffers{64}, views{16};
    std::unordered_map<uint64_t, uint64_t> window_images; /* a picture of the window: its swapchain */
    bool on = false;
    uint64_t asked = 0;
};
/* Never destroyed, as the pools' mutex. */
Store &store() {
    static Store &one = *new Store;
    return one;
}
enum { kPartView, kPartRenderPass, kPartImage };

template <typename T> uint64_t number(T handle) {
    return reinterpret_cast<uint64_t>(handle);
}

void destroy_framebuffers(VkDevice device, const std::vector<uint64_t> &gone) {
    for (uint64_t handle : gone)
        g_destroy_framebuffer.load()(device, reinterpret_cast<VkFramebuffer>(handle), nullptr);
}

/* A view that goes for good, after the stored framebuffers made of it. With the store's mutex held. */
void end_view(VkDevice device, uint64_t view) {
    destroy_framebuffers(device, store().framebuffers.drop({kPartView, view}));
    g_destroy_view.load()(device, reinterpret_cast<VkImageView>(view), nullptr);
}

void begin_store(VkPhysicalDevice physical) {
    constexpr uint32_t kPowerVr = 0x1010;
    VkPhysicalDeviceProperties p = {};
    if (const auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
            g_instance_proc.load()(g_instance.load(), "vkGetPhysicalDeviceProperties")))
        properties(physical, &p);
    const char *way = std::getenv("ZOHAR_KEEP_FRAMEBUFFERS");
    std::lock_guard<std::mutex> lock(store().mutex);
    store().on = way ? way[0] != '0' : p.vendorID == kPowerVr && zr_phone_ways();
}

void end_store(VkDevice device) {
    std::lock_guard<std::mutex> lock(store().mutex);
    if (!store().on)
        return;
    destroy_framebuffers(device, store().framebuffers.drain());
    for (uint64_t view : store().views.drain())
        g_destroy_view.load()(device, reinterpret_cast<VkImageView>(view), nullptr);
    store().window_images.clear();
    store().on = false;
}

VKAPI_ATTR VkResult VKAPI_CALL create_framebuffer(VkDevice device, const VkFramebufferCreateInfo *info,
                                                  const VkAllocationCallbacks *allocator, VkFramebuffer *out) {
    std::lock_guard<std::mutex> lock(store().mutex);
    if (!store().on || info->pNext || info->flags || allocator)
        return g_create_framebuffer.load()(device, info, allocator, out);
    ZrKept::Key key = {number(info->renderPass), info->width, info->height, info->layers};
    std::vector<ZrKept::Part> parts = {{kPartRenderPass, number(info->renderPass)}};
    for (uint32_t i = 0; i < info->attachmentCount; i++) {
        key.push_back(number(info->pAttachments[i]));
        parts.push_back({kPartView, number(info->pAttachments[i])});
    }
    ZrKept &kept = store().framebuffers;
    if (++store().asked == 6000)
        zlog_write(log_channel(), ZLOG_INFO, "framebuffers: 6000 asked for, %llu made; views of the window: %llu made, %llu used again",
                   static_cast<unsigned long long>(kept.made()), static_cast<unsigned long long>(store().views.made()),
                   static_cast<unsigned long long>(store().views.taken()));
    if (const uint64_t handle = kept.take(key)) {
        *out = reinterpret_cast<VkFramebuffer>(handle);
        return VK_SUCCESS;
    }
    const VkResult result = g_create_framebuffer.load()(device, info, nullptr, out);
    if (result == VK_SUCCESS)
        kept.add(number(*out), std::move(key), std::move(parts));
    return result;
}

VKAPI_ATTR void VKAPI_CALL destroy_framebuffer(VkDevice device, VkFramebuffer framebuffer,
                                               const VkAllocationCallbacks *allocator) {
    std::lock_guard<std::mutex> lock(store().mutex);
    if (!store().on || framebuffer == VK_NULL_HANDLE || allocator) {
        g_destroy_framebuffer.load()(device, framebuffer, allocator);
        return;
    }
    destroy_framebuffers(device, store().framebuffers.give_back(number(framebuffer)));
}

/* The views of the window's pictures. The others live as long as their textures. */
VKAPI_ATTR VkResult VKAPI_CALL create_view(VkDevice device, const VkImageViewCreateInfo *info,
                                           const VkAllocationCallbacks *allocator, VkImageView *out) {
    std::lock_guard<std::mutex> lock(store().mutex);
    const auto *usage = static_cast<const VkImageViewUsageCreateInfo *>(info->pNext);
    if (!store().on || allocator || !store().window_images.count(number(info->image)) ||
        (usage && (usage->sType != VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO || usage->pNext)))
        return g_create_view.load()(device, info, allocator, out);
    ZrKept::Key key = {number(info->image), info->flags, static_cast<uint64_t>(info->viewType),
                       static_cast<uint64_t>(info->format), static_cast<uint64_t>(info->components.r),
                       static_cast<uint64_t>(info->components.g), static_cast<uint64_t>(info->components.b),
                       static_cast<uint64_t>(info->components.a), info->subresourceRange.aspectMask,
                       info->subresourceRange.baseMipLevel, info->subresourceRange.levelCount,
                       info->subresourceRange.baseArrayLayer, info->subresourceRange.layerCount, usage ? 1u : 0u,
                       usage ? usage->usage : 0u};
    if (const uint64_t handle = store().views.take(key)) {
        *out = reinterpret_cast<VkImageView>(handle);
        return VK_SUCCESS;
    }
    const VkResult result = g_create_view.load()(device, info, nullptr, out);
    if (result == VK_SUCCESS)
        store().views.add(number(*out), std::move(key), {{kPartImage, number(info->image)}});
    return result;
}

VKAPI_ATTR void VKAPI_CALL destroy_view(VkDevice device, VkImageView view, const VkAllocationCallbacks *allocator) {
    std::lock_guard<std::mutex> lock(store().mutex);
    if (!store().on || view == VK_NULL_HANDLE || allocator) {
        g_destroy_view.load()(device, view, allocator);
        return;
    }
    for (uint64_t gone : store().views.give_back(number(view)))
        end_view(device, gone);
}

VKAPI_ATTR void VKAPI_CALL destroy_render_pass(VkDevice device, VkRenderPass pass, const VkAllocationCallbacks *allocator) {
    std::lock_guard<std::mutex> lock(store().mutex);
    if (store().on && pass != VK_NULL_HANDLE)
        destroy_framebuffers(device, store().framebuffers.drop({kPartRenderPass, number(pass)}));
    g_destroy_render_pass.load()(device, pass, allocator);
}

/* A picture of a window that is no more: its stored views, and the framebuffers made of those. */
void end_window_image(VkDevice device, uint64_t image) {
    for (uint64_t view : store().views.drop({kPartImage, image}))
        end_view(device, view);
}

/* The pictures of a window that goes, or is made anew. */
void end_window(VkDevice device, VkSwapchainKHR swapchain) {
    auto &images = store().window_images;
    for (auto at = images.begin(); at != images.end();) {
        if (at->second != number(swapchain)) {
            ++at;
            continue;
        }
        end_window_image(device, at->first);
        at = images.erase(at);
    }
}

/* When a picture could not be shown, Android's loader destroys all pictures of that window by itself and tells nobody.
 * The driver may then give the handle of one to a new image: the views stored for the old one must not be found for it. */
VKAPI_ATTR VkResult VKAPI_CALL create_image(VkDevice device, const VkImageCreateInfo *info,
                                            const VkAllocationCallbacks *allocator, VkImage *out) {
    const VkResult result = g_create_image.load()(device, info, allocator, out);
    if (result != VK_SUCCESS)
        return result;
    std::lock_guard<std::mutex> lock(store().mutex);
    if (store().window_images.erase(number(*out)))
        end_window_image(device, number(*out));
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL window_images(VkDevice device, VkSwapchainKHR swapchain, uint32_t *count, VkImage *images) {
    const VkResult result = g_window_images.load()(device, swapchain, count, images);
    std::lock_guard<std::mutex> lock(store().mutex);
    if (!store().on || !images || (result != VK_SUCCESS && result != VK_INCOMPLETE))
        return result;
    for (uint32_t i = 0; i < *count; i++) {
        const auto [at, added] = store().window_images.try_emplace(number(images[i]), number(swapchain));
        if (added || at->second == number(swapchain))
            continue;
        end_window_image(device, at->first); /* the handle of a destroyed one, see create_image */
        at->second = number(swapchain);
    }
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL create_swapchain(VkDevice device, const VkSwapchainCreateInfoKHR *info,
                                                const VkAllocationCallbacks *allocator, VkSwapchainKHR *out) {
    {
        std::lock_guard<std::mutex> lock(store().mutex);
        if (store().on && info->oldSwapchain != VK_NULL_HANDLE)
            end_window(device, info->oldSwapchain);
    }
    return g_create_swapchain.load()(device, info, allocator, out);
}

VKAPI_ATTR void VKAPI_CALL destroy_swapchain(VkDevice device, VkSwapchainKHR swapchain,
                                             const VkAllocationCallbacks *allocator) {
    {
        std::lock_guard<std::mutex> lock(store().mutex);
        if (store().on && swapchain != VK_NULL_HANDLE)
            end_window(device, swapchain);
    }
    g_destroy_swapchain.load()(device, swapchain, allocator);
}

VKAPI_ATTR void VKAPI_CALL destroy_device(VkDevice device, const VkAllocationCallbacks *allocator) {
    end(device);
    end_store(device);
    {
        std::lock_guard<std::mutex> lock(g_pools_mutex);
        g_pools.clear();
    }
    g_destroy_device.load()(device, allocator);
}

VKAPI_ATTR VkResult VKAPI_CALL create_device(VkPhysicalDevice physical, const VkDeviceCreateInfo *info,
                                             const VkAllocationCallbacks *allocator, VkDevice *device) {
    const VkResult result = g_create_device.load()(physical, info, allocator, device);
    if (result == VK_SUCCESS) {
        begin(physical, *device);
        begin_store(physical);
    }
    return result;
}

PFN_vkVoidFunction as_void(void *function) {
    return reinterpret_cast<PFN_vkVoidFunction>(function);
}

/* Keeps the driver's function in slot and answers with the one of this file. */
template <typename F>
PFN_vkVoidFunction instead(PFN_vkVoidFunction driver, std::atomic<F> &slot, F ours) {
    if (!driver)
        return nullptr;
    slot.store(reinterpret_cast<F>(driver));
    return as_void(reinterpret_cast<void *>(ours));
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL device_proc(VkDevice device, const char *name);

/* The functions this file answers for, whichever way they are asked for. */
PFN_vkVoidFunction ours(const char *name, PFN_vkVoidFunction driver) {
    if (!std::strcmp(name, "vkCreateGraphicsPipelines"))
        return instead(driver, g_graphics, &create_graphics);
    if (!std::strcmp(name, "vkCreateComputePipelines"))
        return instead(driver, g_compute, &create_compute);
    if (!std::strcmp(name, "vkResetCommandPool"))
        return instead(driver, g_reset_pool, &reset_pool);
    if (!std::strcmp(name, "vkCreateFramebuffer"))
        return instead(driver, g_create_framebuffer, &create_framebuffer);
    if (!std::strcmp(name, "vkDestroyFramebuffer"))
        return instead(driver, g_destroy_framebuffer, &destroy_framebuffer);
    if (!std::strcmp(name, "vkCreateImage"))
        return instead(driver, g_create_image, &create_image);
    if (!std::strcmp(name, "vkCreateImageView"))
        return instead(driver, g_create_view, &create_view);
    if (!std::strcmp(name, "vkDestroyImageView"))
        return instead(driver, g_destroy_view, &destroy_view);
    if (!std::strcmp(name, "vkDestroyRenderPass"))
        return instead(driver, g_destroy_render_pass, &destroy_render_pass);
    if (!std::strcmp(name, "vkGetSwapchainImagesKHR"))
        return instead(driver, g_window_images, &window_images);
    if (!std::strcmp(name, "vkCreateSwapchainKHR"))
        return instead(driver, g_create_swapchain, &create_swapchain);
    if (!std::strcmp(name, "vkDestroySwapchainKHR"))
        return instead(driver, g_destroy_swapchain, &destroy_swapchain);
    if (!std::strcmp(name, "vkDestroyDevice"))
        return instead(driver, g_destroy_device, &destroy_device);
    if (!std::strcmp(name, "vkGetDeviceProcAddr"))
        return instead(driver, g_device_proc, &device_proc);
    return driver;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL device_proc(VkDevice device, const char *name) {
    const PFN_vkVoidFunction driver = g_device_proc.load()(device, name);
    return name ? ours(name, driver) : driver;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL instance_proc(VkInstance instance, const char *name) {
    const PFN_vkVoidFunction driver = g_instance_proc.load()(instance, name);
    if (!name)
        return driver;
    if (instance)
        g_instance.store(instance);
    if (!std::strcmp(name, "vkGetInstanceProcAddr"))
        return as_void(reinterpret_cast<void *>(&instance_proc));
    if (!std::strcmp(name, "vkCreateDevice"))
        return instead(driver, g_create_device, &create_device);
    return ours(name, driver);
}

} // namespace

void *__wrap_dlsym(void *handle, const char *name) {
    void *found = __real_dlsym(handle, name);
    if (!found || !name || std::strcmp(name, "vkGetInstanceProcAddr") != 0)
        return found;
    /* With a driver of the player's choice everything goes through the library that has it. */
    if (void *other = zr_vk_driver::library())
        if (void *theirs = __real_dlsym(other, name))
            found = theirs;
    g_instance_proc.store(reinterpret_cast<PFN_vkGetInstanceProcAddr>(found));
    return reinterpret_cast<void *>(&instance_proc);
}

void zr_vk_cache::use(const char *name) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_name = name;
}

bool zr_vk_cache::keeps_nothing() {
    std::lock_guard<std::mutex> lock(g_mutex);
    const Cache *c = g_cache.load();
    return c && c->path.empty();
}

void zr_vk_cache::save_soon(bool good) {
    std::lock_guard<std::mutex> lock(g_mutex);
    Cache *c = g_cache.load();
    if (!c || !c->saver.joinable())
        return;
    {
        std::lock_guard<std::mutex> hold(c->mutex);
        c->asked++;
        c->good = c->good || good;
    }
    c->wake.notify_all();
}

void zr_vk_cache::save_now(bool good) {
    std::lock_guard<std::mutex> lock(g_mutex);
    Cache *c = g_cache.load();
    if (!c || !c->saver.joinable())
        return;
    std::unique_lock<std::mutex> hold(c->mutex);
    const uint64_t mine = ++c->asked;
    c->good = c->good || good;
    c->wake.notify_all();
    c->done.wait_for(hold, std::chrono::seconds(3), [c, mine]() { return c->answered >= mine; });
}
