#include "doc_words.h"

#include "doc_code.h"
#include "memory.h"
#include "reference.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *text;
    size_t length;
    size_t position;
    text_builder *out;
    doc_added_lines *added;
} word_writer;

void doc_added_lines_free(doc_added_lines *added) {
    free(added->places);
    memset(added, 0, sizeof *added);
}

static void add_line(word_writer *writer) {
    doc_added_lines *added = writer->added;
    added->places = memory_make_room(added->places, added->count, &added->capacity, sizeof *added->places);
    added->places[added->count++] = writer->out->length;
    text_builder_append_character(writer->out, '\n');
}

/** Whether `@word` or `\word` stands at a position, whatever is before it. */
static int is_word_at(const word_writer *writer, size_t position, const char *word) {
    size_t end = position + 1 + strlen(word);
    return end <= writer->length && (writer->text[position] == '@' || writer->text[position] == '\\') &&
           memcmp(writer->text + position + 1, word, end - position - 1) == 0 &&
           (end == writer->length || !source_text_is_name_part(writer->text[end]));
}

static int may_open_word(const word_writer *writer) {
    char before = writer->position > 0 ? writer->text[writer->position - 1] : '\n';
    return source_text_is_space(before) || before == '(';
}

/** The length of what a word names: up to the next space, without the marks of the sentence behind it. */
static size_t named_length(const char *text, size_t length) {
    size_t end = 0;
    size_t depth = 0;
    size_t closed = 0;
    while (end < length && !source_text_is_space(text[end]) && text[end] != '`') {
        depth += text[end] == '(';
        closed += text[end] == ')';
        end++;
    }
    while (end > 0 && (strchr(".,;:!?", text[end - 1]) != NULL || (text[end - 1] == ')' && closed > depth))) {
        closed -= text[end - 1] == ')';
        end--;
    }
    return end;
}

static size_t skip_blanks(const word_writer *writer, size_t position) {
    while (position < writer->length && source_text_is_blank(writer->text[position])) {
        position++;
    }
    return position;
}

/** Writes what `@p`, `@c` or `@ref` names; returns 0, with nothing written, when it names nothing. */
static int write_named(word_writer *writer) {
    static const char *const words[] = {"p", "c", "ref"};
    size_t index;
    for (index = 0; index < sizeof words / sizeof words[0]; index++) {
        if (is_word_at(writer, writer->position, words[index])) {
            size_t start = skip_blanks(writer, writer->position + 1 + strlen(words[index]));
            size_t length = named_length(writer->text + start, writer->length - start);
            if (length == 0 || start == writer->position + 1 + strlen(words[index])) {
                return 0;
            }
            text_builder_append_character(writer->out, '`');
            text_builder_append(writer->out, writer->text + start, length);
            text_builder_append_character(writer->out, '`');
            writer->position = start + length;
            return 1;
        }
    }
    return 0;
}

static size_t find_end_of_code(const word_writer *writer, size_t position) {
    while (position < writer->length && !is_word_at(writer, position, "endcode")) {
        position++;
    }
    return position;
}

static size_t longest_backticks(const char *text, size_t length) {
    size_t longest = 0;
    size_t index = 0;
    while (index < length) {
        size_t run = doc_count_run(text, length, index, '`');
        longest = run > longest ? run : longest;
        index += run + 1;
    }
    return longest;
}

/** Ends the line being written unless it holds nothing but blanks. */
static void end_open_line(word_writer *writer) {
    size_t index = writer->out->length;
    while (index > 0 && source_text_is_blank(writer->out->text[index - 1])) {
        index--;
    }
    if (index > 0 && writer->out->text[index - 1] != '\n') {
        writer->out->length = index;
        add_line(writer);
    }
}

static void write_block(word_writer *writer, const char *code, size_t length, size_t backticks) {
    size_t fence = backticks < 3 ? 3 : backticks;
    end_open_line(writer);
    text_builder_append_repeated(writer->out, '`', fence);
    if (code[0] != '\n') {
        add_line(writer);
    }
    text_builder_append(writer->out, code, length);
    end_open_line(writer);
    text_builder_append_repeated(writer->out, '`', fence);
}

static void write_span(word_writer *writer, const char *code, size_t length, size_t backticks) {
    while (length > 0 && source_text_is_blank(code[length - 1])) {
        length--;
    }
    if (length > 0) {
        text_builder_append_repeated(writer->out, '`', backticks);
        text_builder_append_repeated(writer->out, ' ', backticks > 1);
        text_builder_append(writer->out, code, length);
        text_builder_append_repeated(writer->out, ' ', backticks > 1);
        text_builder_append_repeated(writer->out, '`', backticks);
    }
}

/** Writes what stands between `@code` and `@endcode`, or the end of the comment; the `{.c}` after it is left out. */
static void write_code(word_writer *writer) {
    size_t start = writer->position + strlen("@code");
    size_t end = find_end_of_code(writer, start);
    const char *closing = start < end && writer->text[start] == '{' ? memchr(writer->text + start, '}', end - start)
                                                                     : NULL;
    size_t backticks;
    start = skip_blanks(writer, closing == NULL ? start : (size_t)(closing - writer->text) + 1);
    start = start > end ? end : start;
    backticks = longest_backticks(writer->text + start, end - start) + 1;
    writer->position = end == writer->length ? end : end + strlen("@endcode");
    if (memchr(writer->text + start, '\n', end - start) == NULL) {
        write_span(writer, writer->text + start, end - start, backticks);
        return;
    }
    write_block(writer, writer->text + start, end - start, backticks);
    writer->position = skip_blanks(writer, writer->position);
    if (writer->position < writer->length && writer->text[writer->position] != '\n') {
        add_line(writer);
    }
}

static int write_marked(word_writer *writer) {
    if ((writer->text[writer->position] != '@' && writer->text[writer->position] != '\\') || !may_open_word(writer)) {
        return 0;
    }
    if (is_word_at(writer, writer->position, "code")) {
        write_code(writer);
        return 1;
    }
    return write_named(writer);
}

void doc_words_to_code(const text_builder *text, text_builder *out, doc_added_lines *added) {
    word_writer writer = {text->text, text->length, 0, out, added};
    doc_code code;
    doc_code_find(text->text, text->length, &code);
    while (writer.position < writer.length) {
        size_t after = doc_code_end(&code, writer.position);
        if (after == writer.position && write_marked(&writer)) {
            continue;
        }
        after = after > writer.position ? after : writer.position + 1;
        text_builder_append(out, writer.text + writer.position, after - writer.position);
        writer.position = after;
    }
    doc_code_free(&code);
}
