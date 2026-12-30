#ifndef TARN_DOC_CODE_H
#define TARN_DOC_CODE_H

#include <stddef.h>

/** A piece of a comment's text that is code: a span between backticks, or a block between two fences. */
typedef struct {
    size_t start;
    size_t end;
} doc_code_piece;

/** Every piece of code in one text, by place. */
typedef struct {
    doc_code_piece *pieces;
    size_t count;
    size_t capacity;
} doc_code;

/**
 * Finds the code in a text in one pass over it, however many backticks are never closed. A span ends at as many
 * backticks as opened it, in the same paragraph; a block that is never closed goes on to the end.
 */
void doc_code_find(const char *text, size_t length, doc_code *out);
/** Finds the spans in the text of one paragraph, where nothing is a block. */
void doc_code_find_spans(const char *text, size_t length, doc_code *out);
void doc_code_free(doc_code *code);
/** Where the code that starts at `position` ends, or `position` when none does. */
size_t doc_code_end(const doc_code *code, size_t position);
/** How many of one character stand in a row from `position` on. */
size_t doc_count_run(const char *text, size_t length, size_t position, char character);
/** How many backticks or tildes a line without the blanks before it fences a block with, or 0. */
size_t doc_fence_length(const char *line, size_t length);
/** Whether such a line closes the block another one opened. */
int doc_fence_closes(const char *line, size_t length, const char *opening, size_t opening_length);

#endif
