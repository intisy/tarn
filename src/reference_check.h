#ifndef TARN_REFERENCE_CHECK_H
#define TARN_REFERENCE_CHECK_H

#include "reference.h"
#include "report.h"

/**
 * Judges the comments of one public file. Refused: `item-without-comment`; and for whatever has parameters and a comment,
 * `param-names-nothing`, `param-repeated`, `param-missing` and `param-unnamed`, a parameter no `@param` could name. Warned:
 * `part-without-comment`, a member or value that neither has a comment nor stands in a code span of its item's, and
 * `not-shown`.
 */
void reference_check(const reference_file *file, report *out);

#endif
