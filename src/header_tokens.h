#ifndef TARN_HEADER_TOKENS_H
#define TARN_HEADER_TOKENS_H

#include "lexer.h"
#include "reference.h"

#include <stdarg.h>

/** The first thing that makes a header unreadable. `text` is empty while nothing did. */
typedef struct {
    size_t line;
    char text[120];
} header_fault;

/** Keeps the first fault only; returns 0. */
int header_fail(header_fault *fault, size_t line, const char *format, ...);

typedef struct {
    lexer_token token;
    /** For a bracket, the place of the one that closes or opens it. */
    size_t partner;
    /** The innermost condition it stands under, or REFERENCE_NONE. */
    size_t condition;
} header_token;

typedef struct {
    header_token *items;
    size_t count;
    size_t capacity;
} header_tokens;

/**
 * Reads a header's tokens with every bracket matched. The branches that `#if 0` or C++ alone sees, the include guard and
 * the conditions' own lines are left out; the first two are added to the file's not_shown, `extern "C"` excepted.
 */
int header_tokens_read(reference_file *file, header_tokens *out, header_fault *fault);

const lexer_token *header_token_at(const header_tokens *tokens, size_t place);
int header_token_is(const header_tokens *tokens, size_t place, const char *text);
/** The text from one token through another, the quotes of a string included. */
source_text header_token_range(const header_tokens *tokens, size_t first, size_t last);
/** Adds text that has no place on the page. */
void header_add_not_shown(reference_file *file, source_text text);

/** A lexer over a preprocessor line after its `#`; the tokens it gives carry the lines of the file. */
void header_directive_open(const lexer_token *directive, tarn_lexer *lexer);

#endif
