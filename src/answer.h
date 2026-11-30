#ifndef TARN_ANSWER_H
#define TARN_ANSWER_H

#include <stddef.h>
#include <stdio.h>

/** How a field shows in the text form; the JSON form carries every field whatever its mode. */
typedef enum { ANSWER_SHOW_VALUE, ANSWER_SHOW_NAMED, ANSWER_SHOW_HIDDEN } answer_show;

typedef struct {
    char *name;
    char *value;
    int is_number;
    /** What the text form prints for the field, NULL when it prints nothing. */
    char *text;
} answer_field;

/** One line of an answer: its kind, its depth in a nesting, and its fields in order. */
typedef struct {
    char *kind;
    int depth;
    int show_kind;
    answer_field *fields;
    size_t field_count;
} answer_item;

/**
 * What a read command answers, built once and written either as text or as JSON, so the two forms cannot disagree. The
 * text form is the scope line, then one line per item: two spaces of indent per depth, the kind, and each shown field,
 * separated by two spaces.
 */
typedef struct {
    char *command;
    answer_item scope;
    answer_item *items;
    size_t count;
} tarn_answer;

void answer_init(tarn_answer *answer, const char *command);
void answer_free(tarn_answer *answer);
/** Appends an item and returns it; its fields are added with the answer_add_ functions. */
answer_item *answer_add_item(tarn_answer *answer, const char *kind, int depth);
void answer_add_text(answer_item *item, const char *name, const char *value, answer_show show);
void answer_add_number(answer_item *item, const char *name, long long value, answer_show show);
/** A field whose text form is text rather than its value, such as `follows tarn 1` for the value `1`. */
void answer_add_shown(answer_item *item, const char *name, const char *value, const char *text);
void answer_add_shown_number(answer_item *item, const char *name, long long value, const char *text);
/** The value of a field, or NULL when the item has none of that name. */
const char *answer_field_value(const answer_item *item, const char *name);

void answer_write_text(const tarn_answer *answer, FILE *out);
void answer_write_json(const tarn_answer *answer, FILE *out);
/** Writes text as a JSON string with its quotes. */
void answer_write_json_string(const char *text, FILE *out);

#endif
