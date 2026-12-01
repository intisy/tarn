#ifndef TARN_LEXER_H
#define TARN_LEXER_H

#include <stddef.h>

/** The three syntaxes the lexical extractors read: C and its kin (also JSON), shell, and CMake. */
typedef enum { LEXER_C, LEXER_SHELL, LEXER_CMAKE } lexer_syntax;

typedef enum {
    TOKEN_END,
    TOKEN_IDENTIFIER,
    /** A quoted string or a CMake bracket argument; the token is its content, delimiters and escapes as written. */
    TOKEN_STRING,
    /** A CMake unquoted argument that is not identifier-shaped, such as `${OUT}/x.txt`. */
    TOKEN_WORD,
    TOKEN_NUMBER,
    TOKEN_PUNCTUATION
} token_kind;

typedef struct {
    token_kind kind;
    const char *start;
    size_t length;
    /** 1-based; a CRLF counts as one line end, and a leading BOM is skipped. */
    size_t line;
} lexer_token;

/**
 * Splits text into tokens and skips comments: line and block comments in C, `#` at a word's start in shell, `#` and
 * bracket comments in CMake. An unterminated string or comment ends at the end of the text.
 */
typedef struct {
    const char *text;
    size_t length;
    /** Where the text starts after a BOM, which counts as a word boundary in shell. */
    size_t first;
    size_t position;
    size_t line;
    lexer_syntax syntax;
} tarn_lexer;

void lexer_init(tarn_lexer *lexer, const char *text, size_t length, lexer_syntax syntax);
lexer_token lexer_next(tarn_lexer *lexer);
/** Whether a token is the given text exactly. */
int lexer_token_is(const lexer_token *token, const char *text);

#endif
