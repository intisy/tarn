#include "history.h"

#include "memory.h"
#include "path.h"
#include "process.h"
#include "target.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define CHANGE_FIELDS 4

static int is_day(const char *text) {
    static const char shape[] = "dddd-dd-dd";
    size_t index;
    for (index = 0; shape[index] != '\0'; index++) {
        if (shape[index] == 'd' ? !isdigit((unsigned char)text[index]) : text[index] != shape[index]) {
            return 0;
        }
    }
    return text[index] == '\0';
}

static int is_commit(const char *text) {
    size_t length = strlen(text);
    size_t index;
    if (length < 7 || length > 40) {
        return 0;
    }
    for (index = 0; index < length; index++) {
        if (!isdigit((unsigned char)text[index]) && !(text[index] >= 'a' && text[index] <= 'f')) {
            return 0;
        }
    }
    return 1;
}

int history_since_is_valid(const char *since) {
    return is_day(since) || is_commit(since);
}

static char *read_commit(read_context *context, const char *repo) {
    sqlite3_stmt *query = read_prepare(context, "SELECT b.commit_id FROM branch_read b JOIN scope_read s ON s.repo = "
                                                "b.repo AND s.role = b.role WHERE b.repo = ?");
    char *commit = NULL;
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW && sqlite3_column_text(query, 0) != NULL) {
        commit = memory_copy_string((const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
    return commit;
}

/** Splits one line of `log` output at its tabs into fields; 1 when it holds all of them. */
static int split_change(char *line, char *fields[CHANGE_FIELDS]) {
    int index;
    for (index = 0; index < CHANGE_FIELDS - 1; index++) {
        char *tab = strchr(line, '\t');
        if (tab == NULL) {
            return 0;
        }
        *tab = '\0';
        fields[index] = line;
        line = tab + 1;
    }
    fields[CHANGE_FIELDS - 1] = line;
    return 1;
}

static void add_change(read_context *context, char *fields[CHANGE_FIELDS], int depth) {
    answer_item *item = answer_add_item(&context->answer, "change", depth);
    char *short_commit = memory_copy_bytes(fields[0], strlen(fields[0]) < 7 ? strlen(fields[0]) : 7);
    answer_add_shown(item, "commit", fields[0], short_commit);
    answer_add_text(item, "day", fields[1], ANSWER_SHOW_VALUE);
    answer_add_text(item, "author", fields[2], ANSWER_SHOW_VALUE);
    answer_add_text(item, "subject", fields[3], ANSWER_SHOW_VALUE);
    free(short_commit);
}

static long add_changes_from(read_context *context, char *output, int depth) {
    long added = 0;
    char *line = output;
    while (*line != '\0') {
        size_t length = strcspn(line, "\r\n");
        char *next = line + length + strspn(line + length, "\r\n");
        char *fields[CHANGE_FIELDS];
        line[length] = '\0';
        if (length > 0 && split_change(line, fields)) {
            add_change(context, fields, depth);
            added++;
        }
        line = next;
    }
    return added;
}

long history_add_changes(read_context *context, const char *repo, const char *path, const char *since, size_t limit,
                         int depth) {
    char *commit = read_commit(context, repo);
    char *location = tarn_target_location(context, repo);
    char *checkout = location != NULL ? path_join(context->root, location) : NULL;
    char count[32];
    char *since_option = NULL;
    char *range = NULL;
    const char *arguments[16];
    size_t argument = 0;
    process_output output;
    long added = -1;
    if (commit == NULL || checkout == NULL || (since != NULL && !history_since_is_valid(since))) {
        free(commit);
        free(location);
        free(checkout);
        return -1;
    }
    snprintf(count, sizeof count, "-n%zu", limit);
    arguments[argument++] = "git";
    arguments[argument++] = "-C";
    arguments[argument++] = checkout;
    arguments[argument++] = "log";
    arguments[argument++] = "--no-color";
    arguments[argument++] = "--date=short";
    arguments[argument++] = "--format=%H%x09%ad%x09%an%x09%s";
    arguments[argument++] = count;
    if (since != NULL && is_day(since)) {
        since_option = sqlite3_mprintf("--since=%sT00:00:00", since);
        arguments[argument++] = since_option;
        arguments[argument++] = commit;
    } else if (since != NULL) {
        range = sqlite3_mprintf("%s..%s", since, commit);
        arguments[argument++] = range;
    } else {
        arguments[argument++] = commit;
    }
    if (path != NULL && strcmp(path, ".") != 0) {
        arguments[argument++] = "--";
        arguments[argument++] = path;
    }
    arguments[argument] = NULL;
    if (process_run(arguments, NULL, &output) == 0) {
        added = add_changes_from(context, output.data, depth);
    }
    process_output_free(&output);
    sqlite3_free(since_option);
    sqlite3_free(range);
    free(commit);
    free(location);
    free(checkout);
    return added;
}
