#include "command.h"
#include "memory.h"
#include "pattern.h"
#include "reading.h"
#include "references.h"

#include <stdlib.h>
#include <string.h>

static const char usage[] = "usage: tarn query '<subject> <kind>[*] <object> [<column>=<value> ...]' [--json] "
                            "[--all | --org <org> | --repo <repo>] [--branch development|default]\n"
                            "? stands for anything, * in a name is a glob, * after the kind follows a chain.\n";

static void report_malformed(const char *text, const pattern_error *error) {
    size_t index;
    fprintf(stderr, "tarn: the pattern is malformed at column %zu: %s\n  %s\n  ", error->column, error->message, text);
    for (index = 1; index < error->column; index++) {
        fputc(' ', stderr);
    }
    fputs("^\n", stderr);
}

static void add_match(read_context *context, const tarn_pattern *pattern, const char *columns, sqlite3_stmt *row) {
    answer_item *item = answer_add_item(&context->answer, "match", 0);
    const char *at = columns;
    long long depth = sqlite3_column_int64(row, 5);
    int column = 6;
    char *relation = pattern->chain
                         ? sqlite3_mprintf("%s* (%lld %s)", pattern->kind, depth, depth == 1 ? "step" : "steps")
                         : sqlite3_mprintf("%s", pattern->kind);
    const char *resolution = read_column_value(columns, "resolution", row, 6);
    int computed = resolution != NULL && strcmp(resolution, "computed") == 0;
    char *where = sqlite3_column_text(row, 3) != NULL
                      ? sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(row, 2),
                                        (const char *)sqlite3_column_text(row, 3), sqlite3_column_int64(row, 4))
                      : NULL;
    item->show_kind = 0;
    answer_add_text(item, "subject", (const char *)sqlite3_column_text(row, 0), ANSWER_SHOW_VALUE);
    answer_add_shown(item, "kind", pattern->kind, relation);
    if (pattern->chain) {
        answer_add_number(item, "steps", depth, ANSWER_SHOW_HIDDEN);
    }
    read_add_fact_object(item, (const char *)sqlite3_column_text(row, 1), where != NULL ? resolution : NULL, where);
    sqlite3_free(relation);
    while (*at != '\0') {
        size_t length = strcspn(at, " ");
        char *name = memory_copy_bytes(at, length);
        const char *value = (const char *)sqlite3_column_text(row, column++);
        if (value != NULL) {
            char *text = sqlite3_mprintf("%s=%s", name, value);
            answer_add_shown(item, name, value, text);
            sqlite3_free(text);
        }
        free(name);
        at += length;
        while (*at == ' ') {
            at++;
        }
    }
    if (where != NULL) {
        answer_add_text(item, "at", where, computed ? ANSWER_SHOW_HIDDEN : ANSWER_SHOW_VALUE);
        sqlite3_free(where);
    }
}

static int run_pattern(read_context *context, const tarn_pattern *pattern) {
    string_list parameters;
    char *sql;
    char *columns = tarn_pattern_columns(pattern->kind);
    sqlite3_stmt *query;
    size_t index;
    string_list_init(&parameters);
    sql = tarn_pattern_sql(pattern, &parameters);
    query = read_prepare(context, sql);
    if (query == NULL) {
        fprintf(stderr, "tarn: the index refused the query: %s\n", sqlite3_errmsg(tarn_store_database(context->store)));
        free(sql);
        free(columns);
        string_list_free(&parameters);
        return EXIT_REFUSED;
    }
    for (index = 0; index < parameters.count; index++) {
        sqlite3_bind_text(query, (int)index + 1, parameters.items[index], -1, SQLITE_STATIC);
    }
    if (strcmp(pattern->kind, "references") == 0) {
        answer_item *note = answer_add_item(&context->answer, "note", 0);
        answer_add_text(note, "not_extracted", "not extracted: " TARN_REFERENCES_NOT_EXTRACTED, ANSWER_SHOW_VALUE);
    }
    while (sqlite3_step(query) == SQLITE_ROW) {
        add_match(context, pattern, columns, query);
    }
    sqlite3_finalize(query);
    free(sql);
    free(columns);
    string_list_free(&parameters);
    return 0;
}

int command_query_run(int argument_count, char **arguments) {
    read_options options;
    read_context context;
    tarn_pattern pattern;
    pattern_error error;
    int result;
    if (!read_parse_options(argument_count, arguments, usage, 0, &options)) {
        return EXIT_BAD_USAGE;
    }
    if (options.word_count != 1) {
        fputs(usage, stderr);
        free((void *)options.words);
        return EXIT_BAD_USAGE;
    }
    if (tarn_pattern_parse(options.words[0], &pattern, &error) != 0) {
        report_malformed(options.words[0], &error);
        free((void *)options.words);
        return EXIT_BAD_USAGE;
    }
    result = read_open(&context, "query", &options);
    if (result == 0) {
        answer_add_text(&context.answer.scope, "pattern", context.options.words[0], ANSWER_SHOW_HIDDEN);
        result = run_pattern(&context, &pattern);
    }
    tarn_pattern_free(&pattern);
    if (result != 0) {
        read_close(&context);
        return result;
    }
    read_finish(&context, stdout);
    return 0;
}
