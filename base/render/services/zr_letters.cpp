/* Sharp Latin letters for a font sheet, see zr_letters.h. */
#include "zohar/zr_letters.h"

#include <algorithm>
#include <cmath>
#include <cstring>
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

struct ZrLetters {
    std::vector<unsigned char> file;
    stbtt_fontinfo font = {};
    float follow = 0.0f;
};

namespace {

constexpr int kWhite = 200;   /* a pixel of a letter; its shadow and soft edges are darker */
constexpr int kOpaque = 128;
/* Likeness. On the disc's own sheets the letters have 0.92 and 0.95 on average (the thin and the bold ones) and all but five
 * signs more than 0.5. With the table moved by one cell the average is 0.70 and 0.78. */
constexpr float kAlike = 0.5f;       /* a letter below it is left out */
constexpr float kSheetAlike = 0.86f; /* a sheet whose average is below it is another one */

struct Box {
    int x0, y0, x1, y1; /* in the cell, the end excluded */
};

/* The next letter of UTF-8 text, 0 at its end. */
int next_letter(std::string_view &text) {
    if (text.empty())
        return 0;
    const unsigned char first = static_cast<unsigned char>(text[0]);
    const size_t length = first < 0x80 ? 1 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : 4;
    int code = length == 1 ? first : first & (0x7F >> length);
    for (size_t i = 1; i < length && i < text.size(); i++)
        code = code << 6 | (static_cast<unsigned char>(text[i]) & 0x3F);
    text.remove_prefix(std::min(length, text.size()));
    return code;
}

/* A letter or digit follows the width of the old one, a sign keeps its shape. */
bool is_letter(int code) {
    return (code >= '0' && code <= '9') || (code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z') ||
           (code >= 0xC0 && code != 0xD7 && code != 0xF7 && code < 0x2000) || code == 0xFB01 || code == 0xFB02;
}

bool find_box(const ZrLetterSheet &s, int width, int height, const uint8_t *rgba, int column, int row, Box *out) {
    const int left = column * s.cell_width, top = s.top + row * s.cell_height;
    if (left + s.cell_width > width || top < 0 || top + s.cell_height > height)
        return false;
    Box b = {s.cell_width, s.cell_height, 0, 0};
    for (int y = 0; y < s.cell_height; y++)
        for (int x = 0; x < s.cell_width; x++) {
            const uint8_t *p = rgba + (static_cast<size_t>(top + y) * width + left + x) * 4;
            if (p[3] == 0 || p[0] < kWhite)
                continue;
            b = {std::min(b.x0, x), std::min(b.y0, y), std::max(b.x1, x + 1), std::max(b.y1, y + 1)};
        }
    *out = b;
    return b.x1 > b.x0;
}

/* How much of the new letter lies on the old one and of the old on the new, the lesser of the two, 0 to 1, with a pixel of
 * play. It tells the sheet of another alphabet or arrangement (the Japanese disc, a translation) from the one of the table:
 * a letter unlike the old one is not drawn. */
float likeness(const ZrLetterSheet &s, int width, const uint8_t *rgba, int column, int row, int scale,
               const std::vector<unsigned char> &cell) {
    const int w = s.cell_width, h = s.cell_height;
    std::vector<uint8_t> marks(static_cast<size_t>(w) * h); /* bit 0 the old letter, bit 1 the new one */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t *p = rgba + (static_cast<size_t>(s.top + row * h + y) * width + column * w + x) * 4;
            int sum = 0;
            for (int v = 0; v < scale; v++)
                for (int u = 0; u < scale; u++)
                    sum += cell[static_cast<size_t>(y * scale + v) * w * scale + x * scale + u];
            marks[static_cast<size_t>(y) * w + x] =
                static_cast<uint8_t>((p[3] != 0 && p[0] >= kWhite ? 1 : 0) | (sum > 90 * scale * scale ? 2 : 0));
        }
    int all[2] = {0, 0}, met[2] = {0, 0};
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int near = 0;
            for (int v = std::max(0, y - 1); v <= std::min(h - 1, y + 1); v++)
                for (int u = std::max(0, x - 1); u <= std::min(w - 1, x + 1); u++)
                    near |= marks[static_cast<size_t>(v) * w + u];
            const int here = marks[static_cast<size_t>(y) * w + x];
            for (int k = 0; k < 2; k++)
                if (here & (1 << k)) {
                    all[k]++;
                    met[k] += (near & (2 >> k)) != 0;
                }
        }
    if (all[0] == 0 || all[1] == 0)
        return 0.0f;
    return std::min(static_cast<float>(met[0]) / static_cast<float>(all[0]),
                    static_cast<float>(met[1]) / static_cast<float>(all[1]));
}

/* The box of a letter by the table, false when the table or the sheet has none. */
bool find_letter(const ZrLetterSheet &s, int width, int height, const uint8_t *rgba, int letter, Box *out) {
    for (int r = 0; r < s.row_count; r++) {
        std::string_view row = s.rows[r];
        int column = 0;
        for (int code; (code = next_letter(row)) != 0; column++)
            if (code == letter)
                return find_box(s, width, height, rgba, column, r, out);
    }
    return false;
}

/* How much wider a letter is drawn than the font has it, for an old one of old_width large pixels. Measured with the room
 * the font leaves beside the letter, so that some of it stays free. */
float widening(const ZrLetters &l, int glyph, float unit, float old_width) {
    int x0 = 0, y0, x1 = 0, y1, advance = 0, bearing = 0;
    stbtt_GetGlyphHMetrics(&l.font, glyph, &advance, &bearing);
    stbtt_GetGlyphBox(&l.font, glyph, &x0, &y0, &x1, &y1);
    const float own = static_cast<float>(std::max(advance, x1) - std::min(0, x0)) * unit;
    return own > 0.0f ? 1.0f + (std::clamp(old_width / own, 0.72f, 1.45f) - 1.0f) * l.follow : 1.0f;
}

} // namespace

ZrLetters *zr_letters_open(const void *ttf, size_t size, float follow) {
    if (!ttf || size < 12)
        return nullptr;
    ZrLetters *l = new ZrLetters;
    l->file.assign(static_cast<const unsigned char *>(ttf), static_cast<const unsigned char *>(ttf) + size);
    l->follow = std::clamp(follow, 0.0f, 1.0f);
    const int start = stbtt_GetFontOffsetForIndex(l->file.data(), 0);
    if (start < 0 || !stbtt_InitFont(&l->font, l->file.data(), start)) {
        delete l;
        return nullptr;
    }
    return l;
}

void zr_letters_close(ZrLetters *letters) {
    delete letters;
}

bool zr_letters_draw(const ZrLetters *letters, const ZrLetterSheet *sheet, int width, int height, const uint8_t *rgba,
                     int scale, uint8_t *out) {
    if (!letters || !sheet || !rgba || !out || width <= 0 || height <= 0 || scale < 1)
        return false;
    const ZrLetterSheet &s = *sheet;
    /* The height of a capital and the line the letters stand on, by the old H. */
    Box capital, small;
    if (!find_letter(s, width, height, rgba, 'H', &capital))
        return false;
    int hx0, hy0, hx1, hy1;
    if (!stbtt_GetCodepointBox(&letters->font, 'H', &hx0, &hy0, &hx1, &hy1) || hy1 <= 0)
        return false;
    const float capital_height = static_cast<float>((capital.y1 - capital.y0) * scale);
    const float unit = capital_height / static_cast<float>(hy1);
    const float stroke = find_letter(s, width, height, rgba, 'n', &small)
                             ? widening(*letters, stbtt_FindGlyphIndex(&letters->font, 'n'), unit,
                                        static_cast<float>((small.x1 - small.x0) * scale))
                             : 1.0f;
    const int line = capital.y1 * scale;                    /* from the top of the cell */
    const int cell_w = s.cell_width * scale, cell_h = s.cell_height * scale;
    const float room = static_cast<float>(cell_h - line) - 1.0f; /* below the line */

    const size_t stride = static_cast<size_t>(width) * scale * 4;
    for (int y = 0; y < height; y++) {
        uint8_t *to = out + static_cast<size_t>(y) * scale * stride;
        const uint8_t *from = rgba + static_cast<size_t>(y) * width * 4;
        for (int x = 0; x < width; x++)
            for (int k = 0; k < scale; k++)
                std::memcpy(to + (static_cast<size_t>(x) * scale + k) * 4, from + static_cast<size_t>(x) * 4, 4);
        for (int k = 1; k < scale; k++)
            std::memcpy(to + static_cast<size_t>(k) * stride, to, stride);
    }

    std::vector<unsigned char> cell(static_cast<size_t>(cell_w) * cell_h);
    int tried = 0;
    float alike = 0.0f;
    for (int r = 0; r < s.row_count; r++) {
        std::string_view row = s.rows[r];
        int column = 0;
        for (int code; (code = next_letter(row)) != 0; column++) {
            Box old;
            int x0, y0, x1, y1;
            const int glyph = code == ' ' ? 0 : stbtt_FindGlyphIndex(&letters->font, code);
            if (glyph == 0 || !find_box(s, width, height, rgba, column, r, &old) ||
                !stbtt_GetGlyphBox(&letters->font, glyph, &x0, &y0, &x1, &y1) || x1 <= x0)
                continue;
            stbtt_vertex *shape = nullptr;
            const int points = stbtt_GetGlyphShape(&letters->font, glyph, &shape);
            if (points <= 0)
                continue;
            const float own = static_cast<float>(x1 - x0) * unit;
            float wide = 1.0f;
            if (is_letter(code)) /* i, l and the like are little more than a stroke, which is to be as thick as the others' */
                wide = own < 0.4f * capital_height ? stroke
                                                   : widening(*letters, glyph, unit, static_cast<float>((old.x1 - old.x0) * scale));
            wide = std::min(wide, static_cast<float>(cell_w) / own);
            /* A tail that does not fit under the line is drawn shorter, not cut off. */
            const float below = static_cast<float>(-y0) * unit;
            if (below > room && room > 0.0f) {
                const float shorter = room / below;
                const auto lift = [shorter](stbtt_vertex_type &y) {
                    if (y < 0)
                        y = static_cast<stbtt_vertex_type>(std::lround(static_cast<float>(y) * shorter));
                };
                for (int i = 0; i < points; i++) {
                    lift(shape[i].y);
                    lift(shape[i].cy);
                    if (shape[i].type == STBTT_vcubic)
                        lift(shape[i].cy1);
                }
            }
            const float drawn = own * wide, middle = static_cast<float>(old.x0 + old.x1) * 0.5f * static_cast<float>(scale);
            const float left = std::clamp(middle - drawn * 0.5f, 0.0f, std::max(0.0f, static_cast<float>(cell_w) - drawn));
            std::fill(cell.begin(), cell.end(), static_cast<unsigned char>(0));
            stbtt__bitmap bitmap = {cell_w, cell_h, cell_w, cell.data()};
            stbtt_Rasterize(&bitmap, 0.35f, shape, points, unit * wide, unit, left - static_cast<float>(x0) * unit * wide,
                            static_cast<float>(line), 0, 0, 1, nullptr);
            stbtt_FreeShape(&letters->font, shape);
            tried++;
            const float like = likeness(s, width, rgba, column, r, scale, cell);
            alike += like;
            if (like < kAlike)
                continue;
            /* White as far as a filter reaches past the letter's edge, and black where the cell is empty: the game draws some
             * text without blending, where an empty texel shows its color. */
            const auto near_letter = [&](int x, int y) {
                for (int v = std::max(0, y - 1); v <= std::min(cell_h - 1, y + 1); v++)
                    for (int u = std::max(0, x - 1); u <= std::min(cell_w - 1, x + 1); u++)
                        if (cell[static_cast<size_t>(v) * cell_w + u])
                            return true;
                return false;
            };
            for (int y = 0; y < cell_h; y++) {
                uint8_t *to = out + (static_cast<size_t>((s.top + r * s.cell_height) * scale + y)) * stride +
                              static_cast<size_t>(column) * cell_w * 4;
                for (int x = 0; x < cell_w; x++, to += 4) {
                    to[0] = to[1] = to[2] = near_letter(x, y) ? 255 : 0;
                    to[3] = static_cast<uint8_t>((cell[static_cast<size_t>(y) * cell_w + x] * kOpaque + 127) / 255);
                }
            }
        }
    }
    return tried > 0 && alike >= kSheetAlike * static_cast<float>(tried);
}
