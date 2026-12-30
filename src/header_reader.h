#ifndef TARN_HEADER_READER_H
#define TARN_HEADER_READER_H

#include "reference.h"
#include "report.h"

/** The most bytes a header may hold. */
#define HEADER_MAXIMUM_BYTES (2u * 1024u * 1024u)
/** The most bytes one comment may hold. */
#define HEADER_MAXIMUM_COMMENT_BYTES (64u * 1024u)
/** The most names one header may declare, its members, values and what cannot be shown counted alike. */
#define HEADER_MAXIMUM_NAMES (128u * 1024u)
/** How deep brackets, and conditions, may nest. */
#define HEADER_MAXIMUM_DEPTH 64u
/** The most parameters one function, and the most names one declaration, may have. */
#define HEADER_MAXIMUM_LIST 256u

/**
 * Reads a C header without running a compiler or a preprocessor: every branch of a condition is read, but for one under
 * `#if 0` and one only C++ sees. A documentation comment is one opened by `/` and `**`, `/` and `*!`, `///` or `//!`;
 * one with a `<` after that belongs to what stands before it, and none crosses a line of the preprocessor. Names are
 * read, never made: what only a macro names, a branch under `#if 0`, C++, a `#undef`, a struct only announced,
 * documentation that belongs to nothing or is no UTF-8, and a declaration that cannot be read are in not_shown. Only
 * what declares nothing is left out: `#include`, `#pragma`, `#error`, a static assertion, the body of a function. A
 * declaration whose brackets open in one branch of a condition and close in another is refused.
 *
 * @param path the header's path from the repo's root, which the file and each finding carry.
 * @param content read during the call only; any bytes at all.
 * @param out is refused into with `header-unreadable` at the line of the first fault.
 * @param file filled, and to be freed with reference_file_free, on either answer.
 * @return 1, or 0 when the header is broken or past a limit.
 */
int header_read(const char *path, const char *content, size_t length, report *out, reference_file *file);

#endif
