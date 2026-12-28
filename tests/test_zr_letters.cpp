/* The sharp letters (zr_letters.h) with Episode I's table of places: sheets made here from another font in place of the
 * game's. No game data and no graphics card. */
#include "x1_letters.h"
#include "zohar/zr_letters.h"
#include "ztest.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include <stb_truetype.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace {

constexpr int kWidth = 640, kHeight = 768, kScale = 4;
using Bytes = std::vector<unsigned char>;

Bytes read(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(in), {});
}

int next(std::string_view &text) {
    const unsigned char first = static_cast<unsigned char>(text[0]);
    const size_t length = first < 0x80 ? 1 : first < 0xE0 ? 2 : 3;
    int code = length == 1 ? first : first & (0x7F >> length);
    for (size_t i = 1; i < length; i++)
        code = code << 6 | (static_cast<unsigned char>(text[i]) & 0x3F);
    text.remove_prefix(length);
    return code;
}

/* A sheet as the console's: letters of 15 pixels, white where covered and nothing elsewhere. */
Bytes old_sheet(const Bytes &ttf, const ZrLetterSheet &s) {
    stbtt_fontinfo font;
    if (!stbtt_InitFont(&font, ttf.data(), 0))
        std::abort();
    int x0, y0, x1, y1;
    stbtt_GetCodepointBox(&font, 'H', &x0, &y0, &x1, &y1);
    const float unit = 14.0f / static_cast<float>(y1);
    Bytes sheet(static_cast<size_t>(kWidth) * kHeight * 4), cell(static_cast<size_t>(s.cell_width) * s.cell_height);
    for (int r = 0; r < s.row_count; r++) {
        std::string_view row = s.rows[r];
        for (int c = 0; !row.empty(); c++) {
            const int code = next(row);
            int left, top, right, bottom;
            stbtt_GetCodepointBitmapBox(&font, code, unit, unit, &left, &top, &right, &bottom);
            if (code == ' ' || stbtt_FindGlyphIndex(&font, code) == 0)
                continue;
            std::fill(cell.begin(), cell.end(), static_cast<unsigned char>(0));
            const int w = std::min(right - left, s.cell_width), h = std::min(bottom - top, s.cell_height - 1);
            const int at_y = std::clamp(18 + top, 0, s.cell_height - h);
            stbtt_MakeCodepointBitmap(&font, cell.data() + static_cast<size_t>(at_y) * s.cell_width + (s.cell_width - w) / 2, w, h,
                                      s.cell_width, unit, unit, code);
            for (int y = 0; y < s.cell_height; y++)
                for (int x = 0; x < s.cell_width; x++) {
                    unsigned char *p = sheet.data() + (static_cast<size_t>(s.top + r * s.cell_height + y) * kWidth + c * s.cell_width + x) * 4;
                    if (cell[static_cast<size_t>(y) * s.cell_width + x] > 100)
                        p[0] = p[1] = p[2] = 255, p[3] = 128;
                }
        }
    }
    return sheet;
}

/* Whether a cell of the large sheet is the old cell enlarged pixel by pixel. */
bool enlarged(const Bytes &old, const Bytes &large, int x, int y, int w, int h) {
    for (int v = y * kScale; v < (y + h) * kScale; v++)
        for (int u = x * kScale; u < (x + w) * kScale; u++)
            if (std::memcmp(&large[(static_cast<size_t>(v) * kWidth * kScale + u) * 4],
                            &old[(static_cast<size_t>(v / kScale) * kWidth + u / kScale) * 4], 4) != 0)
                return false;
    return true;
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2)
        return 1;
    const std::string fonts = std::string(argv[1]) + "/app/ui/fonts/";
    const Bytes other = read(fonts + "Questrial-Regular.ttf");
    ZTEST_CHECK(zr_letters_open(nullptr, 0, 1.0f) == nullptr);
    ZTEST_CHECK(zr_letters_open("not a font file", 15, 1.0f) == nullptr);
    Bytes large(static_cast<size_t>(kWidth) * kScale * kHeight * kScale * 4);
    for (int i = 0; i < X1_LETTER_SHEETS; i++) {
        const ZrLetterSheet &s = x1_letter_sheets[i];
        for (int r = 0; r < s.row_count; r++) { /* no row is wider than the sheet */
            std::string_view row = s.rows[r];
            int columns = 0;
            for (; !row.empty(); columns++)
                next(row);
            ZTEST_CHECK(columns * s.cell_width <= kWidth && s.top + (r + 1) * s.cell_height <= kHeight);
        }
        const Bytes ttf = read(fonts + (s.bold ? "SairaSemiCondensed-Bold.ttf" : "SairaSemiCondensed-Medium.ttf"));
        ZrLetters *letters = zr_letters_open(ttf.data(), ttf.size(), 0.9f);
        ZTEST_CHECK(letters != nullptr);
        if (!letters)
            continue;
        Bytes old = old_sheet(other, s);
        for (int y = 0; y < 48; y++) /* something above the letters, which stays */
            for (int x = 0; x < kWidth; x++)
                old[(static_cast<size_t>(y) * kWidth + x) * 4 + 3] = static_cast<unsigned char>((x * 7 + y * 13) & 127);
        ZTEST_CHECK(zr_letters_draw(letters, &s, kWidth, kHeight, old.data(), kScale, large.data()));
        ZTEST_CHECK(enlarged(old, large, 0, 0, kWidth, s.top));
        /* H is drawn anew, white and as tall as the old one, and nothing where its cell is empty (some of the game's text is
         * drawn without blending, where color shows); the empty cell after Z stays empty. */
        const int hx = 18 * s.cell_width, hy = s.top + 6 * s.cell_height;
        ZTEST_CHECK(!enlarged(old, large, hx, hy, s.cell_width, s.cell_height));
        int top = kHeight * kScale, bottom = 0, soft = 0;
        bool white = true;
        int nothing = 0;
        for (int y = hy * kScale; y < (hy + s.cell_height) * kScale; y++)
            for (int x = hx * kScale; x < (hx + s.cell_width) * kScale; x++) {
                const unsigned char *p = &large[(static_cast<size_t>(y) * kWidth * kScale + x) * 4];
                nothing += p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 0;
                white = white && p[0] == p[1] && p[1] == p[2] && (p[0] == 255 || (p[0] == 0 && p[3] == 0)) && p[3] <= 128;
                soft += p[3] > 0 && p[3] < 128;
                if (p[3] > 64)
                    top = std::min(top, y), bottom = std::max(bottom, y + 1);
            }
        ZTEST_CHECK(white && soft > 0);
        ZTEST_CHECK(nothing > s.cell_width * s.cell_height * kScale * kScale / 4);
        ZTEST_CHECK(std::abs((bottom - top) - 14 * kScale) <= 1);
        ZTEST_CHECK(enlarged(old, large, 5 * s.cell_width, hy + s.cell_height, s.cell_width, s.cell_height));

        /* One letter that is another in the sheet stays, the others are drawn. */
        const auto swap_cells = [&](Bytes &sheet, int c0, int r0, int c1, int r1) {
            for (int y = 0; y < s.cell_height; y++)
                std::swap_ranges(&sheet[(static_cast<size_t>(s.top + r0 * s.cell_height + y) * kWidth + c0 * s.cell_width) * 4],
                                 &sheet[(static_cast<size_t>(s.top + r0 * s.cell_height + y) * kWidth + c0 * s.cell_width) * 4] + s.cell_width * 4,
                                 &sheet[(static_cast<size_t>(s.top + r1 * s.cell_height + y) * kWidth + c1 * s.cell_width) * 4]);
        };
        Bytes one = old;
        swap_cells(one, 11, 6, 10, 6); /* A and the full stop */
        ZTEST_CHECK(zr_letters_draw(letters, &s, kWidth, kHeight, one.data(), kScale, large.data()));
        ZTEST_CHECK(enlarged(one, large, 11 * s.cell_width, hy, s.cell_width, s.cell_height));
        ZTEST_CHECK(!enlarged(one, large, 12 * s.cell_width, hy, s.cell_width, s.cell_height));

        /* A sheet in another order (H at its place, the rest moved) and an empty one are left alone. */
        Bytes moved = old;
        for (int r = 0; r < s.row_count; r++)
            for (int c = 0; c + 1 < 32; c++)
                if (r != 6 || (c != 18 && c != 17))
                    swap_cells(moved, c, r, c + 1, r);
        ZTEST_CHECK(!zr_letters_draw(letters, &s, kWidth, kHeight, moved.data(), kScale, large.data()));
        const Bytes empty(old.size());
        ZTEST_CHECK(!zr_letters_draw(letters, &s, kWidth, kHeight, empty.data(), kScale, large.data()));
        /* A sheet too small for the table is not read past its end. */
        ZTEST_CHECK(!zr_letters_draw(letters, &s, 320, 384, old.data(), kScale, large.data()));
        zr_letters_close(letters);
    }
    zr_letters_close(nullptr);
    ZTEST_END();
}
