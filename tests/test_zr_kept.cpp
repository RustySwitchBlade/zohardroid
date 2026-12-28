/* Framebuffers and views that are kept between pictures (zr_kept.h, zr_vk_cache.cpp), against a driver that is made up
 * here. Like a real one it gives the handle of a destroyed object to the next new one, so a stored object that outlived
 * what it was made of is found. The calls are those of the graphics library, in a random order: passes, textures that
 * come and go, a window that is made anew. In the second run pictures of the window fail to be shown, and the driver
 * destroys them without a word, as Android's does. */
#include "../base/render/gpu/zr_vk_cache.cpp"

#include <cstdio>
#include <deque>
#include <map>
#include <random>
#include <set>

/* What zr_vk_cache.cpp asks of the rest of the program. */
extern "C" int zlog_channel(const char *) {
    return 0;
}
extern "C" void zlog_write(int, int, const char *, ...) {}
extern "C" int zp_path(int, char *, size_t) {
    return -1;
}
extern "C" void zp_thread_set_name(const char *) {}
void *zr_vk_driver::library() {
    return nullptr;
}

static int g_bad = 0;
#define CHECK(what)                                                                                                    \
    do {                                                                                                               \
        if (!(what) && g_bad++ < 12)                                                                                   \
            std::printf("line %d: %s\n", __LINE__, #what);                                                             \
    } while (0)

/* ---- the driver: every object has a handle, and a serial number that is never used again */
namespace driver {

struct View {
    uint64_t serial, image;
};
struct Framebuffer {
    std::vector<uint64_t> views;
    uint64_t pass;
};
std::vector<uint64_t> freed;
uint64_t next_handle = 0x1000, next_serial = 0;
std::map<uint64_t, uint64_t> images, passes;
std::map<uint64_t, View> views;
std::map<uint64_t, Framebuffer> framebuffers;
std::map<uint64_t, std::vector<uint64_t>> windows;
std::set<uint64_t> busy; /* framebuffers that the chip draws with */
uint64_t framebuffers_made = 0;

uint64_t new_handle() {
    if (freed.empty())
        return next_handle += 16;
    const uint64_t handle = freed.back();
    freed.pop_back();
    return handle;
}
template <typename T> void remove(std::map<uint64_t, T> &from, uint64_t handle) {
    CHECK(from.count(handle));
    from.erase(handle);
    freed.push_back(handle);
}
template <typename T> T as(uint64_t handle) {
    return reinterpret_cast<T>(handle);
}

VkResult create_image(VkDevice, const VkImageCreateInfo *, const VkAllocationCallbacks *, VkImage *out) {
    const uint64_t handle = new_handle();
    images[handle] = ++next_serial;
    *out = as<VkImage>(handle);
    return VK_SUCCESS;
}
VkResult create_view(VkDevice, const VkImageViewCreateInfo *info, const VkAllocationCallbacks *, VkImageView *out) {
    CHECK(images.count(number(info->image)));
    const uint64_t handle = new_handle();
    views[handle] = {++next_serial, images[number(info->image)]};
    *out = as<VkImageView>(handle);
    return VK_SUCCESS;
}
void destroy_view(VkDevice, VkImageView view, const VkAllocationCallbacks *) {
    remove(views, number(view));
}
VkResult create_framebuffer(VkDevice, const VkFramebufferCreateInfo *info, const VkAllocationCallbacks *, VkFramebuffer *out) {
    CHECK(passes.count(number(info->renderPass)));
    Framebuffer made = {{}, passes[number(info->renderPass)]};
    for (uint32_t i = 0; i < info->attachmentCount; i++) {
        CHECK(views.count(number(info->pAttachments[i])));
        made.views.push_back(views[number(info->pAttachments[i])].serial);
    }
    const uint64_t handle = new_handle();
    framebuffers[handle] = std::move(made);
    framebuffers_made++;
    *out = as<VkFramebuffer>(handle);
    return VK_SUCCESS;
}
void destroy_framebuffer(VkDevice, VkFramebuffer framebuffer, const VkAllocationCallbacks *) {
    CHECK(!busy.count(number(framebuffer)));
    remove(framebuffers, number(framebuffer));
}
void destroy_render_pass(VkDevice, VkRenderPass pass, const VkAllocationCallbacks *) {
    remove(passes, number(pass));
}
void destroy_pictures(uint64_t window) {
    for (uint64_t image : windows[window])
        remove(images, image);
    windows[window].clear();
}
VkResult create_swapchain(VkDevice, const VkSwapchainCreateInfoKHR *info, const VkAllocationCallbacks *, VkSwapchainKHR *out) {
    if (info->oldSwapchain)
        destroy_pictures(number(info->oldSwapchain));
    const uint64_t handle = new_handle();
    for (int i = 0; i < 4; i++) {
        const uint64_t image = new_handle();
        images[image] = ++next_serial;
        windows[handle].push_back(image);
    }
    *out = as<VkSwapchainKHR>(handle);
    return VK_SUCCESS;
}
void destroy_swapchain(VkDevice, VkSwapchainKHR window, const VkAllocationCallbacks *) {
    destroy_pictures(number(window));
    remove(windows, number(window));
}
VkResult window_images(VkDevice, VkSwapchainKHR window, uint32_t *count, VkImage *out) {
    const auto &all = windows[number(window)];
    *count = static_cast<uint32_t>(all.size());
    for (size_t i = 0; out && i < all.size(); i++)
        out[i] = as<VkImage>(all[i]);
    return VK_SUCCESS;
}
VkResult create_device(VkPhysicalDevice, const VkDeviceCreateInfo *, const VkAllocationCallbacks *, VkDevice *out) {
    *out = as<VkDevice>(0x77);
    return VK_SUCCESS;
}
void destroy_device(VkDevice, const VkAllocationCallbacks *) {
    CHECK(framebuffers.empty() && views.empty() && passes.empty() && windows.empty());
}
void properties(VkPhysicalDevice, VkPhysicalDeviceProperties *p) {
    p->vendorID = 0x1010;
    std::strcpy(p->deviceName, "PowerVR Rogue GE8300");
}

PFN_vkVoidFunction of_device(VkDevice, const char *name) {
    const std::map<std::string, void *> all = {
        {"vkCreateImage", reinterpret_cast<void *>(&create_image)},
        {"vkCreateImageView", reinterpret_cast<void *>(&create_view)},
        {"vkDestroyImageView", reinterpret_cast<void *>(&destroy_view)},
        {"vkCreateFramebuffer", reinterpret_cast<void *>(&create_framebuffer)},
        {"vkDestroyFramebuffer", reinterpret_cast<void *>(&destroy_framebuffer)},
        {"vkDestroyRenderPass", reinterpret_cast<void *>(&destroy_render_pass)},
        {"vkCreateSwapchainKHR", reinterpret_cast<void *>(&create_swapchain)},
        {"vkDestroySwapchainKHR", reinterpret_cast<void *>(&destroy_swapchain)},
        {"vkGetSwapchainImagesKHR", reinterpret_cast<void *>(&window_images)},
        {"vkDestroyDevice", reinterpret_cast<void *>(&destroy_device)},
    };
    const auto at = all.find(name);
    return at == all.end() ? nullptr : as_void(at->second);
}
PFN_vkVoidFunction of_instance(VkInstance, const char *name) {
    if (!std::strcmp(name, "vkCreateDevice"))
        return as_void(reinterpret_cast<void *>(&create_device));
    if (!std::strcmp(name, "vkGetDeviceProcAddr"))
        return as_void(reinterpret_cast<void *>(&of_device));
    if (!std::strcmp(name, "vkGetPhysicalDeviceProperties"))
        return as_void(reinterpret_cast<void *>(&properties));
    return nullptr;
}

} // namespace driver

extern "C" void *__real_dlsym(void *, const char *) {
    return reinterpret_cast<void *>(&driver::of_instance);
}

/* ---- the graphics library: what it asks the driver for, through the functions of zr_vk_cache.cpp */
namespace {

struct Calls {
    VkDevice device = VK_NULL_HANDLE;
    PFN_vkCreateImage create_image;
    PFN_vkCreateImageView create_view;
    PFN_vkDestroyImageView destroy_view;
    PFN_vkCreateFramebuffer create_framebuffer;
    PFN_vkDestroyFramebuffer destroy_framebuffer;
    PFN_vkDestroyRenderPass destroy_render_pass;
    PFN_vkCreateSwapchainKHR create_swapchain;
    PFN_vkDestroySwapchainKHR destroy_swapchain;
    PFN_vkGetSwapchainImagesKHR window_images;
    PFN_vkDestroyDevice destroy_device;
} g_calls;

struct LibraryView {
    uint64_t handle = 0, serial = 0;
    LibraryView(uint64_t image, uint64_t image_serial, uint32_t use) {
        VkImageViewUsageCreateInfo usage = {};
        usage.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO;
        usage.usage = use;
        VkImageViewCreateInfo info = {};
        info.pNext = &usage;
        info.image = driver::as<VkImage>(image);
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = VK_FORMAT_R8G8B8A8_UNORM;
        info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView view = VK_NULL_HANDLE;
        g_calls.create_view(g_calls.device, &info, nullptr, &view);
        handle = number(view);
        CHECK(driver::views.count(handle));
        serial = driver::views[handle].serial;
        CHECK(driver::views[handle].image == image_serial); /* not that of a picture that is gone */
    }
    ~LibraryView() { g_calls.destroy_view(g_calls.device, driver::as<VkImageView>(handle), nullptr); }
    LibraryView(const LibraryView &) = delete;
    LibraryView &operator=(const LibraryView &) = delete;
};
using ViewPtr = std::shared_ptr<LibraryView>;

struct Texture {
    uint64_t image = 0;
    ViewPtr view, clear;
    Texture() {
        const VkImageCreateInfo info = {};
        VkImage made = VK_NULL_HANDLE;
        g_calls.create_image(g_calls.device, &info, nullptr, &made);
        image = number(made);
        view = std::make_shared<LibraryView>(image, driver::images[image], VK_IMAGE_USAGE_SAMPLED_BIT);
        clear = std::make_shared<LibraryView>(image, driver::images[image], VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    }
};

/* The commands of a picture: one framebuffer for each pass and set of views, destroyed when the chip is done. */
struct Picture {
    std::map<std::vector<uint64_t>, uint64_t> framebuffers;
    std::vector<ViewPtr> views;
    std::vector<std::shared_ptr<Texture>> dead; /* textures that the game let go of */
    uint64_t asked = 0;

    void pass(uint64_t render_pass, const std::vector<ViewPtr> &targets) {
        std::vector<uint64_t> key = {render_pass};
        std::vector<VkImageView> raw;
        for (const ViewPtr &v : targets) {
            key.push_back(v->serial);
            raw.push_back(driver::as<VkImageView>(v->handle));
            views.push_back(v);
        }
        uint64_t &framebuffer = framebuffers[key];
        if (!framebuffer) {
            VkFramebufferCreateInfo info = {};
            info.renderPass = driver::as<VkRenderPass>(render_pass);
            info.width = info.height = 64;
            info.layers = 1;
            info.attachmentCount = static_cast<uint32_t>(raw.size());
            info.pAttachments = raw.data();
            VkFramebuffer made = VK_NULL_HANDLE;
            g_calls.create_framebuffer(g_calls.device, &info, nullptr, &made);
            framebuffer = number(made);
            asked++;
            CHECK(driver::busy.insert(framebuffer).second); /* one user at a time */
        }
        CHECK(driver::framebuffers.count(framebuffer));
        const driver::Framebuffer &have = driver::framebuffers[framebuffer];
        CHECK(have.pass == driver::passes[render_pass] && have.views.size() == targets.size());
        for (size_t i = 0; i < targets.size() && i < have.views.size(); i++)
            CHECK(have.views[i] == targets[i]->serial && driver::views.count(targets[i]->handle));
    }
    void done() {
        for (const auto &[key, framebuffer] : framebuffers) {
            driver::busy.erase(framebuffer);
            g_calls.destroy_framebuffer(g_calls.device, driver::as<VkFramebuffer>(framebuffer), nullptr);
        }
        for (const auto &texture : dead)
            driver::remove(driver::images, texture->image);
        dead.clear();
        views.clear();
    }
};

void open_device() {
    const auto instance = driver::as<VkInstance>(0x55);
    const auto of_instance = reinterpret_cast<PFN_vkGetInstanceProcAddr>(__wrap_dlsym(nullptr, "vkGetInstanceProcAddr"));
    const auto create = reinterpret_cast<PFN_vkCreateDevice>(of_instance(instance, "vkCreateDevice"));
    const auto of_device = reinterpret_cast<PFN_vkGetDeviceProcAddr>(of_instance(instance, "vkGetDeviceProcAddr"));
    create(VK_NULL_HANDLE, nullptr, nullptr, &g_calls.device);
    const auto get = [&](auto &slot, const char *name) {
        slot = reinterpret_cast<std::remove_reference_t<decltype(slot)>>(of_device(g_calls.device, name));
    };
    get(g_calls.create_image, "vkCreateImage");
    get(g_calls.create_view, "vkCreateImageView");
    get(g_calls.destroy_view, "vkDestroyImageView");
    get(g_calls.create_framebuffer, "vkCreateFramebuffer");
    get(g_calls.destroy_framebuffer, "vkDestroyFramebuffer");
    get(g_calls.destroy_render_pass, "vkDestroyRenderPass");
    get(g_calls.create_swapchain, "vkCreateSwapchainKHR");
    get(g_calls.destroy_swapchain, "vkDestroySwapchainKHR");
    get(g_calls.window_images, "vkGetSwapchainImagesKHR");
    get(g_calls.destroy_device, "vkDestroyDevice");
}

struct Window {
    VkSwapchainKHR handle = VK_NULL_HANDLE;
    std::vector<uint64_t> images, serials;
    bool failed = false; /* a picture could not be shown: the driver has destroyed them all */

    void open() {
        VkSwapchainCreateInfoKHR info = {};
        const VkSwapchainKHR old = info.oldSwapchain = handle;
        g_calls.create_swapchain(g_calls.device, &info, nullptr, &handle);
        uint32_t n = 0;
        g_calls.window_images(g_calls.device, handle, &n, nullptr);
        std::vector<VkImage> all(n);
        g_calls.window_images(g_calls.device, handle, &n, all.data());
        if (old)
            g_calls.destroy_swapchain(g_calls.device, old, nullptr);
        images.clear();
        serials.clear();
        for (VkImage image : all) {
            images.push_back(number(image));
            serials.push_back(driver::images[number(image)]);
        }
        failed = false;
    }
    void close() {
        if (handle)
            g_calls.destroy_swapchain(g_calls.device, handle, nullptr);
        handle = VK_NULL_HANDLE;
    }
};

void play(uint32_t seed, bool failures) {
    std::mt19937 random(seed);
    const auto one_in = [&](unsigned n) { return random() % n == 0; };
    open_device();
    uint64_t passes[4];
    for (uint64_t &pass : passes)
        driver::passes[pass = driver::new_handle()] = ++driver::next_serial;
    Window window;
    window.open();
    std::vector<std::shared_ptr<Texture>> textures;
    for (int i = 0; i < 12; i++)
        textures.push_back(std::make_shared<Texture>());
    std::deque<Picture> under_way;
    const auto finish = [&](size_t left) {
        for (; under_way.size() > left; under_way.pop_front())
            under_way.front().done();
    };
    const uint64_t made_before = driver::framebuffers_made;
    uint64_t asked = 0;
    for (int frame = 0; frame < 400; frame++) {
        Picture picture;
        const auto any = [&]() { return textures[random() % textures.size()]; };
        /* The same passes in every picture, as in a game, and now and then another one. */
        for (size_t i = 0; i < 10; i++)
            picture.pass(passes[i % 4], {i % 3 ? textures[i]->view : textures[i]->clear, textures[i + 1]->view});
        if (one_in(6))
            picture.pass(passes[random() % 4], {any()->view});
        if (window.handle && !window.failed) {
            const size_t k = static_cast<size_t>(frame) % window.images.size();
            for (int i = 0; i < 2; i++)
                picture.pass(passes[0], {std::make_shared<LibraryView>(window.images[k], window.serials[k],
                                                                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)});
        }
        const bool changes = one_in(5);
        const size_t which = random() % textures.size();
        if (changes)
            picture.dead.push_back(std::move(textures[which]));
        asked += picture.asked;
        under_way.push_back(std::move(picture));
        finish(changes && one_in(2) ? 0 : 3);
        if (changes)
            textures[which] = std::make_shared<Texture>();
        if (window.failed) {
            if (one_in(2)) {
                finish(0);
                if (one_in(2))
                    window.close();
                window.open();
            }
        } else if (failures && window.handle && one_in(50)) {
            finish(0);
            driver::destroy_pictures(number(window.handle));
            window.failed = true;
        } else if (one_in(40)) {
            finish(0);
            window.open();
        } else if (one_in(60)) {
            finish(0);
            window.close();
        }
    }
    finish(0);
    /* The point of it all: most pictures are drawn without a new framebuffer. */
    CHECK((driver::framebuffers_made - made_before) * 2 < asked);
    for (const auto &texture : textures)
        driver::remove(driver::images, texture->image);
    textures.clear();
    window.close();
    for (uint64_t pass : passes)
        g_calls.destroy_render_pass(g_calls.device, driver::as<VkRenderPass>(pass), nullptr);
    g_calls.destroy_device(g_calls.device, nullptr);
}

void store_by_itself() {
    ZrKept kept(2);
    kept.add(1, {7}, {{0, 100}});
    CHECK(kept.take({7}) == 0); /* in use */
    CHECK(kept.give_back(1).empty());
    CHECK(kept.take({8}) == 0);
    CHECK(kept.take({7}) == 1);
    CHECK(kept.drop({0, 100}).empty()); /* its part goes while it is in use: it is not stored again */
    CHECK(kept.give_back(1) == std::vector<uint64_t>{1});
    CHECK(kept.give_back(9) == std::vector<uint64_t>{9}); /* not made here */
    for (uint64_t i = 1; i <= 3; i++)
        kept.add(i, {i}, {{0, i}, {1, 50}});
    CHECK(kept.give_back(2).empty() && kept.give_back(1).empty());
    CHECK(kept.give_back(3) == std::vector<uint64_t>{2}); /* the oldest makes room */
    CHECK(kept.drop({1, 1}).empty());                     /* another kind with the same handle */
    CHECK(kept.drop({0, 1}) == std::vector<uint64_t>{1});
    CHECK(kept.drain() == std::vector<uint64_t>{3} && kept.stored() == 0);
}

} // namespace

int main() {
    setenv("ZOHAR_KEEP_FRAMEBUFFERS", "1", 1);
    store_by_itself();
    for (uint32_t seed = 1; seed <= 20; seed++)
        play(seed, false);
    std::printf("whole windows: %d wrong\n", g_bad);
    const int before = g_bad;
    for (uint32_t seed = 1; seed <= 20; seed++)
        play(seed, true);
    std::printf("pictures that could not be shown: %d wrong\n", g_bad - before);
    return g_bad != 0;
}
