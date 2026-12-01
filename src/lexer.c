#include "lexer.h"

#include <string.h>

void lexer_init(tarn_lexer *lexer, const char *text, size_t length, lexer_syntax syntax) {
    lexer->text = text;
    lexer->length = length;
    lexer->position = 0;
    lexer->line = 1;
    lexer->syntax = syntax;
    if (length >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF) {
        lexer->position = 3;
    }
    lexer->first = lexer->position;
}

int lexer_token_is(const lexer_token *token, const char *text) {
    return token->length == strlen(text) && strncmp(token->start, text, token->length) == 0;
}

static char peek(const tarn_lexer *lexer, size_t offset) {
    return lexer->position + offset < lexer->length ? lexer->text[lexer->position + offset] : '\0';
}

static int at_end(const tarn_lexer *lexer) {
    return lexer->position >= lexer->length;
}

static void advance(tarn_lexer *lexer) {
    if (lexer->text[lexer->position] == '\n') {
        lexer->line++;
    }
    lexer->position++;
}

static int is_space(char character) {
    return character == ' ' || character == '\t' || character == '\r' || character == '\n' || character == '\f' ||
           character == '\v';
}

static int is_identifier_start(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || character == '_';
}

static int is_identifier_part(char character) {
    return is_identifier_start(character) || (character >= '0' && character <= '9');
}

static void skip_to_line_end(tarn_lexer *lexer) {
    while (!at_end(lexer) && peek(lexer, 0) != '\n') {
        advance(lexer);
    }
}

static void skip_block_comment(tarn_lexer *lexer) {
    lexer->position += 2;
    while (!at_end(lexer) && !(peek(lexer, 0) == '*' && peek(lexer, 1) == '/')) {
        advance(lexer);
    }
    lexer->position = lexer->position + 2 <= lexer->length ? lexer->position + 2 : lexer->length;
}

/** The `=` count of a CMake bracket opening `[=*[` at offset, or -1 when there is none there. */
static long bracket_level(const tarn_lexer *lexer, size_t offset) {
    size_t equals = 0;
    if (peek(lexer, offset) != '[') {
        return -1;
    }
    while (peek(lexer, offset + 1 + equals) == '=') {
        equals++;
    }
    return peek(lexer, offset + 1 + equals) == '[' ? (long)equals : -1;
}

/** Skips past the closing `]=*]` of the given level; returns where the content ended. */
static size_t skip_bracket_close(tarn_lexer *lexer, long level) {
    while (!at_end(lexer)) {
        if (peek(lexer, 0) == ']') {
            long equals = 0;
            while (peek(lexer, 1 + (size_t)equals) == '=') {
                equals++;
            }
            if (equals == level && peek(lexer, 1 + (size_t)equals) == ']') {
                size_t end = lexer->position;
                lexer->position += (size_t)equals + 2;
                return end;
            }
        }
        advance(lexer);
    }
    return lexer->length;
}

static int is_shell_word_boundary(const tarn_lexer *lexer) {
    char before;
    if (lexer->position == lexer->first) {
        return 1;
    }
    before = lexer->text[lexer->position - 1];
    return is_space(before) || before == ';' || before == '|' || before == '&' || before == '(';
}

/** Skips whitespace and comments; returns once the next character starts a token or the text ended. */
static void skip_ignored(tarn_lexer *lexer) {
    while (!at_end(lexer)) {
        char character = peek(lexer, 0);
        if (is_space(character)) {
            advance(lexer);
        } else if (lexer->syntax == LEXER_C && character == '/' && peek(lexer, 1) == '/') {
            skip_to_line_end(lexer);
        } else if (lexer->syntax == LEXER_C && character == '/' && peek(lexer, 1) == '*') {
            skip_block_comment(lexer);
        } else if (lexer->syntax == LEXER_SHELL && character == '#' && is_shell_word_boundary(lexer)) {
            skip_to_line_end(lexer);
        } else if (lexer->syntax == LEXER_CMAKE && character == '#') {
            long level = bracket_level(lexer, 1);
            if (level >= 0) {
                lexer->position += (size_t)level + 3;
                skip_bracket_close(lexer, level);
            } else {
                skip_to_line_end(lexer);
            }
        } else {
            return;
        }
    }
}

static lexer_token make_token(token_kind kind, const char *start, size_t length, size_t line) {
    lexer_token token;
    token.kind = kind;
    token.start = start;
    token.length = length;
    token.line = line;
    return token;
}

/** A quoted string from its opening quote; escapes are honoured unless raw, and C strings end at a line end. */
static lexer_token read_quoted(tarn_lexer *lexer, char quote, int raw) {
    size_t line = lexer->line;
    size_t start;
    lexer->position++;
    start = lexer->position;
    while (!at_end(lexer) && peek(lexer, 0) != quote) {
        if (lexer->syntax == LEXER_C && peek(lexer, 0) == '\n') {
            return make_token(TOKEN_STRING, lexer->text + start, lexer->position - start, line);
        }
        if (!raw && peek(lexer, 0) == '\\' && lexer->position + 1 < lexer->length) {
            advance(lexer);
        }
        advance(lexer);
    }
    {
        size_t end = lexer->position;
        if (!at_end(lexer)) {
            lexer->position++;
        }
        return make_token(TOKEN_STRING, lexer->text + start, end - start, line);
    }
}

static lexer_token read_identifier_or_number(tarn_lexer *lexer) {
    size_t line = lexer->line;
    size_t start = lexer->position;
    token_kind kind = is_identifier_start(peek(lexer, 0)) ? TOKEN_IDENTIFIER : TOKEN_NUMBER;
    while (!at_end(lexer) && (is_identifier_part(peek(lexer, 0)) || (kind == TOKEN_NUMBER && peek(lexer, 0) == '.'))) {
        lexer->position++;
    }
    return make_token(kind, lexer->text + start, lexer->position - start, line);
}

static int is_cmake_argument_end(char character) {
    return is_space(character) || character == '(' || character == ')' || character == '"' || character == '#';
}

static lexer_token read_cmake_unquoted(tarn_lexer *lexer) {
    size_t line = lexer->line;
    size_t start = lexer->position;
    size_t index;
    int identifier = 1;
    while (!at_end(lexer) && !is_cmake_argument_end(peek(lexer, 0))) {
        if (peek(lexer, 0) == '\\' && lexer->position + 1 < lexer->length) {
            advance(lexer);
        }
        advance(lexer);
    }
    for (index = start; index < lexer->position; index++) {
        char character = lexer->text[index];
        identifier &= index == start ? is_identifier_start(character) : is_identifier_part(character);
    }
    return make_token(identifier ? TOKEN_IDENTIFIER : TOKEN_WORD, lexer->text + start, lexer->position - start, line);
}

static lexer_token read_cmake(tarn_lexer *lexer) {
    char character = peek(lexer, 0);
    long level = bracket_level(lexer, 0);
    if (level >= 0) {
        size_t line = lexer->line;
        size_t start;
        size_t end;
        lexer->position += (size_t)level + 2;
        start = lexer->position;
        end = skip_bracket_close(lexer, level);
        return make_token(TOKEN_STRING, lexer->text + start, end - start, line);
    }
    if (character == '"') {
        return read_quoted(lexer, '"', 0);
    }
    if (character == '(' || character == ')') {
        lexer->position++;
        return make_token(TOKEN_PUNCTUATION, lexer->text + lexer->position - 1, 1, lexer->line);
    }
    return read_cmake_unquoted(lexer);
}

lexer_token lexer_next(tarn_lexer *lexer) {
    char character;
    skip_ignored(lexer);
    if (at_end(lexer)) {
        return make_token(TOKEN_END, lexer->text + lexer->length, 0, lexer->line);
    }
    if (lexer->syntax == LEXER_CMAKE) {
        return read_cmake(lexer);
    }
    character = peek(lexer, 0);
    if (character == '"') {
        return read_quoted(lexer, '"', 0);
    }
    if (character == '\'') {
        return read_quoted(lexer, '\'', lexer->syntax == LEXER_SHELL);
    }
    if (is_identifier_part(character)) {
        return read_identifier_or_number(lexer);
    }
    lexer->position++;
    return make_token(TOKEN_PUNCTUATION, lexer->text + lexer->position - 1, 1, lexer->line);
}
