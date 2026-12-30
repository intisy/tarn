#ifndef TARN_REFERENCE_CHECK_H
#define TARN_REFERENCE_CHECK_H

#include "reference.h"
#include "report.h"

/**
 * Judges the comments of one public file. Refused: `item-without-comment`,
 * `param-names-nothing`, and `too-many-steps` past what reference_work_for allows. Warned:
 * `param-repeated`; `param-unnamed`, a parameter no `@param` could name; `param-missing`, once with how many there are;
 * `part-without-comment`, a member or value that neither has a comment nor stands in a code span of its item's; and
 * `not-shown`.
 */
void reference_check(const reference_file *file, report *out);

#endif
