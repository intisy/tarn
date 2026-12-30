#ifndef TARN_DOC_WORDS_H
#define TARN_DOC_WORDS_H

#include "text_builder.h"

#include <stddef.h>

/** Where a rewritten text has line ends its comment has not, by place. */
typedef struct {
    size_t *places;
    size_t count;
    size_t capacity;
} doc_added_lines;

/**
 * Writes the words that mark code within a sentence as Markdown does: what `@p`, `@c` and `@ref` name, and what stands
 * between `@code` and `@endcode`, a block when it holds a line end. Each may begin with a backslash. What is code
 * already is kept.
 */
void doc_words_to_code(const text_builder *text, text_builder *out, doc_added_lines *added);
void doc_added_lines_free(doc_added_lines *added);

#endif
