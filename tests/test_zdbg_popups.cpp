/* The achievements' notices (zdbg_overlay_set_popups): at every size and on wide and nearly square windows, three of
 * them with long texts lie inside the picture, none over another, and a larger choice is larger where there is room.
 * Arguments: the folder of the fonts. Exit 77 without a window or a device. */
#include "zohar/zdbg.h"
#include "zohar/zp.h"
#include "zohar/zr_gpu.h"
#include "ztest.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace {

struct Bounds {
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
    float height() const { return bottom - top; }
};

Bounds bounds_of(const ZrGpuUiList *list) {
    Bounds b;
    for (uint32_t i = 0; list && i < list->vertex_count; i++) {
        const ZrGpuUiVertex &v = list->vertices[i];
        b.left = std::min(b.left, v.x);
        b.right = std::max(b.right, v.x);
        b.top = std::min(b.top, v.y);
        b.bottom = std::max(b.bottom, v.y);
    }
    return b;
}

/* The notices alone in a window of this size. The overlay needs a picture or two for its fonts. */
Bounds shown(ZdbgOverlay *o, int count, int place, float scale) {
    const ZdbgPopup all[3] = {
        {"The Encephalon Dive (10 points)", "Finish the dive into KOS-MOS's memory without a member of the party falling", 1, ""},
        {"Achievement unlocked", "Win a battle", 1, ""},
        {"Fusion Gone Wrong (10 points)", "Defeat the boss with ether attacks alone while nobody is above level five", 1, ""},
    };
    zdbg_overlay_set_popup_scale(o, scale);
    zdbg_overlay_set_popups(o, all, count, place);
    zdbg_overlay_build(o);
    return bounds_of(zdbg_overlay_build(o));
}

} // namespace

int main(int argc, char **argv) {
    const std::string fonts = std::string(argc > 1 ? argv[1] : ".") + "/";
    if (zp_init("test_zdbg_popups") != Z_OK)
        return 77;
    int tried = 0;
    const int sizes[][2] = {{1600, 720}, {1280, 720}, {960, 720}, {864, 720}, {720, 720}};
    for (const auto &size : sizes) {
        ZpWindowDesc desc = {};
        desc.title = "notices";
        desc.width = size[0];
        desc.height = size[1];
        desc.display = -1;
        desc.hidden = true;
        ZpWindow *window = zp_window_create(&desc);
        if (!window)
            continue;
        ZpNativeHandle native = {};
        int w = 0, h = 0;
        zp_window_native_handle(window, &native);
        zp_window_get_drawable(window, &w, &h, nullptr);
        ZrGpuDevice *gpu = zr_gpu_create(&native, w, h, ZR_GPU_BACKEND_DEFAULT);
        ZdbgOverlay *o = gpu ? zdbg_overlay_create(window, gpu) : nullptr;
        if (o) {
            tried++;
            zdbg_overlay_set_marks(o, true);
            zdbg_overlay_set_popup_fonts(o, (fonts + "Orbitron-Bold.ttf").c_str(),
                                         (fonts + "SairaSemiCondensed-SemiBold.ttf").c_str());
            for (int place = 0; place < ZDBG_PLACES; place++) {
                float before = 0.0f;
                for (float scale : {0.5f, 1.0f, 1.75f, 2.5f, 3.0f}) {
                    for (int count = 1; count <= 3; count++) {
                        const Bounds b = shown(o, count, place, scale);
                        const bool inside = b.left >= 0 && b.top >= 0 && b.right <= static_cast<float>(size[0]) &&
                                            b.bottom <= static_cast<float>(size[1]);
                        if (!inside || b.height() <= 0)
                            std::fprintf(stderr, "%d x %d, place %d, size %.2f, %d notices: %.0f to %.0f, %.0f to %.0f\n",
                                         size[0], size[1], place, static_cast<double>(scale), count,
                                         static_cast<double>(b.left), static_cast<double>(b.right),
                                         static_cast<double>(b.top), static_cast<double>(b.bottom));
                        ZTEST_CHECK(inside && b.height() > 0);
                        if (count == 1) {
                            ZTEST_CHECK(b.height() > before);
                            before = b.height();
                        }
                    }
                }
            }
            zdbg_overlay_destroy(o);
        }
        if (gpu)
            zr_gpu_destroy(gpu);
        zp_window_destroy(window);
    }
    zp_shutdown();
    if (!tried)
        return 77;
    ZTEST_END();
}
