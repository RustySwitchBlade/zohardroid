/* The menus without a graphics device: the launcher gives its device back while it is not in front, and takes another
 * when it returns (zui_set_gpu). A document with a picture from a file and with text
 * must not be laid out before the new device is set, and must look the same on it.
 *
 *     test_zui_device <picture.png> <font file> */
#include "zohar/zlog.h"
#include "zohar/zr_gpu.h"
#include "zohar/zui.h"
#include "ztest.h"

#include <RmlUi/Core.h>

#include <cstdio>

int main(int argc, char **argv) {
    zlog_add_console_sink();
    if (argc < 3)
        return 2;
    ZrGpuDevice *gpu = zr_gpu_create_for_menus(nullptr, 0, 0, ZR_GPU_BACKEND_DEFAULT);
    if (!gpu) {
        std::printf("no graphics device, skipped\n");
        return 77;
    }
    Zui *ui = zui_create(gpu, 640, 480);
    ZTEST_CHECK(ui != nullptr);
    ZTEST_CHECK_EQ(zui_load_font(argv[2], "test", 400, true), Z_OK);
    Rml::ElementDocument *document = static_cast<Rml::Context *>(zui_rml_context(ui))->LoadDocumentFromMemory(
        "<rml><head><style>body { width: 100%; height: 100%; font-family: test; font-size: 20px; color: white; }"
        "</style></head><body><div id=\"frame\"></div><p>Zohar</p></body></rml>");
    ZTEST_CHECK(document != nullptr);
    if (!ui || !document)
        ZTEST_END();
    /* As the launcher's list of achievements makes them. */
    Rml::ElementPtr image = document->CreateElement("img");
    image->SetAttribute("src", Rml::String(argv[1]));
    Rml::Element *shown = document->GetElementById("frame")->AppendChild(std::move(image));
    document->Show();
    const uint32_t draws = zui_build(ui)->op_count;
    const float width = shown->GetOffsetWidth(); /* the picture's own, so it was read */
    ZTEST_CHECK(draws > 0);
    ZTEST_CHECK(width >= 16);

    for (int i = 0; i < 2; i++) {
        zui_set_gpu(ui, nullptr);
        zr_gpu_destroy(gpu);
        gpu = zr_gpu_create_for_menus(nullptr, 0, 0, ZR_GPU_BACKEND_DEFAULT);
        ZTEST_CHECK(gpu != nullptr);
        if (!gpu)
            ZTEST_END();
        zui_set_gpu(ui, gpu);
        /* The same document with the same picture, made on the new device. */
        ZTEST_CHECK_EQ(zui_build(ui)->op_count, draws);
        ZTEST_CHECK(shown->GetOffsetWidth() == width);
        ZTEST_CHECK_EQ(zr_gpu_error_count(gpu), 0);
    }
    zui_destroy(ui);
    zr_gpu_destroy(gpu);
    ZTEST_END();
}
