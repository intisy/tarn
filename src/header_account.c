#include "header_account.h"

#include "doc_comment.h"
#include "memory.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    source_text *items;
    size_t count;
    size_t capacity;
    /** The first range that starts after the token looked at last, and how far those before it reach. */
    size_t next;
    const char *reach;
} text_ranges;

static void add_range(text_ranges *ranges, const source_text *text) {
    if (text->length > 0) {
        ranges->items = memory_make_room(ranges->items, ranges->count, &ranges->capacity, sizeof *ranges->items);
        ranges->items[ranges->count++] = *text;
    }
}

static int compare_by_place(const void *left, const void *right) {
    const source_text *first = left;
    const source_text *second = right;
    return first->start < second->start ? -1 : first->start > second->start;
}

static void sort_by_place(source_text *texts, size_t count) {
    if (count > 1) {
        qsort(texts, count, sizeof *texts, compare_by_place);
    }
}

/** Whether a text lies in one of the ranges; asked in the order the texts stand. */
static int is_covered(text_ranges *ranges, const source_text *text) {
    while (ranges->next < ranges->count && ranges->items[ranges->next].start <= text->start) {
        const source_text *range = &ranges->items[ranges->next++];
        const char *end = range->start + range->length;
        ranges->reach = ranges->reach == NULL || end > ranges->reach ? end : ranges->reach;
    }
    return ranges->reach != NULL && text->start + text->length <= ranges->reach;
}

static void collect_declarations(const reference_file *file, text_ranges *shown, text_ranges *comments) {
    size_t index;
    size_t part;
    add_range(comments, &file->comment);
    for (index = 0; index < file->declaration_count; index++) {
        const reference_declaration *declaration = &file->declarations[index];
        add_range(shown, &declaration->entry.declaration);
        add_range(comments, &declaration->entry.comment);
        for (part = 0; part < declaration->part_count; part++) {
            add_range(comments, &declaration->parts[part].comment);
        }
    }
    for (index = 0; index < file->not_shown_count; index++) {
        add_range(shown, &file->not_shown[index]);
    }
}

/** What was passed over, with each `struct x;` whose struct the file declares elsewhere. */
static void collect_passed(const header_reader *reader, text_ranges *shown, text_ranges *comments) {
    reference_names names;
    size_t index;
    reference_names_collect(reader->file, 1, &names);
    for (index = 0; index < reader->passed_count; index++) {
        const passed_text *passed = &reader->passed[index];
        if (passed->name.length == 0 || reference_names_find(&names, &passed->name, 0) != REFERENCE_NONE) {
            add_range(shown, &passed->text);
            add_range(comments, &passed->text);
        }
    }
    reference_names_free(&names);
}

/** Adds the tokens left over on one line as one text. */
static void add_left_over(header_reader *reader, size_t place, size_t *previous) {
    reference_file *file = reader->file;
    if (*previous != REFERENCE_NONE && *previous + 1 == place &&
        header_reader_token(reader, *previous)->line == header_reader_token(reader, place)->line &&
        !header_reader_is_kind(reader, place, TOKEN_COMMENT)) {
        source_text *last = &file->not_shown[file->not_shown_count - 1];
        source_text token = header_reader_text(reader, place);
        last->length = (size_t)(token.start - last->start) + token.length;
    } else {
        header_add_not_shown(file, header_reader_text(reader, place));
    }
    *previous = place;
}

/** Whether a token is on the page or need not be; asked in the order the tokens stand. */
static int is_accounted_for(const header_reader *reader, size_t place, text_ranges *shown, text_ranges *comments) {
    source_text text = header_reader_text(reader, place);
    if (!header_reader_is_kind(reader, place, TOKEN_COMMENT)) {
        return is_covered(shown, &text);
    }
    return !doc_comment_is(&text) || doc_comment_is_empty(&text) || is_covered(comments, &text);
}

void header_account_for_all(header_reader *reader) {
    text_ranges shown = {NULL, 0, 0, 0, NULL};
    text_ranges comments = {NULL, 0, 0, 0, NULL};
    size_t previous = REFERENCE_NONE;
    size_t place;
    collect_declarations(reader->file, &shown, &comments);
    collect_passed(reader, &shown, &comments);
    sort_by_place(shown.items, shown.count);
    sort_by_place(comments.items, comments.count);
    for (place = 0; place < reader->tokens.count; place++) {
        if (!is_accounted_for(reader, place, &shown, &comments)) {
            add_left_over(reader, place, &previous);
        }
    }
    sort_by_place(reader->file->not_shown, reader->file->not_shown_count);
    free(shown.items);
    free(comments.items);
}
