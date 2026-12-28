/* Sharp Latin letters for a font sheet: the sheet a few times larger, with the letters drawn anew from a font file in the
 * places and widths of the old ones, so that the game sets its lines as before. What has no letter in the table (Japanese
 * letters, signs) is enlarged as it is. Nothing of the game is in the program: the sheet is the player's own. */
#ifndef ZOHAR_ZR_LETTERS_H
#define ZOHAR_ZR_LETTERS_H

#include "zohar/zr.h"

#include <stddef.h>
#include <stdint.h>

ZOHAR_EXTERN_C_BEGIN

/* The Latin letters of one sheet: rows of cells, the first at pixel row top. A row is UTF-8 text with one letter per cell;
 * a space leaves the cell as it is. */
typedef struct ZrLetterSheet {
    const char *path; /* the game path of the font */
    int index;        /* the sheet in it */
    int bold;         /* 1: the bold letters */
    int cell_width, cell_height, top;
    const char *const *rows;
    int row_count;
} ZrLetterSheet;

typedef struct ZrLetters ZrLetters;

/* The letters of a font file (TrueType, its bytes are kept), null when it cannot be read. follow: how far a letter takes
 * the width of the old one, 0 its own to 1 the old one's. */
ZrLetters *zr_letters_open(const void *ttf, size_t size, float follow);
void zr_letters_close(ZrLetters *letters);

/* Draws sheet, width by height RGBA pixels with 128 for opaque, scale times as large into out. The letters are white. A new
 * letter unlike the one in its cell is left out. False, with out not to be used, when the sheet is not the one of the table:
 * no capital H at its place, by which the height and the line are found, or the letters on the whole unlike.
 * Safe from several threads. */
bool zr_letters_draw(const ZrLetters *letters, const ZrLetterSheet *sheet, int width, int height, const uint8_t *rgba,
                     int scale, uint8_t *out);

/* Has the letter sheets of the table (which must live as long as the context) drawn with sharp letters from now on, unless
 * a replacement holds the sheet (zr_context_set_image_files). bold and thin are the letters of the sheets' two kinds, the
 * context's own from here on; null for none, and count 0 to stop. A sheet that is not the table's stays as it is. Before
 * the game makes its images. */
void zr_context_set_letters(ZrContext *c, ZrLetters *bold, ZrLetters *thin, const ZrLetterSheet *sheets, int count);

ZOHAR_EXTERN_C_END

#endif
