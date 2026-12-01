#ifndef TARN_RULE_DUPLICATED_H
#define TARN_RULE_DUPLICATED_H

#include "context.h"

/** How many words in a row two sections must share for the run to count as shared text. */
#define DUPLICATED_RUN_WORDS 5
/**
 * A section with fewer runs than this, under about 24 words, is too short for an overlap to mean a description was
 * written twice.
 * @implNote Measured on weivel's nine trees on 2026-12-01: at 8, three one-line READMEs of pass-through folders shared
 * their template sentence at 40% to 54%, which no reader would call one description written twice.
 */
#define DUPLICATED_FEWEST_RUNS 20
/**
 * The share of the shorter section's runs the longer must hold to be warned.
 * @implNote Measured on weivel's nine trees on 2026-12-01 with DUPLICATED_FEWEST_RUNS at 20: 24 pairs at 20%, 6 at 30%,
 * 3 at 36%, 1 at 40% to 46% and none from 50%. The lowest value at which every pair warned was a description written
 * twice is 40; at 36 two pairs of parallel but different descriptions were warned.
 */
#define DUPLICATED_PERCENT 40

/**
 * `section-duplicated` (warning): two sections of the descent tree's current docs whose text overlaps past
 * DUPLICATED_PERCENT, counted as runs of DUPLICATED_RUN_WORDS words outside fenced code and generated blocks. The later
 * section, by path and line, is warned once, naming the earlier one it repeats most.
 */
void rule_duplicated_check(const check_context *context);

#endif
