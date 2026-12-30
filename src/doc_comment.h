#ifndef TARN_DOC_COMMENT_H
#define TARN_DOC_COMMENT_H

#include "doc_code.h"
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
 * for the few words C projects write that way. The words of doc_words_to_code become code
 * first. What `@brief` and `@details` open is a section without a word.
 */
void doc_comment_parse(const source_text *comment, doc_comment *out);
void doc_comment_free(doc_comment *comment);

/** The comment parsed last, kept since one comment can serve many names in a row. Starts zeroed. */
typedef struct {
    source_text comment;
    doc_comment parsed;
} doc_comment_memo;

/** The comment parsed, good until the next call; it takes steps when it is not the one of before. */
const doc_comment *doc_comment_recall(doc_comment_memo *memo, const source_text *comment, reference_work *work);
void doc_comment_memo_free(doc_comment_memo *memo);
/** Whether a section's word is `word`, `@returns` counting as `@return`. */
int doc_section_is(const doc_section *section, const char *word);
/** The section of that word, or NULL. */
const doc_section *doc_comment_find(const doc_comment *comment, const char *word);
/** Where the first line of a text after `position` begins that opens with one word and a colon, or the text's end. */
size_t doc_next_labelled_line(const source_text *text, const doc_code *code, size_t position);

#endif
