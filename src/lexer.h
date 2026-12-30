#ifndef TARN_LEXER_H
#define TARN_LEXER_H

#include <stddef.h>

/**
 * The syntaxes the lexical extractors read: C and its kin (also JSON); the same with triple-quoted strings, as Java,
 * Kotlin and Scala write them; JavaScript and TypeScript, whose template literals are strings; the same with JSX,
 * whose text is a string too; shell, whose heredoc is text; CMake; and C read for what it declares, whose comments and
 * preprocessor lines are tokens too.
 */
typedef enum {
    LEXER_C,
    LEXER_TRIPLE_QUOTED,
    LEXER_SCRIPT,
    LEXER_JSX,
    LEXER_SHELL,
    LEXER_CMAKE,
    LEXER_C_DECLARATIONS
} lexer_syntax;

typedef enum {
    TOKEN_END,
    TOKEN_IDENTIFIER,
    /** A quoted string or a CMake bracket argument; the token is its content, delimiters and escapes as written. */
    TOKEN_STRING,
    /** A CMake unquoted argument that is not identifier-shaped, such as `${OUT}/x.txt`. */
    TOKEN_WORD,
    TOKEN_NUMBER,
    TOKEN_PUNCTUATION,
    /** A comment with its delimiters, as LEXER_C_DECLARATIONS alone gives it. */
    TOKEN_COMMENT,
    /** A preprocessor line from its `#` on, continued lines and comments included, as LEXER_C_DECLARATIONS gives it. */
    TOKEN_DIRECTIVE
} token_kind;

typedef struct {
    token_kind kind;
    const char *start;
    size_t length;
    /** 1-based; a CRLF counts as one line end, and a leading BOM is skipped. */
    size_t line;
} lexer_token;

/** How deep JSX may nest before the lexer reads the rest as code. */
#define LEXER_MAX_NESTING 64

/**
 * Splits text into tokens and skips comments, but for LEXER_C_DECLARATIONS: line and block comments in C and its kin,
 * `#` at a word's start in shell, `#` and bracket comments in CMake. An unterminated string or comment ends at the end of
 * the text.
 */
typedef struct {
    const char *text;
    size_t length;
    /** Where the text starts after a BOM, which counts as a word boundary in shell. */
    size_t first;
    size_t position;
    size_t line;
    lexer_syntax syntax;
    /** The open JSX levels, innermost last: a tag, an element's text, or an expression with its open braces. */
    unsigned char levels[LEXER_MAX_NESTING];
    size_t braces[LEXER_MAX_NESTING];
    size_t depth;
    /** The token before, so a `<` can be told apart as a JSX tag or a comparison. */
    lexer_token previous;
    /** A shell heredoc announced on the current line, whose text starts on the next: its delimiter, or NULL. */
    const char *heredoc;
    size_t heredoc_length;
    int heredoc_strips_tabs;
} tarn_lexer;

void lexer_init(tarn_lexer *lexer, const char *text, size_t length, lexer_syntax syntax);
lexer_token lexer_next(tarn_lexer *lexer);
/** Whether a token is the given text exactly. */
int lexer_token_is(const lexer_token *token, const char *text);

/** Where a scan of one token's generator expressions stands: the next byte, and how many `$<` are open. */
typedef struct {
    size_t position;
    size_t depth;
} lexer_generator_scan;

/**
 * The next identifier inside a CMake generator expression of a word or string token, `$<TARGET_OBJECTS:name>` and
 * nested ones alike, from a scan that starts zeroed; returns 1 with identifier filled, or 0 when none is left.
 * @implNote A generator expression is code wherever it stands, even in a quoted argument, yet the CMake syntax reads
 * the whole argument as one word, so without this its names would never be posted.
 */
int lexer_next_generator_identifier(const lexer_token *token, lexer_generator_scan *scan, lexer_token *identifier);

#endif
