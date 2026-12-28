/* Where the Latin letters lie in the sheets of Episode I's fonts, for the sharp letters (zohar/zr_letters.h): the last rows
 * of sheet 3 of data\font0.tex (the bold letters, of the subtitles) and of data\font1.tex (the thin ones, of the dialogue
 * and the menus). A cell is 20 by 24 pixels. The two differ in the order of the accents, the bold capital E has none, and
 * the bold quotes are curved. Signs that are not here (the marks of the units, the arrows) stay as they are. */
#include "x1_letters.h"

#define SIGNS(quotes)                                                                                                   \
    "|£¥ƒ$¢€   @  †‡§¶*!¡?¿.,;:" quotes "‘’“”", ",„  <>«»()[]{}|  /\\·", "  #%‰~         Þþß Šš±   =-+×÷", " êé&$ðµ¼½¾¤¦",       \
        "0123456789.ABCDEFGHIJKLMNOPQRSTU", "VWXYZ abcdefghijklmnopqrstuvwxyz"

static const char *const bold_rows[] = {"ÆÀÂÄÁÅÃÇEEEEÌÎÏÍÐÑŒÒÔÖÓÕØÙÛÜÚÝŸ", "æàâäáåãçèêëéﬁﬂìîïíñœòôöóõøùûüúýÿ", SIGNS("’”")};
static const char *const thin_rows[] = {"ÆÀÂÄÁÅÃÇÉÊËÈÍÎÏÌÐÑŒÓÔÖÒÕØÚÛÜÙÝŸ", "æàâäáåãçéêëèﬁﬂíîïìñœóôöòõøúûüùýÿ", SIGNS("'\"")};

#define ROWS(rows) rows, (int)(sizeof(rows) / sizeof(rows[0]))

const ZrLetterSheet x1_letter_sheets[X1_LETTER_SHEETS] = {
    {"data\\font0.tex", 3, 1, 20, 24, 528, ROWS(bold_rows)},
    {"data\\font1.tex", 3, 0, 20, 24, 528, ROWS(thin_rows)},
};
