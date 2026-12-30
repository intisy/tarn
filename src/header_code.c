#include "header_code.h"

#include "lexer.h"

#include <string.h>

static int is_blank(char character) {
    return character == ' ' || character == '\t';
}

static int is_space(char character) {
    return is_blank(character) || character == '\n';
}

/** Appends code, each run of spaces kept, but for a space where a comment alone kept two words apart. */
static void append_code(text_builder *out, const char *text, size_t length, int follows_comment) {
    if (follows_comment && length > 0 && out->length > 0 && !is_space(out->text[out->length - 1]) &&
        source_text_is_name_part(out->text[out->length - 1]) && source_text_is_name_part(text[0])) {
        text_builder_append_character(out, ' ');
    }
    text_builder_append(out, text, length);
}

static void append_without_comments(const char *text, size_t length, int is_directive, text_builder *out) {
    tarn_lexer lexer;
    lexer_token token;
    size_t copied = 0;
    int follows_comment = 0;
    lexer_init(&lexer, text, length, LEXER_C_DECLARATIONS);
    for (token = lexer_next(&lexer); token.kind != TOKEN_END; token = lexer_next(&lexer)) {
        size_t start = (size_t)(token.start - text);
        int is_inner_directive = token.kind == TOKEN_DIRECTIVE && !is_directive;
        if (token.kind != TOKEN_COMMENT && !is_inner_directive) {
            continue;
        }
        append_code(out, text + copied, start - copied, follows_comment);
        if (is_inner_directive) {
            text_builder_append_character(out, '#');
            append_without_comments(token.start + 1, token.length - 1, 1, out);
        }
        copied = start + token.length;
        follows_comment = token.kind == TOKEN_COMMENT;
    }
    append_code(out, text + copied, length - copied, follows_comment);
}

/** Drops the spaces at the end of each line, and each line that holds nothing else. */
static void drop_empty_lines(text_builder *code) {
    size_t read = 0;
    size_t written = 0;
    while (read < code->length) {
        const char *newline = memchr(code->text + read, '\n', code->length - read);
        size_t end = newline == NULL ? code->length : (size_t)(newline - code->text);
        size_t length = end - read;
        while (length > 0 && is_blank(code->text[read + length - 1])) {
            length--;
        }
        if (length > 0) {
            if (written > 0) {
                code->text[written++] = '\n';
            }
            memmove(code->text + written, code->text + read, length);
            written += length;
        }
        read = end + 1;
    }
    code->length = written;
}

static void append_on_one_line(text_builder *out, const char *text, size_t length) {
    size_t index;
    while (length > 0 && (is_space(text[length - 1]) || text[length - 1] == ';')) {
        length--;
    }
    for (index = 0; index < length; index++) {
        if (!is_space(text[index])) {
            text_builder_append_character(out, text[index]);
        } else if (index > 0 && !is_space(text[index - 1])) {
            text_builder_append_character(out, ' ');
        }
    }
}

/** Appends a part's code, `{ ... }` standing for its outer braces with all they hold. */
static void append_part(text_builder *out, const char *code, size_t length) {
    const char *open = memchr(code, '{', length);
    size_t close = length;
    if (open == NULL) {
        append_on_one_line(out, code, length);
        return;
    }
    while (close > 0 && code[close - 1] != '}') {
        close--;
    }
    append_on_one_line(out, code, (size_t)(open - code));
    text_builder_append_text(out, " { ... } ");
    append_on_one_line(out, code + close, length - close);
}

void header_write_code(const source_text *declaration, int is_part, text_builder *out) {
    text_builder code = {0};
    append_without_comments(declaration->start, declaration->length, 0, &code);
    drop_empty_lines(&code);
    if (is_part) {
        append_part(out, code.text, code.length);
        while (out->length > 0 && is_blank(out->text[out->length - 1])) {
            out->length--;
        }
    } else {
        text_builder_append(out, code.text, code.length);
    }
    text_builder_free(&code);
}
