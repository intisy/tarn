#ifndef TARN_PATTERN_H
#define TARN_PATTERN_H

#include "string_list.h"

#include <stddef.h>

typedef struct {
    char *name;
    char *value;
} pattern_filter;

/**
 * `<subject> <kind>[*] <object> [<column>=<value> ...]`: `?` stands for anything, a `*` inside a subject or object is
 * a glob, any other text matches a name equal to it or ending in `/<text>`, and `*` after the kind follows a chain of
 * any length.
 */
typedef struct {
    char *subject;
    char *kind;
    int chain;
    char *object;
    pattern_filter *filters;
    size_t filter_count;
} tarn_pattern;

typedef struct {
    /** 1-based, the first character of the word that is wrong, or one past the end when a word is missing. */
    size_t column;
    char message[256];
} pattern_error;

/** Parses and checks a pattern against the kinds and their columns; returns 0, or -1 with error filled. */
int tarn_pattern_parse(const char *text, tarn_pattern *pattern, pattern_error *error);
void tarn_pattern_free(tarn_pattern *pattern);
/**
 * The query for a pattern as SQL whose `?` parameters are given in order in parameters. Its rows are subject, object,
 * repo, file, line, depth, then the kind's own columns in the order tarn_pattern_columns names them. It reads the
 * temporary table `scope_read`, so only repos in scope answer.
 */
char *tarn_pattern_sql(const tarn_pattern *pattern, string_list *parameters);
/**
 * The kind's own columns, space-separated, as a new string, or NULL for a kind that does not exist; a fact kind's end
 * with the branch, commit and extractor every fact carries.
 */
char *tarn_pattern_columns(const char *kind);
/** Every kind a pattern may name, comma-separated, as a new string. */
char *tarn_pattern_kinds(void);

#endif
