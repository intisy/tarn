#include "doc_comment.h"

#include "memory.h"

#include <stdlib.h>
#include <string.h>

/** The words C projects also write as `\word`; any other `\word` is text, such as a path or an escape. */
static const char *const backslash_words[] = {"param", "return", "returns", "file", "brief", "details", "note",
                                              "warning", "deprecated", "since", "see", "sa", "retval"};

int doc_comment_is(const source_text *comment) {
    const char *text = comment->start;
    if (comment->length < 3) {
        return 0;
    }
    if (text[1] == '/') {
        return text[2] == '!' || (text[2] == '/' && (comment->length == 3 || text[3] != '/'));
    }
    return comment->length > 4 && (text[2] == '!' || (text[2] == '*' && text[3] != '*'));
}

int doc_comment_is_empty(const source_text *comment) {
    size_t index = 0;
    while (index < comment->length && strchr("/*!< \t\n", comment->start[index]) != NULL) {
        index++;
    }
    return index == comment->length;
}

int doc_comment_is_trailing(const source_text *comment) {
    return comment->length > 3 && comment->start[3] == '<';
}

static size_t line_end(const char *text, size_t length, size_t position) {
    const char *end = position < length ? memchr(text + position, '\n', length - position) : NULL;
    return end == NULL ? length : (size_t)(end - text);
}

static size_t count_blanks(const char *line, size_t length) {
    size_t count = 0;
    while (count < length && source_text_is_blank(line[count])) {
        count++;
    }
    return count;
}

/** The blanks every later line of a block comment begins with when none of them begins with `*`. */
static size_t bare_indent(const char *text, size_t length) {
    size_t indent = length;
    size_t start = line_end(text, length, 0) + 1;
    while (start < length) {
        size_t end = line_end(text, length, start);
        size_t blanks = count_blanks(text + start, end - start);
        if (start + blanks < end) {
            if (text[start + blanks] == '*') {
                return 0;
            }
            indent = blanks < indent ? blanks : indent;
        }
        start = end + 1;
    }
    return indent;
}

/** How many of the bytes a later line starts with are decoration. */
static size_t decoration_length(const char *line, size_t length, size_t indent) {
    size_t blanks = count_blanks(line, length);
    if (blanks < length && line[blanks] == '*') {
        blanks++;
        return blanks < length && source_text_is_blank(line[blanks]) ? blanks + 1 : blanks;
    }
    return blanks < indent ? blanks : indent;
}

/** How many bytes open a comment, or one of its `///` lines, the blanks before and one after them included. */
static size_t opening_length(const char *line, size_t length) {
    size_t position = count_blanks(line, length) + 3;
    position += position < length && line[position] == '<';
    position += position < length && source_text_is_blank(line[position]);
    return position < length ? position : length;
}

/** Copies the comment without its decoration, line for line. */
static void strip_decoration(const source_text *comment, text_builder *out) {
    int is_block = comment->start[1] == '*';
    const char *text = comment->start;
    size_t length = comment->length - (is_block ? 2 : 0);
    size_t indent = is_block ? bare_indent(text, length) : 0;
    size_t start = 0;
    while (start <= length) {
        size_t end = line_end(text, length, start);
        size_t next = end + 1;
        start += start == 0 || !is_block ? opening_length(text + start, end - start)
                                         : decoration_length(text + start, end - start, indent);
        while (end > start && source_text_is_blank(text[end - 1])) {
            end--;
        }
        text_builder_append(out, text + start, end - start);
        text_builder_append_character(out, '\n');
        start = next;
    }
}

size_t doc_count_backticks(const char *text, size_t length, size_t position) {
    size_t count = 0;
    while (position + count < length && text[position + count] == '`') {
        count++;
    }
    return count;
}

size_t doc_code_span_end(const char *text, size_t length, size_t position) {
    size_t count = doc_count_backticks(text, length, position);
    size_t at = position + count;
    while (at < length) {
        size_t closing = doc_count_backticks(text, length, at);
        if (closing == count && count > 0) {
            return at + count;
        }
        if (text[at] == '\n' && at + 1 < length && text[at + 1] == '\n') {
            return position;
        }
        at += closing > 0 ? closing : 1;
    }
    return position;
}

static int is_labelled(const char *line, size_t length) {
    size_t colon = 0;
    while (colon < length && source_text_is_name_part(line[colon])) {
        colon++;
    }
    return colon > 0 && colon < length && line[colon] == ':' &&
           (colon + 1 == length || source_text_is_space(line[colon + 1]));
}

size_t doc_next_labelled_line(const source_text *text, size_t position) {
    while (position < text->length) {
        size_t backticks = doc_count_backticks(text->start, text->length, position);
        if (backticks > 0) {
            size_t after = doc_code_span_end(text->start, text->length, position);
            position = after > position ? after : position + backticks;
        } else if (text->start[position++] == '\n' && is_labelled(text->start + position, text->length - position)) {
            return position;
        }
    }
    return text->length;
}

/** The length of the word a section opens with at `position`, or 0 when none does. */
static size_t tag_length(const char *text, size_t length, size_t position) {
    size_t end = position + 1;
    size_t index;
    if ((text[position] != '@' && text[position] != '\\') ||
        (position > 0 && strchr(" \t\n", text[position - 1]) == NULL)) {
        return 0;
    }
    while (end < length && source_text_is_name_part(text[end]) && text[end] != '_') {
        end++;
    }
    if (end == position + 1 || (end < length && strchr(" \t\n[", text[end]) == NULL)) {
        return 0;
    }
    if (text[position] == '@') {
        return end - position - 1;
    }
    for (index = 0; index < sizeof backslash_words / sizeof backslash_words[0]; index++) {
        if (strlen(backslash_words[index]) == end - position - 1 &&
            memcmp(backslash_words[index], text + position + 1, end - position - 1) == 0) {
            return end - position - 1;
        }
    }
    return 0;
}

/** Text of the comment by its place, on the line its line ends say. */
typedef struct {
    const char *text;
    size_t length;
    size_t position;
    size_t line;
} doc_cursor;

static source_text slice(const doc_cursor *cursor, size_t length) {
    return source_text_from(cursor->text + cursor->position, length, cursor->line);
}

static void move_to(doc_cursor *cursor, size_t position) {
    for (; cursor->position < position; cursor->position++) {
        cursor->line += cursor->text[cursor->position] == '\n';
    }
}

static void skip_spaces(doc_cursor *cursor, const char *spaces) {
    while (cursor->position < cursor->length && strchr(spaces, cursor->text[cursor->position]) != NULL) {
        move_to(cursor, cursor->position + 1);
    }
}

static size_t word_length(const doc_cursor *cursor) {
    size_t end = cursor->position;
    while (end < cursor->length && strchr(" \t\n", cursor->text[end]) == NULL) {
        end++;
    }
    return end - cursor->position;
}

static doc_section *add_section(doc_comment *comment) {
    doc_section *section;
    comment->sections = memory_make_room(comment->sections, comment->count, &comment->capacity,
                                         sizeof *comment->sections);
    section = &comment->sections[comment->count++];
    memset(section, 0, sizeof *section);
    return section;
}

/** Reads `[in]` or `[in, out]` right after a word. */
static void read_option(doc_cursor *cursor, doc_section *section) {
    size_t end = line_end(cursor->text, cursor->length, cursor->position);
    const char *close;
    if (cursor->position == end || cursor->text[cursor->position] != '[') {
        return;
    }
    close = memchr(cursor->text + cursor->position, ']', end - cursor->position);
    if (close != NULL) {
        move_to(cursor, cursor->position + 1);
        section->option = slice(cursor, (size_t)(close - cursor->text) - cursor->position);
        move_to(cursor, (size_t)(close - cursor->text) + 1);
    }
}

/** Reads the name after `@param`, without a comma or colon after it. */
static void read_parameter_name(doc_cursor *cursor, doc_section *section) {
    size_t length;
    skip_spaces(cursor, " \t");
    if (cursor->position == cursor->length || tag_length(cursor->text, cursor->length, cursor->position) > 0) {
        return;
    }
    length = word_length(cursor);
    section->argument = slice(cursor, length);
    move_to(cursor, cursor->position + length);
    if (length > 0 && strchr(",:", section->argument.start[length - 1]) != NULL) {
        section->argument.length--;
    }
}

/** Reads the file name that may stand alone behind `@file`. */
static void read_file_name(doc_cursor *cursor, doc_section *section) {
    size_t length;
    skip_spaces(cursor, " \t");
    length = word_length(cursor);
    if (length > 0 && cursor->text[cursor->position + length] == '\n' &&
        memchr(cursor->text + cursor->position, '.', length - 1) != NULL) {
        section->argument = slice(cursor, length);
        move_to(cursor, cursor->position + length);
    }
}

static void open_section(doc_cursor *cursor, doc_comment *comment, size_t length) {
    doc_section *section = add_section(comment);
    move_to(cursor, cursor->position + 1);
    section->word = slice(cursor, length);
    move_to(cursor, cursor->position + length);
    read_option(cursor, section);
    if (source_text_is(&section->word, "param")) {
        read_parameter_name(cursor, section);
    }
    if (source_text_is(&section->word, "file")) {
        read_file_name(cursor, section);
    }
    if (source_text_is(&section->word, "brief") || source_text_is(&section->word, "details")) {
        section->word.length = 0;
    }
}

/** Where the next section opens, or the end of the text; code spans and fenced blocks are passed over. */
static size_t find_tag(const char *text, size_t length, size_t position) {
    while (position < length && tag_length(text, length, position) == 0) {
        size_t backticks = doc_count_backticks(text, length, position);
        size_t after = backticks > 0 ? doc_code_span_end(text, length, position) : position;
        position = after > position ? after : position + (backticks > 0 ? backticks : 1);
    }
    return position;
}

/** Sets a section's text to what stands up to `end`, without the space around it. */
static void read_section_text(doc_cursor *cursor, doc_section *section, size_t end) {
    size_t length;
    skip_spaces(cursor, " \t\n");
    length = end > cursor->position ? end - cursor->position : 0;
    while (length > 0 && strchr(" \t\n", cursor->text[cursor->position + length - 1]) != NULL) {
        length--;
    }
    section->text = slice(cursor, length);
    move_to(cursor, end);
}

void doc_comment_parse(const source_text *comment, doc_comment *out) {
    doc_cursor cursor;
    memset(out, 0, sizeof *out);
    strip_decoration(comment, &out->text);
    cursor.text = out->text.text;
    cursor.length = out->text.length;
    cursor.position = 0;
    cursor.line = comment->line;
    add_section(out);
    read_section_text(&cursor, &out->sections[0], find_tag(cursor.text, cursor.length, 0));
    while (cursor.position < cursor.length) {
        open_section(&cursor, out, tag_length(cursor.text, cursor.length, cursor.position));
        read_section_text(&cursor, &out->sections[out->count - 1],
                          find_tag(cursor.text, cursor.length, cursor.position));
    }
}

void doc_comment_free(doc_comment *comment) {
    text_builder_free(&comment->text);
    free(comment->sections);
    memset(comment, 0, sizeof *comment);
}

int doc_section_is(const doc_section *section, const char *word) {
    return source_text_is(&section->word, word) ||
           (strcmp(word, "return") == 0 && source_text_is(&section->word, "returns"));
}

const doc_section *doc_comment_find(const doc_comment *comment, const char *word) {
    size_t index;
    for (index = 0; index < comment->count; index++) {
        if (doc_section_is(&comment->sections[index], word)) {
            return &comment->sections[index];
        }
    }
    return NULL;
}
