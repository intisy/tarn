#include "reference.h"

#include "memory.h"

#include <stdlib.h>
#include <string.h>

void reference_file_free(reference_file *file) {
    size_t index;
    size_t part;
    for (index = 0; index < file->declaration_count; index++) {
        reference_declaration *declaration = &file->declarations[index];
        for (part = 0; part < declaration->part_count; part++) {
            free(declaration->parts[part].parameters);
        }
        free(declaration->parts);
        free(declaration->entry.parameters);
    }
    free(file->declarations);
    free(file->conditions);
    free(file->not_shown);
    free(file->content);
    free(file->path);
    memset(file, 0, sizeof *file);
}

/** What each byte of a file allows, and every file whatever its size. */
#define STEPS_FOR_EACH_BYTE 512u
#define STEPS_FOR_EACH_FILE (1024u * 1024u)

reference_work reference_work_for(const reference_file *file) {
    reference_work work;
    work.taken = 0;
    work.limit = STEPS_FOR_EACH_FILE + file->length * STEPS_FOR_EACH_BYTE;
    return work;
}

int reference_work_take(reference_work *work, size_t steps) {
    work->taken = steps < work->limit - work->taken ? work->taken + steps : work->limit;
    return work->taken < work->limit;
}

source_text reference_item_comment(const reference_file *file, const reference_declaration *first) {
    size_t index = (size_t)(first - file->declarations);
    source_text comment = {NULL, 0, 0};
    for (; index != REFERENCE_NONE && comment.length == 0; index = file->declarations[index].next) {
        comment = file->declarations[index].entry.comment;
    }
    return comment;
}

source_text source_text_from(const char *start, size_t length, size_t line) {
    source_text text;
    text.start = start;
    text.length = length;
    text.line = line;
    return text;
}

int source_text_compare(const source_text *left, const source_text *right) {
    size_t shared = left->length < right->length ? left->length : right->length;
    int order = shared > 0 ? memcmp(left->start, right->start, shared) : 0;
    if (order != 0) {
        return order;
    }
    return left->length < right->length ? -1 : left->length > right->length;
}

static int compare_texts(const void *left, const void *right) {
    return source_text_compare(left, right);
}

void source_text_sort(source_text *texts, size_t count) {
    if (count > 1) {
        qsort(texts, count, sizeof *texts, compare_texts);
    }
}

size_t source_text_find(const source_text *sorted, size_t count, const source_text *wanted) {
    size_t low = 0;
    size_t high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (source_text_compare(&sorted[middle], wanted) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < count && source_text_equal(&sorted[low], wanted) ? low : REFERENCE_NONE;
}

int source_text_equal(const source_text *left, const source_text *right) {
    return source_text_compare(left, right) == 0;
}

int source_text_is(const source_text *text, const char *expected) {
    return text->length == strlen(expected) && (text->length == 0 || memcmp(text->start, expected, text->length) == 0);
}

int source_text_is_name_part(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == '_';
}

int source_text_is_blank(char character) {
    return character == ' ' || character == '\t';
}

int source_text_is_space(char character) {
    return source_text_is_blank(character) || character == '\n';
}

static int is_inside_character(const char *text, size_t position) {
    return ((unsigned char)text[position] & 0xC0) == 0x80;
}

char *source_text_summary(const source_text *text) {
    text_builder line = {0};
    size_t index;
    for (index = 0; index < text->length; index++) {
        char character = text->start[index];
        if (line.length >= SOURCE_TEXT_SUMMARY && !is_inside_character(text->start, index)) {
            text_builder_append_text(&line, "...");
            break;
        }
        if (!source_text_is_space(character)) {
            text_builder_append_character(&line, character);
        } else if (index == 0 || !source_text_is_space(text->start[index - 1])) {
            text_builder_append_character(&line, ' ');
        }
    }
    return text_builder_take(&line);
}

static int compare_names(const void *left, const void *right) {
    const reference_name *first = left;
    const reference_name *second = right;
    int order = source_text_compare(&first->name, &second->name);
    if (order != 0) {
        return order;
    }
    return first->file < second->file ? -1 : first->file > second->file;
}

static void add_name(reference_names *names, size_t *capacity, const source_text *name, size_t file) {
    names->names = memory_make_room(names->names, names->count, capacity, sizeof *names->names);
    names->names[names->count].name = *name;
    names->names[names->count].file = file;
    names->count++;
}

static void add_declared_names(const reference_declaration *declaration, size_t file, reference_names *names,
                               size_t *capacity) {
    size_t part;
    if (declaration->is_first && !declaration->is_anonymous) {
        add_name(names, capacity, &declaration->entry.name, file);
    }
    for (part = 0; part < declaration->part_count; part++) {
        if (declaration->parts[part].is_global) {
            add_name(names, capacity, &declaration->parts[part].name, file);
        }
    }
}

void reference_names_collect(const reference_file *files, size_t file_count, reference_names *out) {
    size_t capacity = 0;
    size_t file;
    size_t index;
    memset(out, 0, sizeof *out);
    for (file = 0; file < file_count; file++) {
        for (index = 0; index < files[file].declaration_count; index++) {
            add_declared_names(&files[file].declarations[index], file, out, &capacity);
        }
    }
    if (out->count > 1) {
        qsort(out->names, out->count, sizeof *out->names, compare_names);
    }
}

/** The place of the first name that does not sort before `wanted`. */
static size_t lower_bound(const reference_names *names, const reference_name *wanted) {
    size_t low = 0;
    size_t high = names->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (compare_names(&names->names[middle], wanted) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

size_t reference_names_find(const reference_names *names, const source_text *name, size_t own_file) {
    reference_name wanted;
    size_t place;
    wanted.name = *name;
    wanted.file = own_file;
    place = lower_bound(names, &wanted);
    if (place < names->count && compare_names(&names->names[place], &wanted) == 0) {
        return own_file;
    }
    wanted.file = 0;
    place = lower_bound(names, &wanted);
    return place < names->count && source_text_equal(&names->names[place].name, name) ? names->names[place].file
                                                                                       : REFERENCE_NONE;
}

void reference_names_free(reference_names *names) {
    free(names->names);
    memset(names, 0, sizeof *names);
}
