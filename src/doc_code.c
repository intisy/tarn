#include "doc_code.h"

#include "memory.h"
#include "reference.h"

#include <stdlib.h>
#include <string.h>

/** Backticks in a row, and the next ones of the same number in their paragraph, or REFERENCE_NONE. */
typedef struct {
    size_t position;
    size_t length;
    size_t paragraph;
    size_t next;
} backtick_run;

typedef struct {
    backtick_run *items;
    size_t count;
    size_t capacity;
} backtick_runs;

size_t doc_count_run(const char *text, size_t length, size_t position, char character) {
    size_t count = 0;
    while (position + count < length && text[position + count] == character) {
        count++;
    }
    return count;
}

size_t doc_fence_length(const char *line, size_t length) {
    size_t count;
    if (length == 0 || (line[0] != '`' && line[0] != '~')) {
        return 0;
    }
    count = doc_count_run(line, length, 0, line[0]);
    return count >= 3 && (line[0] == '~' || memchr(line + count, '`', length - count) == NULL) ? count : 0;
}

int doc_fence_closes(const char *line, size_t length, const char *opening, size_t opening_length) {
    size_t count = doc_fence_length(line, length);
    return count >= doc_fence_length(opening, opening_length) && count == length && line[0] == opening[0];
}

static void add_piece(doc_code *code, size_t start, size_t end) {
    code->pieces = memory_make_room(code->pieces, code->count, &code->capacity, sizeof *code->pieces);
    code->pieces[code->count].start = start;
    code->pieces[code->count++].end = end;
}

static void collect_runs(const char *text, size_t start, size_t end, size_t paragraph, backtick_runs *runs) {
    const char *tick = start < end ? memchr(text + start, '`', end - start) : NULL;
    while (tick != NULL) {
        backtick_run *run;
        runs->items = memory_make_room(runs->items, runs->count, &runs->capacity, sizeof *runs->items);
        run = &runs->items[runs->count++];
        run->position = (size_t)(tick - text);
        run->length = doc_count_run(text, end, run->position, '`');
        run->paragraph = paragraph;
        run->next = REFERENCE_NONE;
        start = run->position + run->length;
        tick = start < end ? memchr(text + start, '`', end - start) : NULL;
    }
}

static size_t line_end(const char *text, size_t length, size_t position) {
    const char *newline = position < length ? memchr(text + position, '\n', length - position) : NULL;
    return newline == NULL ? length : (size_t)(newline - text);
}

static size_t skip_blanks(const char *text, size_t length, size_t position) {
    while (position < length && source_text_is_blank(text[position])) {
        position++;
    }
    return position;
}

/** The end of the line that closes the block whose fence stands at `opening`, or of the text. */
static size_t find_block_end(const char *text, size_t length, size_t opening) {
    size_t end = line_end(text, length, opening);
    size_t opening_length = end - opening;
    while (end < length) {
        size_t start = skip_blanks(text, length, end + 1);
        end = line_end(text, length, start);
        if (doc_fence_closes(text + start, end - start, text + opening, opening_length)) {
            break;
        }
    }
    return end;
}

/** Adds the blocks and collects the backticks outside them, each with the paragraph it stands in. */
static void read_lines(const char *text, size_t length, doc_code *code, backtick_runs *runs) {
    size_t paragraph = 0;
    size_t position = 0;
    while (position < length) {
        size_t start = skip_blanks(text, length, position);
        size_t end = line_end(text, length, start);
        if (doc_fence_length(text + start, end - start) > 0) {
            end = find_block_end(text, length, start);
            add_piece(code, start, end);
            paragraph++;
        } else {
            paragraph += start == end;
            collect_runs(text, start, end, paragraph, runs);
        }
        position = end + 1;
    }
}

static int compare_runs(const void *left, const void *right) {
    const backtick_run *first = *(backtick_run *const *)left;
    const backtick_run *second = *(backtick_run *const *)right;
    if (first->length != second->length) {
        return first->length < second->length ? -1 : 1;
    }
    return first->position < second->position ? -1 : first->position > second->position;
}

static void link_equal_runs(backtick_runs *runs) {
    backtick_run **sorted = memory_allocate((runs->count + 1) * sizeof *sorted);
    size_t index;
    for (index = 0; index < runs->count; index++) {
        sorted[index] = &runs->items[index];
    }
    if (runs->count > 1) {
        qsort(sorted, runs->count, sizeof *sorted, compare_runs);
    }
    for (index = 1; index < runs->count; index++) {
        if (sorted[index - 1]->length == sorted[index]->length &&
            sorted[index - 1]->paragraph == sorted[index]->paragraph) {
            sorted[index - 1]->next = (size_t)(sorted[index] - runs->items);
        }
    }
    free(sorted);
}

static int compare_pieces(const void *left, const void *right) {
    const doc_code_piece *first = left;
    const doc_code_piece *second = right;
    return first->start < second->start ? -1 : first->start > second->start;
}

/** Adds a span for each run that another one closes, and puts all pieces in order. */
static void close_runs(backtick_runs *runs, doc_code *code) {
    size_t index = 0;
    link_equal_runs(runs);
    while (index < runs->count) {
        size_t closing = runs->items[index].next;
        if (closing != REFERENCE_NONE) {
            add_piece(code, runs->items[index].position, runs->items[closing].position + runs->items[closing].length);
            index = closing;
        }
        index++;
    }
    if (code->count > 1) {
        qsort(code->pieces, code->count, sizeof *code->pieces, compare_pieces);
    }
    free(runs->items);
}

void doc_code_find(const char *text, size_t length, doc_code *out) {
    backtick_runs runs = {NULL, 0, 0};
    memset(out, 0, sizeof *out);
    read_lines(text, length, out, &runs);
    close_runs(&runs, out);
}

void doc_code_find_spans(const char *text, size_t length, doc_code *out) {
    backtick_runs runs = {NULL, 0, 0};
    memset(out, 0, sizeof *out);
    collect_runs(text, 0, length, 0, &runs);
    close_runs(&runs, out);
}

void doc_code_free(doc_code *code) {
    free(code->pieces);
    memset(code, 0, sizeof *code);
}

size_t doc_code_end(const doc_code *code, size_t position) {
    size_t low = 0;
    size_t high = code->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (code->pieces[middle].start < position) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < code->count && code->pieces[low].start == position ? code->pieces[low].end : position;
}
