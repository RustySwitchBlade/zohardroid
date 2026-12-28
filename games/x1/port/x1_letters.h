/* The Latin letters of Episode I's fonts, see x1_letters.c. */
#ifndef X1_LETTERS_H
#define X1_LETTERS_H

#include "zohar/zr_letters.h"

ZOHAR_EXTERN_C_BEGIN
enum { X1_LETTER_SHEETS = 2 };
extern const ZrLetterSheet x1_letter_sheets[X1_LETTER_SHEETS];
ZOHAR_EXTERN_C_END

#endif
