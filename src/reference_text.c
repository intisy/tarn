#include "reference_text.h"

#include "doc_comment.h"
#include "memory.h"
#include "path.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

#define MAXIMUM_LIST_DEPTH 8u
#define CODE_INDENT 4u
#define TAB_WIDTH 4u

/** One line of the text: where its first character that is no blank stands, and the column of that. */
typedef struct {
    const char *text;
    size_t length;
    size_t indent;
    /** Where the line begins in the whole text. */
    size_t start;
    size_t next;
} text_row;

/** An open list item: the column its own text starts at, where it was read from and where it is written. */
typedef struct {
    size_t source_indent;
    size_t marker_indent;
    size_t written_indent;
    int is_numbered;
} list_level;

typedef struct {
    text_builder *out;
    const reference_place *place;
    const source_text *text;
    size_t indent;
    list_level levels[MAXIMUM_LIST_DEPTH];
    size_t level_count;
    text_builder paragraph;
    /** 1 when the next block goes on in the line that is open. */
    int continues_line;
} text_writer;

/** The mark a list item starts with. */
typedef struct {
    size_t length;
    size_t digits;
} list_mark;

static size_t longest_backticks(const char *text, size_t length) {
    size_t longest = 0;
    size_t run = 0;
    size_t index;
    for (index = 0; index < length; index++) {
        run = text[index] == '`' ? run + 1 : 0;
        longest = run > longest ? run : longest;
    }
    return longest;
}

static void append_repeated(text_builder *out, char character, size_t count) {
    for (; count > 0; count--) {
        text_builder_append_character(out, character);
    }
}

void reference_write_code_span(text_builder *out, const char *text, size_t length) {
    size_t fence = longest_backticks(text, length) + 1;
    int needs_space = length > 0 && (text[0] == '`' || text[length - 1] == '`');
    size_t index;
    append_repeated(out, '`', fence);
    append_repeated(out, ' ', needs_space);
    for (index = 0; index < length; index++) {
        text_builder_append_character(out, text[index] == '\n' ? ' ' : text[index]);
    }
    append_repeated(out, ' ', needs_space);
    append_repeated(out, '`', fence);
}

void reference_write_code_block(text_builder *out, const char *language, const char *text, size_t length,
                                size_t indent) {
    size_t fence = longest_backticks(text, length) + 1;
    size_t start = 0;
    fence = fence < 3 ? 3 : fence;
    append_repeated(out, '`', fence);
    text_builder_append_text(out, language);
    text_builder_append_character(out, '\n');
    while (start < length) {
        const char *newline = memchr(text + start, '\n', length - start);
        size_t end = newline == NULL ? length : (size_t)(newline - text);
        append_repeated(out, ' ', end > start ? indent : 0);
        text_builder_append(out, text + start, end - start);
        text_builder_append_character(out, '\n');
        start = end + 1;
    }
    append_repeated(out, ' ', indent);
    append_repeated(out, '`', fence);
}

char *reference_page_path(const char *path) {
    static const char folder[] = "include/";
    const char *start = text_starts_with(path, folder) ? path + sizeof folder - 1 : path;
    const char *dot = strrchr(path_base_name(start), '.');
    text_builder page = {0};
    text_builder_append(&page, start, dot == NULL ? strlen(start) : (size_t)(dot - start));
    text_builder_append_text(&page, ".md");
    return text_builder_take(&page);
}

char *reference_page_address(const char *from, const char *to) {
    text_builder address = {0};
    const char *slash;
    if (strcmp(from, to) != 0) {
        for (slash = strchr(from, '/'); slash != NULL; slash = strchr(slash + 1, '/')) {
            text_builder_append_text(&address, "../");
        }
        text_builder_append_text(&address, to);
    }
    return text_builder_take(&address);
}

/** The place of the file whose page has the anchor of a name, or REFERENCE_NONE for an unknown name and the item's own. */
static size_t find_link(const reference_place *place, const source_text *name) {
    return source_text_equal(name, &place->item) ? REFERENCE_NONE
                                                 : reference_names_find(place->names, name, place->file);
}

static void write_link_target(text_builder *out, const reference_place *place, size_t file, const source_text *name) {
    char *page = reference_page_path(place->files[file].path);
    char *address = reference_page_address(place->page, page);
    text_builder_append_text(out, "](");
    text_builder_append_text(out, address);
    text_builder_append_character(out, '#');
    text_builder_append(out, name->start, name->length);
    text_builder_append_character(out, ')');
    free(address);
    free(page);
}

static source_text slice(const char *text, size_t length) {
    source_text result;
    result.start = text;
    result.length = length;
    result.line = 0;
    return result;
}

static size_t name_length(const char *text, size_t length) {
    size_t count = 0;
    while (count < length && source_text_is_name_part(text[count])) {
        count++;
    }
    return count;
}

static void write_span(text_builder *out, const reference_place *place, const char *text, size_t length) {
    source_text name = slice(text, name_length(text, length));
    int is_name = name.length == length || (length - name.length == 2 && memcmp(text + name.length, "()", 2) == 0);
    size_t file = is_name ? find_link(place, &name) : REFERENCE_NONE;
    if (file == REFERENCE_NONE) {
        reference_write_code_span(out, text, length);
        return;
    }
    text_builder_append_character(out, '[');
    reference_write_code_span(out, text, length);
    write_link_target(out, place, file, &name);
}

/** Writes the code span opened at `position` or its backticks as text; returns the position after it. */
static size_t write_backticks(text_builder *out, const reference_place *place, const char *text, size_t length,
                              size_t position) {
    size_t end = doc_code_span_end(text, length, position);
    size_t fence = 0;
    size_t first;
    size_t last;
    while (position + fence < length && text[position + fence] == '`') {
        fence++;
    }
    if (end == position) {
        for (; fence > 0; fence--, position++) {
            text_builder_append_text(out, "\\`");
        }
        return position;
    }
    first = position + fence;
    last = end - fence;
    if (last - first > 2 && text[first] == ' ' && text[last - 1] == ' ') {
        first++;
        last--;
    }
    write_span(out, place, text + first, last - first);
    return end;
}

/** Whether a word is written as no ordinary word is: with `_`, a digit, or a capital after its first letter. */
static int looks_like_code(const char *word, size_t length) {
    size_t index;
    for (index = 0; index < length; index++) {
        char character = word[index];
        if (character == '_' || (character >= '0' && character <= '9') ||
            (index > 0 && character >= 'A' && character <= 'Z')) {
            return 1;
        }
    }
    return 0;
}

/** Writes a word with each `_` at its edges escaped, the only ones that could open emphasis. */
static void write_escaped_word(text_builder *out, const char *word, size_t length) {
    size_t first = 0;
    size_t last = length;
    size_t index;
    while (first < length && word[first] == '_') {
        first++;
    }
    while (last > first && word[last - 1] == '_') {
        last--;
    }
    for (index = 0; index < length; index++) {
        if (word[index] == '_' && (index < first || index >= last)) {
            text_builder_append_character(out, '\\');
        }
        text_builder_append_character(out, word[index]);
    }
}

static size_t write_word(text_builder *out, const reference_place *place, const char *text, size_t length,
                         size_t position) {
    source_text word = slice(text + position, name_length(text + position, length - position));
    size_t end = position + word.length;
    int may_link = looks_like_code(word.start, word.length) || (end < length && text[end] == '(');
    size_t file = may_link ? find_link(place, &word) : REFERENCE_NONE;
    if (file != REFERENCE_NONE) {
        text_builder_append_character(out, '[');
        write_escaped_word(out, word.start, word.length);
        write_link_target(out, place, file, &word);
        return end;
    }
    write_escaped_word(out, word.start, word.length);
    if (source_text_is(&word, "www") && end < length && text[end] == '.') {
        text_builder_append_text(out, "\\.");
        return end + 1;
    }
    return end;
}

/** The length of the `https:` address at a position, without the mark that ends a sentence, or 0. */
static size_t address_length(const char *text, size_t length) {
    static const char scheme[] = "https://";
    size_t end = sizeof scheme - 1;
    if (length <= end || memcmp(text, scheme, end) != 0) {
        return 0;
    }
    while (end < length && (source_text_is_name_part(text[end]) || strchr("-.~:/?#@!$&'()+,;=%", text[end]) != NULL)) {
        end++;
    }
    while (strchr(".,;:!?')", text[end - 1]) != NULL) {
        end--;
    }
    return end > sizeof scheme - 1 ? end : 0;
}

static int needs_escape(const char *text, size_t length, size_t position) {
    char next = position + 1 < length ? text[position + 1] : ' ';
    switch (text[position]) {
    case '&':
        return next == '#' || (next != '_' && source_text_is_name_part(next));
    case ':':
        return next == '/' && position + 2 < length && text[position + 2] == '/';
    default:
        return strchr("\\*[<~|$@", text[position]) != NULL;
    }
}

static void write_inline(text_builder *out, const reference_place *place, const char *text, size_t length) {
    size_t position = 0;
    while (position < length) {
        size_t address = address_length(text + position, length - position);
        if (address > 0) {
            text_builder_append_character(out, '<');
            text_builder_append(out, text + position, address);
            text_builder_append_character(out, '>');
            position += address;
        } else if (text[position] == '`') {
            position = write_backticks(out, place, text, length, position);
        } else if (source_text_is_name_part(text[position])) {
            position = write_word(out, place, text, length, position);
        } else {
            append_repeated(out, '\\', needs_escape(text, length, position));
            text_builder_append_character(out, text[position++]);
        }
    }
}

static size_t count_digits(const char *text, size_t length) {
    size_t count = 0;
    while (count < length && text[count] >= '0' && text[count] <= '9') {
        count++;
    }
    return count;
}

/** Writes a paragraph's first characters so that they open no heading, quote, list or line. */
static size_t write_line_start(text_builder *out, const char *text, size_t length) {
    size_t digits = count_digits(text, length);
    if (digits > 0 && digits < length && (text[digits] == '.' || text[digits] == ')')) {
        text_builder_append(out, text, digits);
        text_builder_append_character(out, '\\');
        text_builder_append_character(out, text[digits]);
        return digits + 1;
    }
    if (length > 0 && strchr("#>+-=", text[0]) != NULL) {
        text_builder_append_character(out, '\\');
        text_builder_append_character(out, text[0]);
        return 1;
    }
    return 0;
}

static size_t written_indent(const text_writer *writer) {
    return writer->level_count == 0 ? writer->indent : writer->levels[writer->level_count - 1].written_indent;
}

/** Ends what is open with an empty line, or goes on in the line that is open. */
static void start_block(text_writer *writer) {
    if (!writer->continues_line) {
        text_builder_append_text(writer->out, "\n\n");
        append_repeated(writer->out, ' ', written_indent(writer));
    }
    writer->continues_line = 0;
}

static void end_paragraph(text_writer *writer, int is_line_open) {
    size_t start;
    if (writer->paragraph.length == 0) {
        return;
    }
    start_block(writer);
    start = is_line_open ? 0 : write_line_start(writer->out, writer->paragraph.text, writer->paragraph.length);
    write_inline(writer->out, writer->place, writer->paragraph.text + start, writer->paragraph.length - start);
    writer->paragraph.length = 0;
}

static text_row read_row(const source_text *text, size_t position) {
    text_row row;
    const char *newline = memchr(text->start + position, '\n', text->length - position);
    size_t end = newline == NULL ? text->length : (size_t)(newline - text->start);
    row.start = position;
    row.next = end + 1;
    row.indent = 0;
    while (position < end && (text->start[position] == ' ' || text->start[position] == '\t')) {
        row.indent += text->start[position] == '\t' ? TAB_WIDTH - row.indent % TAB_WIDTH : 1;
        position++;
    }
    row.text = text->start + position;
    row.length = end - position;
    return row;
}

static size_t fence_length(const text_row *row) {
    size_t count = 0;
    if (row->length == 0 || (row->text[0] != '`' && row->text[0] != '~')) {
        return 0;
    }
    while (count < row->length && row->text[count] == row->text[0]) {
        count++;
    }
    return count >= 3 && (row->text[0] == '~' || memchr(row->text + count, '`', row->length - count) == NULL) ? count
                                                                                                             : 0;
}

static int closes_fence(const text_row *row, const text_row *opening) {
    size_t count = fence_length(row);
    return count >= fence_length(opening) && row->text[0] == opening->text[0] && count == row->length;
}

/** Appends a line of code without the columns the block itself is indented by. */
static void append_code_line(text_builder *code, const text_row *row, size_t indent) {
    if (row->length > 0) {
        append_repeated(code, ' ', row->indent > indent ? row->indent - indent : 0);
        text_builder_append(code, row->text, row->length);
    }
    text_builder_append_character(code, '\n');
}

/** Writes a code block; one in a line another text opened starts a line of its own. */
static void write_code(text_writer *writer, text_builder *code, int is_line_open) {
    while (code->length > 0 && code->text[code->length - 1] == '\n') {
        code->length--;
    }
    writer->continues_line = writer->continues_line && !is_line_open;
    start_block(writer);
    reference_write_code_block(writer->out, writer->place->language, code->text, code->length, written_indent(writer));
    text_builder_free(code);
}

/** Writes the block a fence opens, to the end of the text when nothing closes it; returns the position after it. */
static size_t write_fenced(text_writer *writer, const text_row *opening, int is_line_open) {
    text_builder code = {0};
    size_t position = opening->next;
    text_builder_append(&code, "", 0);
    while (position < writer->text->length) {
        text_row row = read_row(writer->text, position);
        position = row.next;
        if (closes_fence(&row, opening)) {
            break;
        }
        append_code_line(&code, &row, opening->indent);
    }
    write_code(writer, &code, is_line_open);
    return position;
}

static size_t write_indented(text_writer *writer, const text_row *first, int is_line_open) {
    text_builder code = {0};
    size_t position = first->start;
    while (position < writer->text->length) {
        text_row row = read_row(writer->text, position);
        if (row.length > 0 && row.indent < first->indent) {
            break;
        }
        append_code_line(&code, &row, first->indent);
        position = row.next;
    }
    write_code(writer, &code, is_line_open);
    return position;
}

static list_mark read_mark(const text_row *row) {
    list_mark mark = {0, count_digits(row->text, row->length)};
    size_t end = mark.digits;
    if (mark.digits > 9 || end >= row->length || strchr(mark.digits > 0 ? ".)" : "-*+", row->text[end]) == NULL) {
        return mark;
    }
    end++;
    if (end < row->length && row->text[end] == ' ') {
        while (end < row->length && row->text[end] == ' ') {
            end++;
        }
        mark.length = end;
    }
    return mark;
}

/** Closes each list item whose text stands further right than a line; returns 1 when one of `kind` was the last. */
static int close_levels(text_writer *writer, size_t indent, int is_numbered) {
    int is_next_item = 0;
    while (writer->level_count > 0 && indent < writer->levels[writer->level_count - 1].source_indent) {
        const list_level *level = &writer->levels[--writer->level_count];
        is_next_item = level->is_numbered == is_numbered;
    }
    return is_next_item;
}

/** Opens a list item; its text, left in the row, is read as a line of its own. */
static void open_item(text_writer *writer, text_row *row, const list_mark *mark, int is_line_open) {
    int is_next_item = close_levels(writer, row->indent, mark->digits > 0);
    list_level *level = &writer->levels[writer->level_count];
    size_t indent = written_indent(writer);
    if (is_next_item) {
        text_builder_append_character(writer->out, '\n');
        append_repeated(writer->out, ' ', indent);
    } else {
        writer->continues_line = writer->continues_line && !is_line_open;
        start_block(writer);
    }
    if (mark->digits > 0) {
        text_builder_append(writer->out, row->text, mark->digits);
        text_builder_append_text(writer->out, ". ");
    } else {
        text_builder_append_text(writer->out, "- ");
    }
    level->is_numbered = mark->digits > 0;
    level->source_indent = row->indent + mark->length;
    level->written_indent = indent + (mark->digits > 0 ? mark->digits + 2 : 2);
    writer->level_count++;
    writer->continues_line = 1;
    row->indent += mark->length;
    row->text += mark->length;
    row->length -= mark->length;
}

static void append_paragraph_line(text_writer *writer, const text_row *row) {
    size_t index;
    if (writer->paragraph.length > 0) {
        text_builder_append_character(&writer->paragraph, ' ');
    }
    for (index = 0; index < row->length; index++) {
        text_builder_append_character(&writer->paragraph, row->text[index] == '\t' ? ' ' : row->text[index]);
    }
}

/** Reads one line, or the block of code it opens; returns the position after that. */
static size_t write_row(text_writer *writer, text_row row, int is_line_open) {
    int in_paragraph = writer->paragraph.length > 0;
    size_t base;
    list_mark mark = read_mark(&row);
    if (row.length == 0) {
        end_paragraph(writer, is_line_open);
        return row.next;
    }
    if (fence_length(&row) > 0) {
        end_paragraph(writer, is_line_open);
        close_levels(writer, row.indent, 0);
        return write_fenced(writer, &row, is_line_open);
    }
    base = writer->level_count == 0 ? 0 : writer->levels[writer->level_count - 1].source_indent;
    if (!in_paragraph && row.indent >= base + CODE_INDENT) {
        return write_indented(writer, &row, is_line_open);
    }
    if (mark.length > 0 && writer->level_count < MAXIMUM_LIST_DEPTH) {
        end_paragraph(writer, is_line_open);
        open_item(writer, &row, &mark, is_line_open);
    } else if (!in_paragraph) {
        close_levels(writer, row.indent, 0);
    }
    append_paragraph_line(writer, &row);
    return row.next;
}

void reference_write_text(text_builder *out, const reference_place *place, const source_text *text, size_t indent,
                          int continues_line) {
    text_writer writer;
    size_t position = 0;
    size_t written = out->length;
    memset(&writer, 0, sizeof writer);
    writer.out = out;
    writer.place = place;
    writer.text = text;
    writer.indent = indent;
    writer.continues_line = 1;
    while (position < text->length) {
        position = write_row(&writer, read_row(text, position), continues_line && out->length == written);
    }
    end_paragraph(&writer, continues_line && out->length == written);
    text_builder_free(&writer.paragraph);
}
