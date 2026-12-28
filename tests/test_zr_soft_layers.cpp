/* Soft copies of the picture over itself, as Episode I's defocus effects lay them: each a capture of the picture and a
 * draw that mixes it back moved by a pixel, behind a depth. The picture that comes out is compared with one computed
 * here layer by layer from the picture before. The renderer draws such layers one by one, or together on a phone
 * (ZOHAR_SOFT_LAYERS); the test runs both ways and says how many passes the device began. Two or three of the usual pairs
 * are one blur there (ZOHAR_SOFT_RUN), which takes a neighbour of another depth for one of the pixel's own: that one is
 * compared where the texels it reads lie at one depth. */
#include "zohar/zlog.h"
#include "zohar/zr.h"
#include "zohar/zr_gpu.h"
#include "zohar/zr_phone.h"
#include "ztest.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr int kWidth = ZR_GAME_WIDTH, kHeight = ZR_GAME_HEIGHT, kTile = 32;
ZrContext *ctx;

struct Layer {
    int right, down; /* pixels the copy is moved by */
    uint32_t z;
    int alpha; /* 128 is 1.0 */
};

uint32_t next_random(uint32_t &seed) {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

/* The depth of a tile: the layers' own depths and the steps beside them are among them. */
uint32_t tile_depth(int x, int y) {
    const uint32_t depths[] = {100, 1500, 2000, 2001, 2999, 3000, 4999, 5000, 5001, 9000, 200000, 16000000};
    return depths[static_cast<size_t>(x * 5 + y * 7) % (sizeof(depths) / sizeof(depths[0]))];
}

std::vector<uint8_t> read_picture() {
    std::vector<uint8_t> out(static_cast<size_t>(kWidth) * kHeight * 4);
    ZTEST_CHECK_EQ(zr_target_read_from(ctx, ZR_SOURCE_FRAME, 0, 0, 0, kWidth, kHeight, out.data()), Z_OK);
    return out;
}

/* The picture in tiles, each at a depth of its own. */
void draw_tiles(ZrFrame *f, ZrImage *image) {
    ZrState state;
    zr_clear(f, 1, 1, 0);
    zr_state_default(&state);
    state.texture.kind = ZR_TEXTURE_IMAGE;
    state.texture.image = image;
    state.texture_function = ZR_TFX_DECAL;
    state.depth_test = ZR_DEPTH_ALWAYS;
    state.depth_write = 1;
    zr_2d_set_state(f, &state);
    for (int y = 0; y < kHeight; y += kTile)
        for (int x = 0; x < kWidth; x += kTile) {
            const uint32_t z = tile_depth(x / kTile, y / kTile);
            const float u = 1.0f / kWidth, v = 1.0f / kHeight;
            const Zr2dVertex corners[2] = {
                {x * 16, y * 16, z, 0x80808080u, static_cast<float>(x) * u, static_cast<float>(y) * v, 1.0f, 255},
                {(x + kTile) * 16, (y + kTile) * 16, z, 0x80808080u, static_cast<float>(x + kTile) * u,
                 static_cast<float>(y + kTile) * v, 1.0f, 255}};
            zr_2d_sprite(f, corners);
        }
}

/* One layer the way DefocusMainType01 draws it. */
void draw_layer(ZrFrame *f, const Layer &layer, int slot, bool for_frame) {
    ZrState state;
    if (for_frame)
        zr_target_capture_for_frame(f, slot);
    else
        zr_target_capture(f, slot);
    zr_state_default(&state);
    state.blend = ZR_BLEND_NORMAL;
    state.depth_test = ZR_DEPTH_GREATER;
    state.depth_write = 0;
    state.area_scaled = 1;
    state.texture.kind = ZR_TEXTURE_CAPTURE;
    state.texture.slot = slot;
    state.texture_function = ZR_TFX_MODULATE;
    state.texture_alpha = 0;
    state.filter_linear = 1;
    zr_2d_set_state(f, &state);
    const uint32_t color = 0x00808080u | static_cast<uint32_t>(layer.alpha) << 24;
    const int x = -8 + layer.right * 16, y = -9 + layer.down * 16;
    const Zr2dVertex corners[2] = {{x, y, layer.z, color, 0.0f, 0.0f, 1.0f, 255},
                                   {x + kWidth * 16, y + kHeight * 16, layer.z, color, 1.0f, 1.0f, 1.0f, 255}};
    zr_2d_sprite(f, corners);
}

/* A phone's target holds whole levels (ZOHAR_SMALL_TARGET), so each layer rounds there, as it did on the console. */
bool small_target() {
    return zr_phone_way("ZOHAR_SMALL_TARGET");
}

/* The same on a picture of numbers, 0 to 1, red green blue alpha. */
void compute_layer(std::vector<double> &picture, const Layer &layer) {
    const std::vector<double> before = picture;
    const auto level = [&](int x, int y, int k) {
        x = std::clamp(x, 0, kWidth - 1);
        y = std::clamp(y, 0, kHeight - 1);
        return std::floor(before[static_cast<size_t>(y * kWidth + x) * 4 + static_cast<size_t>(k)] * 255.0 + 0.5) / 255.0;
    };
    const double a = layer.alpha / 128.0;
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++) {
            /* The rectangle from half a pixel (and a sixteenth) before the picture covers these pixels. */
            if (x < layer.right || x >= kWidth + layer.right || y < layer.down || y >= kHeight + layer.down)
                continue;
            if (layer.z <= tile_depth(x / kTile, y / kTile))
                continue;
            double *p = &picture[static_cast<size_t>(y * kWidth + x) * 4];
            for (int k = 0; k < 3; k++) {
                /* The texel moved, with a sixteenth of the one below it. */
                const double copy = level(x - layer.right, y - layer.down, k) * 15.0 / 16.0 +
                                    level(x - layer.right, y - layer.down + 1, k) / 16.0;
                p[k] = copy * a + p[k] * (1.0 - a);
                if (small_target())
                    p[k] = std::floor(p[k] * 255.0 + 0.5) / 255.0;
            }
            p[3] = a;
        }
}

struct Result {
    int worst = 0;
    int ramps = 0, noise = 0; /* the worst among the pixels whose neighbours lie at one depth, in each half of the picture */
    size_t off = 0;
    uint64_t passes = 0;
};

/* Draws the layers over the picture and compares. after: draws the slot once more after them, so that it is needed. */
Result run(ZrImage *image, const std::vector<Layer> &layers, bool for_frame, bool after) {
    ZrFrame *f = zr_frame_begin(ctx);
    draw_tiles(f, image);
    zr_frame_submit(f);
    const std::vector<uint8_t> start = read_picture();
    std::vector<double> want(start.size());
    for (size_t i = 0; i < start.size(); i++)
        want[i] = start[i] / 255.0;
    std::vector<double> last = want;
    for (const Layer &layer : layers) {
        last = want;
        compute_layer(want, layer);
    }
    f = zr_frame_begin(ctx);
    draw_tiles(f, image);
    for (const Layer &layer : layers)
        draw_layer(f, layer, 2, for_frame);
    if (after) {
        /* The slot holds the picture before the last layer: its upper left tile again, over the lower right one. */
        ZrState state;
        zr_state_default(&state);
        state.texture.kind = ZR_TEXTURE_CAPTURE;
        state.texture.slot = 2;
        state.texture_function = ZR_TFX_DECAL;
        zr_2d_set_state(f, &state);
        const Zr2dVertex corners[2] = {
            {(kWidth - kTile) * 16, (kHeight - kTile) * 16, 0, 0x80808080u, 0.0f, 0.0f, 1.0f, 255},
            {kWidth * 16, kHeight * 16, 0, 0x80808080u, static_cast<float>(kTile) / kWidth,
             static_cast<float>(kTile) / kHeight, 1.0f, 255}};
        zr_2d_sprite(f, corners);
        for (int y = 0; y < kTile; y++)
            for (int x = 0; x < kTile; x++)
                for (int k = 0; k < 4; k++)
                    want[static_cast<size_t>((kHeight - kTile + y) * kWidth + kWidth - kTile + x) * 4 +
                         static_cast<size_t>(k)] = last[static_cast<size_t>(y * kWidth + x) * 4 + static_cast<size_t>(k)];
    }
    const uint64_t passes = zr_gpu_passes_begun();
    zr_frame_submit(f);
    const std::vector<uint8_t> got = read_picture();
    Result r;
    r.passes = zr_gpu_passes_begun() - passes;
    for (size_t i = 0; i < got.size(); i++) {
        const int off = std::abs(got[i] - static_cast<int>(std::floor(want[i] * 255.0 + 0.5)));
        if (off > 2 && r.worst <= 2)
            std::printf("  pixel (%d, %d) part %d is %d, computed %.3f\n", static_cast<int>(i / 4) % kWidth,
                        static_cast<int>(i / 4) / kWidth, static_cast<int>(i % 4), got[i], want[i] * 255.0);
        const int x = static_cast<int>(i / 4) % kWidth, y = static_cast<int>(i / 4) / kWidth;
        if (x % kTile >= 4 && y % kTile >= 4 && y % kTile < kTile - 3) {
            int &inside = ((x / 64) + (y / 64)) & 1 ? r.noise : r.ramps;
            inside = std::max(inside, off);
        }
        r.worst = std::max(r.worst, off);
        r.off += off != 0;
    }
    return r;
}

void check(ZrImage *image, const char *name, const std::vector<Layer> &layers, bool joined, bool for_frame = true,
           bool after = false, bool pairs = false) {
    const Result r = run(image, layers, for_frame, after);
    std::printf("%s: %zu layers, %llu passes, %zu of %d parts off, by %d levels at most (inside a depth %d, noise %d)\n",
                name, layers.size(), static_cast<unsigned long long>(r.passes), r.off, kWidth * kHeight * 4, r.worst, r.ramps,
                r.noise);
    /* Two: the device rounds each layer in the target's half floats, and a level decides which way the next one's copy
     * rounds. Three over whole levels, where each layer's sum rounds as well. */
    const bool one_blur = pairs && small_target() && zr_phone_way("ZOHAR_SOFT_LAYERS") && zr_phone_way("ZOHAR_SOFT_PAIRS") &&
                          zr_phone_way("ZOHAR_SOFT_RUN");
    if (one_blur) {
        ZTEST_CHECK(r.passes < layers.size() / 2 + 3);
        ZTEST_CHECK(r.ramps <= 2);
        ZTEST_CHECK(r.noise <= 9); /* single pixels of any color beside one another: no game's picture */
        return;
    }
    ZTEST_CHECK(r.worst <= (small_target() ? 3 : 2));
    /* Drawn one by one a layer takes two passes, the copy and the draw; together two layers take one. */
    if (zr_phone_way("ZOHAR_SOFT_LAYERS") && joined)
        ZTEST_CHECK(r.passes < layers.size() + 3);
    else
        ZTEST_CHECK(r.passes >= layers.size() * 2);
}

} // namespace

int main(int argc, char **argv) {
    zlog_add_console_sink();
    const std::string backend = argc > 2 ? argv[2] : "default";
    ZrContextDesc desc = {};
    desc.backend = backend == "vulkan" ? ZR_GPU_BACKEND_VULKAN : ZR_GPU_BACKEND_DEFAULT;
    desc.window_width = 1920;
    desc.window_height = 1080;
    ctx = zr_context_create(&desc);
    if (!ctx) {
        std::printf("no device for backend '%s', skipped\n", backend.c_str());
        return 77;
    }
    /* Half a picture of ramps, half of single pixels of any color, with any alpha. */
    ZrImage *image = zr_image_create(ctx, kWidth, kHeight);
    std::vector<uint8_t> texels(static_cast<size_t>(kWidth) * kHeight * 4);
    uint32_t seed = 7;
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++) {
            uint8_t *t = &texels[static_cast<size_t>(y * kWidth + x) * 4];
            const bool noise = ((x / 64) + (y / 64)) & 1;
            t[0] = static_cast<uint8_t>(noise ? next_random(seed) : static_cast<uint32_t>(x / 2));
            t[1] = static_cast<uint8_t>(noise ? next_random(seed) : static_cast<uint32_t>(y / 2));
            t[2] = static_cast<uint8_t>(noise ? next_random(seed) : static_cast<uint32_t>((x + y) / 4));
            t[3] = static_cast<uint8_t>(next_random(seed) % 129);
        }
    zr_image_update(image, texels.data());

    const std::vector<Layer> field = {{1, 0, 5000, 64}, {0, 1, 5000, 64}, {1, 0, 3000, 64},
                                      {0, 1, 3000, 64}, {1, 0, 2000, 64}, {0, 1, 2000, 64}};
    check(image, "a field's six", field, true, true, false, true);
    check(image, "the same, the near ones last", {{1, 0, 2000, 64}, {0, 1, 2000, 64}, {1, 0, 3000, 64}, {0, 1, 3000, 64},
                                                  {1, 0, 5000, 64}, {0, 1, 5000, 64}}, true, true, false, true);
    check(image, "two", {{1, 0, 5000, 64}, {0, 1, 5000, 64}}, true);
    check(image, "three", {{1, 0, 5000, 64}, {0, 1, 9001, 64}, {1, 0, 3000, 64}}, true);
    check(image, "nearer ones last", {{1, 0, 1500, 64}, {0, 1, 1500, 64}, {1, 0, 2500, 64}, {0, 1, 5000, 64}}, true);
    check(image, "two pairs", {{1, 0, 1500, 64}, {0, 1, 1500, 64}, {1, 0, 9000, 64}, {0, 1, 9000, 64}}, true, true, false, true);
    check(image, "two pairs of another alpha", {{1, 0, 1500, 40}, {0, 1, 1500, 40}, {1, 0, 9000, 40}, {0, 1, 9000, 40}}, true, true,
          false, true);
    check(image, "other ways and steps", {{-1, 0, 5000, 96}, {0, -1, 5000, 96}, {3, -2, 16000001, 96}, {-2, 5, 9001, 96}},
          true);
    check(image, "behind near depths", {{1, 0, 16000001, 64}, {0, 1, 16000000, 64}, {1, 0, 200001, 64}, {0, 1, 200000, 64}},
          true);
    check(image, "one over all", {{0, 0, 16777215, 32}, {2, 2, 16777215, 32}, {0, 1, 16777215, 32}}, true);
    check(image, "nine", {{1, 0, 5000, 64}, {0, 1, 5000, 64}, {1, 0, 3000, 64}, {0, 1, 3000, 64}, {1, 0, 2000, 64},
                          {0, 1, 2000, 64}, {1, 0, 1501, 64}, {0, 1, 1501, 64}, {1, 0, 101, 64}}, true, true, false, true);
    /* Not together: a layer alone, alphas that differ, and a copy that is read again. */
    check(image, "one", {{1, 0, 5000, 64}}, false);
    check(image, "different alphas", {{1, 0, 5000, 64}, {0, 1, 5000, 32}, {1, 0, 5000, 64}}, false);
    check(image, "the copy read later", field, false, true, true);
    check(image, "the copy kept for the next frame", field, false, false);
    /* An effect that needs half floats changes the target's format under a picture that nobody draws anew, as in a pause:
     * it stays where it is. */
    ZrFrame *f = zr_frame_begin(ctx);
    draw_tiles(f, image);
    zr_frame_submit(f);
    const std::vector<uint8_t> before = read_picture();
    ZrPictureOptions options = {};
    options.antialiasing = ZR_ANTIALIASING_SMAA;
    zr_context_set_picture_options(ctx, &options);
    zr_frame_submit(zr_frame_begin(ctx));
    const std::vector<uint8_t> after = read_picture();
    int moved = 0;
    for (size_t i = 0; i < before.size(); i++)
        moved = std::max(moved, std::abs(before[i] - after[i]));
    std::printf("the picture under a change of format: %d levels off at most\n", moved);
    ZTEST_CHECK(moved <= 1);
    zr_image_destroy(image);
    zr_context_destroy(ctx);
    ZTEST_END();
}
