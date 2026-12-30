#ifndef TARN_REFERENCE_PAGE_H
#define TARN_REFERENCE_PAGE_H

#include "reference.h"
#include "report.h"

/** The most bytes a page may hold. */
#define REFERENCE_MAXIMUM_PAGE_BYTES (32u * 1024u * 1024u)
/** The page that lists the others. */
#define REFERENCE_INDEX_PAGE "README.md"

/**
 * The page of one file as a new string: an overview, every item in the file's order under its name, which is also its
 * anchor, then what the file holds and the page does not show. Returns NULL, with the file refused at the item
 * reached, past that limit or what reference_work_for allows.
 */
char *reference_write_page(const reference_file *files, size_t file, const reference_names *names, report *out);
/** The page that lists the others, each with the first sentence of what its file says of itself. */
char *reference_write_index(const reference_file *files, size_t file_count, const reference_names *names);

#endif
