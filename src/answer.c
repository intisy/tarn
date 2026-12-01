#include "answer.h"

#include "memory.h"

#include <stdlib.h>
#include <string.h>

static void item_init(answer_item *item, const char *kind, int depth) {
    item->kind = memory_copy_string(kind);
    item->depth = depth;
    item->show_kind = 1;
    item->fields = NULL;
    item->field_count = 0;
}

static void item_free(answer_item *item) {
    size_t index;
    for (index = 0; index < item->field_count; index++) {
        free(item->fields[index].name);
        free(item->fields[index].value);
        free(item->fields[index].text);
    }
    free(item->fields);
    free(item->kind);
}

void answer_init(tarn_answer *answer, const char *command) {
    answer->command = memory_copy_string(command);
    item_init(&answer->scope, "scope", 0);
    answer->items = NULL;
    answer->count = 0;
}

void answer_free(tarn_answer *answer) {
    size_t index;
    for (index = 0; index < answer->count; index++) {
        item_free(&answer->items[index]);
    }
    free(answer->items);
    item_free(&answer->scope);
    free(answer->command);
}

answer_item *answer_add_item(tarn_answer *answer, const char *kind, int depth) {
    answer->items = memory_resize(answer->items, (answer->count + 1) * sizeof *answer->items);
    item_init(&answer->items[answer->count], kind, depth);
    return &answer->items[answer->count++];
}

static void add_field(answer_item *item, const char *name, const char *value, int is_number, const char *text) {
    answer_field *field;
    item->fields = memory_resize(item->fields, (item->field_count + 1) * sizeof *item->fields);
    field = &item->fields[item->field_count++];
    field->name = memory_copy_string(name);
    field->value = memory_copy_string(value);
    field->is_number = is_number;
    field->text = text != NULL ? memory_copy_string(text) : NULL;
}

static void add_with_show(answer_item *item, const char *name, const char *value, int is_number, answer_show show) {
    char *named = NULL;
    if (show == ANSWER_SHOW_NAMED) {
        named = memory_allocate(strlen(name) + strlen(value) + 2);
        sprintf(named, "%s %s", name, value);
    }
    add_field(item, name, value, is_number, show == ANSWER_SHOW_HIDDEN ? NULL : named != NULL ? named : value);
    free(named);
}

void answer_add_text(answer_item *item, const char *name, const char *value, answer_show show) {
    if (value != NULL) {
        add_with_show(item, name, value, 0, show);
    }
}

void answer_add_number(answer_item *item, const char *name, long long value, answer_show show) {
    char digits[32];
    snprintf(digits, sizeof digits, "%lld", value);
    add_with_show(item, name, digits, 1, show);
}

void answer_add_shown(answer_item *item, const char *name, const char *value, const char *text) {
    if (value != NULL) {
        add_field(item, name, value, 0, text);
    }
}

void answer_add_shown_number(answer_item *item, const char *name, long long value, const char *text) {
    char digits[32];
    snprintf(digits, sizeof digits, "%lld", value);
    add_field(item, name, digits, 1, text);
}

const char *answer_field_value(const answer_item *item, const char *name) {
    size_t index;
    for (index = 0; index < item->field_count; index++) {
        if (strcmp(item->fields[index].name, name) == 0) {
            return item->fields[index].value;
        }
    }
    return NULL;
}

static void write_shown_fields(const answer_item *item, const char *separator, int first, FILE *out) {
    size_t index;
    for (index = 0; index < item->field_count; index++) {
        const answer_field *field = &item->fields[index];
        if (field->text == NULL) {
            continue;
        }
        if (!first) {
            fputs(separator, out);
        }
        first = 0;
        fputs(field->text, out);
    }
}

void answer_write_text(const tarn_answer *answer, FILE *out) {
    size_t index;
    fputs("scope: ", out);
    write_shown_fields(&answer->scope, ", ", 1, out);
    fputc('\n', out);
    for (index = 0; index < answer->count; index++) {
        const answer_item *item = &answer->items[index];
        int depth;
        for (depth = 0; depth < item->depth; depth++) {
            fputs("  ", out);
        }
        if (item->show_kind) {
            fputs(item->kind, out);
        }
        write_shown_fields(item, "  ", !item->show_kind, out);
        fputc('\n', out);
    }
}

/** How many continuation bytes a lead byte announces, or -1 for a byte that cannot start a character. */
static int continuation_count(unsigned char lead) {
    if (lead >= 0xC2 && lead <= 0xDF) {
        return 1;
    }
    if (lead >= 0xE0 && lead <= 0xEF) {
        return 2;
    }
    if (lead >= 0xF0 && lead <= 0xF4) {
        return 3;
    }
    return -1;
}

/** Whether a byte may follow at position (1 for the first continuation), refusing overlong forms and surrogates. */
static int continues(unsigned char lead, int position, unsigned char byte) {
    unsigned char low = 0x80;
    unsigned char high = 0xBF;
    if (position == 1) {
        low = lead == 0xE0 ? 0xA0 : lead == 0xF0 ? 0x90 : 0x80;
        high = lead == 0xED ? 0x9F : lead == 0xF4 ? 0x8F : 0xBF;
    }
    return byte >= low && byte <= high;
}

/**
 * Writes the character at text, or U+FFFD for a byte sequence that is not UTF-8 (a file name in another encoding),
 * and returns how many bytes it consumed.
 */
static size_t write_utf8(const unsigned char *text, FILE *out) {
    int needed = continuation_count(text[0]);
    int found = 0;
    while (needed > 0 && found < needed && continues(text[0], found + 1, text[found + 1])) {
        found++;
    }
    if (needed > 0 && found == needed) {
        fwrite(text, 1, (size_t)needed + 1, out);
    } else {
        fputs("\xef\xbf\xbd", out);
    }
    return (size_t)found + 1;
}

void answer_write_json_string(const char *text, FILE *out) {
    const unsigned char *character = (const unsigned char *)text;
    fputc('"', out);
    while (*character != '\0') {
        if (*character == '"' || *character == '\\') {
            fputc('\\', out);
            fputc(*character, out);
        } else if (*character == '\n') {
            fputs("\\n", out);
        } else if (*character == '\t') {
            fputs("\\t", out);
        } else if (*character < 0x20) {
            fprintf(out, "\\u%04x", *character);
        } else if (*character >= 0x80) {
            character += write_utf8(character, out);
            continue;
        } else {
            fputc(*character, out);
        }
        character++;
    }
    fputc('"', out);
}

static void write_json_fields(const answer_item *item, FILE *out) {
    size_t index;
    for (index = 0; index < item->field_count; index++) {
        fputs(", ", out);
        answer_write_json_string(item->fields[index].name, out);
        fputs(": ", out);
        if (item->fields[index].is_number) {
            fputs(item->fields[index].value, out);
        } else {
            answer_write_json_string(item->fields[index].value, out);
        }
    }
}

void answer_write_json(const tarn_answer *answer, FILE *out) {
    size_t index;
    fputs("{\"command\": ", out);
    answer_write_json_string(answer->command, out);
    fputs(",\n \"scope\": {\"kind\": \"scope\"", out);
    write_json_fields(&answer->scope, out);
    fputs("},\n \"items\": [", out);
    for (index = 0; index < answer->count; index++) {
        const answer_item *item = &answer->items[index];
        fputs(index == 0 ? "\n  {\"kind\": " : ",\n  {\"kind\": ", out);
        answer_write_json_string(item->kind, out);
        fprintf(out, ", \"depth\": %d", item->depth);
        write_json_fields(item, out);
        fputc('}', out);
    }
    fputs(answer->count == 0 ? "]}\n" : "\n ]}\n", out);
}
