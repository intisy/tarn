#include "lexer.h"

#include <string.h>

/** What an open JSX level is. */
enum { LEVEL_TAG, LEVEL_TEXT, LEVEL_EXPRESSION };

/** How deep template literals may nest inside each other's `${...}` before the rest is read as their text. */
#define MAX_TEMPLATE_NESTING 32

static lexer_token make_token(token_kind kind, const char *start, size_t length, size_t line) {
    lexer_token token;
    token.kind = kind;
    token.start = start;
    token.length = length;
    token.line = line;
    return token;
}

void lexer_init(tarn_lexer *lexer, const char *text, size_t length, lexer_syntax syntax) {
    lexer->text = text;
    lexer->length = length;
    lexer->position = 0;
    lexer->line = 1;
    lexer->syntax = syntax;
    lexer->depth = 0;
    lexer->heredoc = NULL;
    lexer->heredoc_length = 0;
    lexer->heredoc_strips_tabs = 0;
    if (length >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF) {
        lexer->position = 3;
    }
    lexer->first = lexer->position;
    lexer->previous = make_token(TOKEN_END, text, 0, 1);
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

static int is_c_like(lexer_syntax syntax) {
    return syntax == LEXER_C || syntax == LEXER_TRIPLE_QUOTED || syntax == LEXER_SCRIPT || syntax == LEXER_JSX ||
           syntax == LEXER_C_DECLARATIONS;
}

/** Whether comments are skipped where they open, and not given as tokens. */
static int skips_c_comments(lexer_syntax syntax) {
    return is_c_like(syntax) && syntax != LEXER_C_DECLARATIONS;
}

static int is_script(lexer_syntax syntax) {
    return syntax == LEXER_SCRIPT || syntax == LEXER_JSX;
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

/** Whether the line at the lexer's position is the heredoc's delimiter alone, leading tabs stripped when asked. */
static int is_heredoc_end(tarn_lexer *lexer) {
    size_t at = lexer->position;
    size_t end;
    if (lexer->heredoc_strips_tabs) {
        while (at < lexer->length && lexer->text[at] == '\t') {
            at++;
        }
    }
    end = at + lexer->heredoc_length;
    return end <= lexer->length && memcmp(lexer->text + at, lexer->heredoc, lexer->heredoc_length) == 0 &&
           (end == lexer->length || lexer->text[end] == '\n' || lexer->text[end] == '\r');
}

/** Skips a heredoc's text, from the line after its announcement through its delimiter line. */
static void skip_heredoc(tarn_lexer *lexer) {
    while (!at_end(lexer)) {
        int last = is_heredoc_end(lexer);
        skip_to_line_end(lexer);
        if (!at_end(lexer)) {
            advance(lexer);
        }
        if (last) {
            break;
        }
    }
    lexer->heredoc = NULL;
}

/** Skips whitespace and comments; returns once the next character starts a token or the text ended. */
static void skip_ignored(tarn_lexer *lexer) {
    while (!at_end(lexer)) {
        char character = peek(lexer, 0);
        if (character == '\n' && lexer->heredoc != NULL) {
            advance(lexer);
            skip_heredoc(lexer);
        } else if (is_space(character)) {
            advance(lexer);
        } else if (skips_c_comments(lexer->syntax) && character == '/' && peek(lexer, 1) == '/') {
            skip_to_line_end(lexer);
        } else if (skips_c_comments(lexer->syntax) && character == '/' && peek(lexer, 1) == '*') {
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

/** A quoted string from its opening quote; escapes are honoured unless raw, and C-like strings end at a line end. */
static lexer_token read_quoted(tarn_lexer *lexer, char quote, int raw) {
    size_t line = lexer->line;
    size_t start;
    lexer->position++;
    start = lexer->position;
    while (!at_end(lexer) && peek(lexer, 0) != quote) {
        if (is_c_like(lexer->syntax) && peek(lexer, 0) == '\n') {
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

/** A string opened by three quotes, over as many lines as it takes, to the next three of them. */
static lexer_token read_triple_quoted(tarn_lexer *lexer, char quote) {
    size_t line = lexer->line;
    size_t start;
    lexer->position += 3;
    start = lexer->position;
    while (!at_end(lexer) && !(peek(lexer, 0) == quote && peek(lexer, 1) == quote && peek(lexer, 2) == quote)) {
        if (peek(lexer, 0) == '\\' && lexer->position + 1 < lexer->length) {
            advance(lexer);
        }
        advance(lexer);
    }
    {
        size_t end = lexer->position;
        lexer->position = lexer->position + 3 <= lexer->length ? lexer->position + 3 : lexer->length;
        return make_token(TOKEN_STRING, lexer->text + start, end - start, line);
    }
}

static void skip_template_text(tarn_lexer *lexer, int nesting);

/** Skips a `${...}` of a template literal from after its `${` through its closing brace, nested strings included. */
static void skip_template_expression(tarn_lexer *lexer, int nesting) {
    size_t braces = 0;
    while (!at_end(lexer)) {
        char character = peek(lexer, 0);
        if (character == '}' && braces == 0) {
            advance(lexer);
            return;
        }
        if (character == '`' && nesting < MAX_TEMPLATE_NESTING) {
            advance(lexer);
            skip_template_text(lexer, nesting + 1);
        } else if (character == '"' || character == '\'') {
            read_quoted(lexer, character, 0);
        } else if (character == '/' && (peek(lexer, 1) == '/' || peek(lexer, 1) == '*')) {
            skip_ignored(lexer);
        } else {
            braces += character == '{';
            braces -= character == '}';
            advance(lexer);
        }
    }
}

/** Skips a template literal's text from after its opening backtick through its closing one. */
static void skip_template_text(tarn_lexer *lexer, int nesting) {
    while (!at_end(lexer)) {
        char character = peek(lexer, 0);
        if (character == '\\' && lexer->position + 1 < lexer->length) {
            advance(lexer);
            advance(lexer);
        } else if (character == '`') {
            advance(lexer);
            return;
        } else if (character == '$' && peek(lexer, 1) == '{') {
            lexer->position += 2;
            skip_template_expression(lexer, nesting);
        } else {
            advance(lexer);
        }
    }
}

/** A template literal, its `${...}` parts included, as one string: what it says is text, not code. */
static lexer_token read_template(tarn_lexer *lexer) {
    size_t line = lexer->line;
    size_t start = lexer->position + 1;
    size_t end;
    lexer->position++;
    skip_template_text(lexer, 0);
    end = lexer->position;
    if (end > start && lexer->text[end - 1] == '`') {
        end--;
    }
    return make_token(TOKEN_STRING, lexer->text + start, end - start, line);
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

static lexer_token read_punctuation(tarn_lexer *lexer) {
    lexer->position++;
    return make_token(TOKEN_PUNCTUATION, lexer->text + lexer->position - 1, 1, lexer->line);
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
        return read_punctuation(lexer);
    }
    return read_cmake_unquoted(lexer);
}

/** Whether character ends a heredoc's delimiter word: its closing quote, or for a bare word a space or an operator. */
static int ends_heredoc_word(char character, char quote) {
    if (quote != '\0') {
        return character == quote;
    }
    return is_space(character) || strchr(";|&<>()", character) != NULL;
}

/** `<<` or `<<-` and the word after it: the heredoc whose text starts on the next line. */
static lexer_token read_heredoc_start(tarn_lexer *lexer) {
    size_t line = lexer->line;
    const char *start = lexer->text + lexer->position;
    char quote = '\0';
    lexer->position += 2;
    lexer->heredoc_strips_tabs = peek(lexer, 0) == '-';
    lexer->position += (size_t)lexer->heredoc_strips_tabs;
    while (peek(lexer, 0) == ' ' || peek(lexer, 0) == '\t') {
        lexer->position++;
    }
    if (peek(lexer, 0) == '\\') {
        lexer->position++;
    }
    if (peek(lexer, 0) == '\'' || peek(lexer, 0) == '"') {
        quote = peek(lexer, 0);
        lexer->position++;
    }
    lexer->heredoc = lexer->text + lexer->position;
    while (!at_end(lexer) && peek(lexer, 0) != '\n' && !ends_heredoc_word(peek(lexer, 0), quote)) {
        lexer->position++;
    }
    lexer->heredoc_length = (size_t)(lexer->text + lexer->position - lexer->heredoc);
    if (quote != '\0' && peek(lexer, 0) == quote) {
        lexer->position++;
    }
    if (lexer->heredoc_length == 0) {
        lexer->heredoc = NULL;
    }
    return make_token(TOKEN_PUNCTUATION, start, 2, line);
}

static int is_expression_keyword(const lexer_token *token) {
    static const char *const keywords[] = {"return", "yield", "await", "case", "default", "else", "in",
                                           "of",     "typeof", "void", "delete", "throw", "do", NULL};
    size_t index;
    for (index = 0; keywords[index] != NULL; index++) {
        if (lexer_token_is(token, keywords[index])) {
            return 1;
        }
    }
    return 0;
}

/**
 * Whether the `<` at the lexer's position opens a JSX element: where an expression may start, followed by a name or
 * `>`, and not a generic parameter list such as `<T,>` or `<T extends X>`.
 */
static int opens_jsx(const tarn_lexer *lexer) {
    const lexer_token *previous = &lexer->previous;
    size_t after = 1;
    int may_start = previous->kind == TOKEN_END ||
                    (previous->kind == TOKEN_PUNCTUATION && strchr(")]}", previous->start[0]) == NULL) ||
                    (previous->kind == TOKEN_IDENTIFIER && is_expression_keyword(previous));
    if (!may_start || lexer->depth == LEXER_MAX_NESTING) {
        return 0;
    }
    if (peek(lexer, 1) == '>') {
        return 1;
    }
    if (!is_identifier_start(peek(lexer, 1))) {
        return 0;
    }
    while (is_identifier_part(peek(lexer, after))) {
        after++;
    }
    while (peek(lexer, after) == ' ' || peek(lexer, after) == '\t') {
        after++;
    }
    return peek(lexer, after) != ',' &&
           !(lexer->position + after + 7 < lexer->length &&
             strncmp(lexer->text + lexer->position + after, "extends", 7) == 0 && is_space(peek(lexer, after + 7)));
}

static void push_level(tarn_lexer *lexer, unsigned char level) {
    if (lexer->depth < LEXER_MAX_NESTING) {
        lexer->levels[lexer->depth] = level;
        lexer->braces[lexer->depth] = 0;
        lexer->depth++;
    }
}

static int top_level(const tarn_lexer *lexer) {
    return lexer->depth == 0 ? -1 : lexer->levels[lexer->depth - 1];
}

/** An element's text up to its next tag or `{`: skipped, since it is what the page says, not code. */
static lexer_token read_jsx_text(tarn_lexer *lexer) {
    size_t line;
    size_t start;
    while (!at_end(lexer) && peek(lexer, 0) != '<' && peek(lexer, 0) != '{') {
        advance(lexer);
    }
    if (at_end(lexer)) {
        return make_token(TOKEN_END, lexer->text + lexer->length, 0, lexer->line);
    }
    if (peek(lexer, 0) == '{') {
        push_level(lexer, LEVEL_EXPRESSION);
        return read_punctuation(lexer);
    }
    if (peek(lexer, 1) != '/') {
        push_level(lexer, LEVEL_TAG);
        return read_punctuation(lexer);
    }
    lexer->position += 2;
    while (peek(lexer, 0) == ' ' || peek(lexer, 0) == '\t') {
        lexer->position++;
    }
    line = lexer->line;
    start = lexer->position;
    while (is_identifier_part(peek(lexer, 0))) {
        lexer->position++;
    }
    {
        lexer_token name = make_token(TOKEN_IDENTIFIER, lexer->text + start, lexer->position - start, line);
        while (!at_end(lexer) && peek(lexer, 0) != '>') {
            advance(lexer);
        }
        if (!at_end(lexer)) {
            lexer->position++;
        }
        lexer->depth--;
        if (name.length == 0 || !is_identifier_start(name.start[0])) {
            name.kind = TOKEN_PUNCTUATION;
            name.length = 0;
        }
        return name;
    }
}

/** An attribute's quoted value, which knows no escapes and may run over lines. */
static lexer_token read_attribute_value(tarn_lexer *lexer, char quote) {
    size_t line = lexer->line;
    size_t start = lexer->position + 1;
    size_t end;
    lexer->position++;
    while (!at_end(lexer) && peek(lexer, 0) != quote) {
        advance(lexer);
    }
    end = lexer->position;
    if (!at_end(lexer)) {
        lexer->position++;
    }
    return make_token(TOKEN_STRING, lexer->text + start, end - start, line);
}

/** Inside a tag: its name, its attributes' names, their strings, and the `>` or `/>` that ends it. */
static lexer_token read_jsx_tag(tarn_lexer *lexer) {
    char character = peek(lexer, 0);
    if (character == '/' && peek(lexer, 1) == '>') {
        lexer->depth--;
        lexer->position++;
        return read_punctuation(lexer);
    }
    if (character == '>') {
        lexer->levels[lexer->depth - 1] = LEVEL_TEXT;
        return read_punctuation(lexer);
    }
    if (character == '{') {
        push_level(lexer, LEVEL_EXPRESSION);
        return read_punctuation(lexer);
    }
    if (character == '"' || character == '\'') {
        return read_attribute_value(lexer, character);
    }
    if (is_identifier_part(character)) {
        return read_identifier_or_number(lexer);
    }
    return read_punctuation(lexer);
}

/** A brace inside a JSX expression: counted, and the one closing the expression ends it. */
static lexer_token read_expression_brace(tarn_lexer *lexer) {
    size_t *braces = &lexer->braces[lexer->depth - 1];
    if (peek(lexer, 0) == '{') {
        (*braces)++;
    } else if (*braces == 0) {
        lexer->depth--;
    } else {
        (*braces)--;
    }
    return read_punctuation(lexer);
}

static lexer_token end_token(const tarn_lexer *lexer, token_kind kind, size_t start, size_t line) {
    size_t end = lexer->position;
    while (end > start && is_space(lexer->text[end - 1])) {
        end--;
    }
    return make_token(kind, lexer->text + start, end - start, line);
}

/** Whether only spaces stand before the lexer's position on its line, and the line before is not continued. */
static int is_line_start(const tarn_lexer *lexer) {
    size_t position = lexer->position;
    while (position > lexer->first && is_space(lexer->text[position - 1]) && lexer->text[position - 1] != '\n') {
        position--;
    }
    if (position == lexer->first) {
        return 1;
    }
    if (lexer->text[position - 1] != '\n') {
        return 0;
    }
    position--;
    position -= position > lexer->first && lexer->text[position - 1] == '\r';
    return position == lexer->first || lexer->text[position - 1] != '\\';
}

/** A `\` and the line end it takes away, skipped; returns 0 when none stands at the lexer's position. */
static int skip_continued_line_end(tarn_lexer *lexer) {
    size_t end = lexer->position + 1;
    if (peek(lexer, 0) != '\\') {
        return 0;
    }
    end += peek(lexer, 1) == '\r';
    if (end >= lexer->length || lexer->text[end] != '\n') {
        return 0;
    }
    lexer->position = end;
    advance(lexer);
    return 1;
}

static lexer_token read_directive(tarn_lexer *lexer) {
    size_t line = lexer->line;
    size_t start = lexer->position;
    while (!at_end(lexer) && peek(lexer, 0) != '\n') {
        char character = peek(lexer, 0);
        if (character == '/' && peek(lexer, 1) == '*') {
            skip_block_comment(lexer);
        } else if (character == '/' && peek(lexer, 1) == '/') {
            skip_to_line_end(lexer);
        } else if (character == '"' || character == '\'') {
            read_quoted(lexer, character, 0);
        } else if (!skip_continued_line_end(lexer)) {
            lexer->position++;
        }
    }
    return end_token(lexer, TOKEN_DIRECTIVE, start, line);
}

static lexer_token read_comment(tarn_lexer *lexer) {
    size_t line = lexer->line;
    size_t start = lexer->position;
    if (peek(lexer, 1) == '*') {
        skip_block_comment(lexer);
        return make_token(TOKEN_COMMENT, lexer->text + start, lexer->position - start, line);
    }
    skip_to_line_end(lexer);
    return end_token(lexer, TOKEN_COMMENT, start, line);
}

static lexer_token read_code(tarn_lexer *lexer) {
    char character = peek(lexer, 0);
    if (lexer->syntax == LEXER_C_DECLARATIONS) {
        if (character == '/' && (peek(lexer, 1) == '/' || peek(lexer, 1) == '*')) {
            return read_comment(lexer);
        }
        if (character == '#' && is_line_start(lexer)) {
            return read_directive(lexer);
        }
    }
    if (is_script(lexer->syntax) && character == '`') {
        return read_template(lexer);
    }
    if (lexer->syntax == LEXER_JSX && character == '<' && opens_jsx(lexer)) {
        if (peek(lexer, 1) == '>') {
            lexer->position++;
            push_level(lexer, LEVEL_TEXT);
            return read_punctuation(lexer);
        }
        push_level(lexer, LEVEL_TAG);
        return read_punctuation(lexer);
    }
    if (top_level(lexer) == LEVEL_EXPRESSION && (character == '{' || character == '}')) {
        return read_expression_brace(lexer);
    }
    if (lexer->syntax == LEXER_SHELL && character == '<' && peek(lexer, 1) == '<' && peek(lexer, 2) != '<') {
        return read_heredoc_start(lexer);
    }
    if (lexer->syntax == LEXER_TRIPLE_QUOTED && (character == '"' || character == '\'') &&
        peek(lexer, 1) == character && peek(lexer, 2) == character) {
        return read_triple_quoted(lexer, character);
    }
    if (character == '"') {
        return read_quoted(lexer, '"', 0);
    }
    if (character == '\'') {
        return read_quoted(lexer, '\'', lexer->syntax == LEXER_SHELL);
    }
    if (is_identifier_part(character)) {
        return read_identifier_or_number(lexer);
    }
    return read_punctuation(lexer);
}

static lexer_token next_token(tarn_lexer *lexer) {
    if (top_level(lexer) == LEVEL_TEXT) {
        return read_jsx_text(lexer);
    }
    skip_ignored(lexer);
    if (at_end(lexer)) {
        return make_token(TOKEN_END, lexer->text + lexer->length, 0, lexer->line);
    }
    if (lexer->syntax == LEXER_CMAKE) {
        return read_cmake(lexer);
    }
    if (top_level(lexer) == LEVEL_TAG) {
        return read_jsx_tag(lexer);
    }
    return read_code(lexer);
}

lexer_token lexer_next(tarn_lexer *lexer) {
    lexer_token token = next_token(lexer);
    while (token.kind == TOKEN_PUNCTUATION && token.length == 0) {
        token = next_token(lexer);
    }
    lexer->previous = token;
    return token;
}

int lexer_next_generator_identifier(const lexer_token *token, lexer_generator_scan *scan, lexer_token *identifier) {
    size_t line = token->line;
    size_t index;
    for (index = 0; index < scan->position; index++) {
        line += token->start[index] == '\n';
    }
    while (scan->position < token->length) {
        const char *at = token->start + scan->position;
        if (at[0] == '$' && scan->position + 1 < token->length && at[1] == '<') {
            scan->depth++;
            scan->position += 2;
        } else if (at[0] == '>' && scan->depth > 0) {
            scan->depth--;
            scan->position++;
        } else if (scan->depth > 0 && is_identifier_start(at[0]) &&
                   (scan->position == 0 || !is_identifier_part(at[-1]))) {
            size_t start = scan->position;
            while (scan->position < token->length && is_identifier_part(token->start[scan->position])) {
                scan->position++;
            }
            *identifier = make_token(TOKEN_IDENTIFIER, token->start + start, scan->position - start, line);
            return 1;
        } else {
            line += at[0] == '\n';
            scan->position++;
        }
    }
    return 0;
}
