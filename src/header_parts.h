#ifndef TARN_HEADER_PARTS_H
#define TARN_HEADER_PARTS_H

#include "header_sentence.h"

/** Where the entries of one struct or enum go. */
typedef struct {
    header_reader *reader;
    size_t declaration;
    size_t depth;
} part_target;

/** Reads the values of an enum between two places; returns 0, in the reader's fault, when they are broken. */
int header_values_read(const part_target *target, size_t place, size_t end);
/** Reads the members of a struct between two places, those of a struct inside it one level deeper. */
int header_members_read(const part_target *target, size_t place, size_t end);

#endif
