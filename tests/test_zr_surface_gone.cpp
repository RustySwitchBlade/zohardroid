/* The window's surface goes while the program still draws, as when a player leaves the app on Android: the system does
 * not wait for the program there. The device shows nothing from then on, and shows pictures again with a new window.
 * Here the window is destroyed under the device. */
#include "zohar/zp.h"
#include "zohar/zr_gpu.h"
#include "ztest.h"

#include <dlfcn.h>

/* X11 ends a program that asks about a window which is gone, unless it has a handler of its own for errors. */
static int ignore_error(void *, void *) {
    return 0;
}

static void ignore_x11_errors(void) {
    using SetHandler = void *(*)(int (*)(void *, void *));
    void *library = dlopen("libX11.so.6", RTLD_NOW);
    if (SetHandler set = library ? reinterpret_cast<SetHandler>(dlsym(library, "XSetErrorHandler")) : nullptr)
        set(ignore_error);
}

static ZpWindow *window(ZpNativeHandle *native) {
    ZpWindowDesc desc = {};
    desc.title = "test";
    desc.width = 640;
    desc.height = 480;
    desc.mode = ZP_WINDOWED;
    desc.display = -1;
    ZpWindow *w = zp_window_create(&desc);
    ZTEST_CHECK(w && zp_window_native_handle(w, native) == Z_OK);
    ZpEvent event;
    while (zp_poll_event(&event)) {
    }
    return w;
}

static int present(ZrGpuDevice *d) {
    ZrGpuPresentDesc desc = {};
    return zr_gpu_present(d, nullptr, &desc);
}

int main() {
    if (zp_init("zohar-test") != Z_OK)
        return 77; /* no screen here */
    ZpNativeHandle native = {};
    ZpWindow *first = window(&native);
    ZrGpuDevice *d = zr_gpu_create(&native, 640, 480, 0);
    if (!d)
        return 77; /* no graphics device here */
    ZTEST_CHECK_EQ(present(d), Z_OK);

    ignore_x11_errors();
    zp_window_destroy(first);
    /* What the loading screen does with its first picture: it sets up the surface for the player's choice of vsync. */
    zr_gpu_set_vsync_mode(d, ZR_VSYNC_OFF);
    ZTEST_CHECK_EQ(zr_gpu_present_mode(d), -1);
    ZTEST_CHECK(present(d) != Z_OK);
    zr_gpu_resize(d, 480, 640);
    zr_gpu_set_vsync_mode(d, ZR_VSYNC_ON);
    ZTEST_CHECK_EQ(zr_gpu_present_mode(d), -1);
    ZTEST_CHECK(present(d) != Z_OK);

    ZpWindow *second = window(&native);
    ZTEST_CHECK(zr_gpu_set_window(d, &native, 640, 480));
    ZTEST_CHECK(zr_gpu_present_mode(d) >= 0);
    ZTEST_CHECK_EQ(present(d), Z_OK);

    zr_gpu_destroy(d);
    zp_window_destroy(second);
    zp_shutdown();
    ZTEST_END();
}
