#ifndef TARN_DOC_COMMENT_H
#define TARN_DOC_COMMENT_H

#include "reference.h"
#include "text_builder.h"

/** The part of a documentation comment one `@word` opens; the part before the first has a `word` without length. */
typedef struct {
    source_text word;
    /** What stands in brackets right after the word, as the `in` of `@param[in]`. */
    source_text option;
    /** The parameter a `@param` names, or the file a `@file` does; without length when there is none. */
    source_text argument;
    source_text text;
} doc_section;

/** A documentation comment without its decoration; every section points into `text`. */
typedef struct {
    text_builder text;
    doc_section *sections;
    size_t count;
    size_t capacity;
} doc_comment;

/** Whether a comment, delimiters included, is a documentation comment. */
int doc_comment_is(const source_text *comment);
/** Whether it holds nothing but decoration. */
int doc_comment_is_empty(const source_text *comment);
/** Whether it documents what stands before it. */
int doc_comment_is_trailing(const source_text *comment);
/**
 * Splits a comment at each `@word` outside backticks. A word begins a line or follows a space, and `\word` counts
 * for the few words C projects write that way. What `@brief` and `@details` open is a section without a word.
 */
void doc_comment_parse(const source_text *comment, doc_comment *out);
void doc_comment_free(doc_comment *comment);
/** Whether a section's word is `word`, `@returns` counting as `@return`. */
int doc_section_is(const doc_section *section, const char *word);
/** The section of that word, or NULL. */
const doc_section *doc_comment_find(const doc_comment *comment, const char *word);
/** How many backticks stand in a row from `position` on. */
size_t doc_count_backticks(const char *text, size_t length, size_t position);
/** Where the first line of a text after `position` begins that opens with one word and a colon, or the text's end. */
size_t doc_next_labelled_line(const source_text *text, size_t position);
/** Where the code span opened at `position` ends, after its closing backticks; `position` when it is never closed. */
size_t doc_code_span_end(const char *text, size_t length, size_t position);

#endif
