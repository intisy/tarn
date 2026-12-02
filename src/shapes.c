#include "shapes.h"

#include "history.h"
#include "memory.h"
#include "pattern.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

#define FIRST_KIND_COLUMN 6

answer_item *shape_add_fact_item(read_context *context, const char *kind, const char *columns, sqlite3_stmt *row) {
    answer_item *item = answer_add_item(&context->answer, "fact", 1);
    const char *at = columns + strcspn(columns, " ");
    int column = FIRST_KIND_COLUMN + 1;
    char *where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(row, 2),
                                  (const char *)sqlite3_column_text(row, 3), sqlite3_column_int64(row, 4));
    const char *resolution = read_column_value(columns, "resolution", row, FIRST_KIND_COLUMN);
    int computed = resolution != NULL && strcmp(resolution, "computed") == 0;
    answer_add_text(item, "subject", (const char *)sqlite3_column_text(row, 0), ANSWER_SHOW_VALUE);
    answer_add_text(item, "fact_kind", kind, ANSWER_SHOW_VALUE);
    read_add_fact_object(item, (const char *)sqlite3_column_text(row, 1), resolution, where);
    while (*at == ' ') {
        at++;
    }
    while (*at != '\0') {
        size_t length = strcspn(at, " ");
        char *name = memory_copy_bytes(at, length);
        const char *value = (const char *)sqlite3_column_text(row, column++);
        if (value != NULL && value[0] != '\0') {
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
    answer_add_text(item, "at", where, computed ? ANSWER_SHOW_HIDDEN : ANSWER_SHOW_VALUE);
    sqlite3_free(where);
    return item;
}

/** The pattern's query prepared with its parameters bound, NULL when SQLite refuses it. */
static sqlite3_stmt *prepare_pattern(read_context *context, const char *kind, const char *subject, const char *object) {
    tarn_pattern pattern;
    string_list parameters;
    sqlite3_stmt *query;
    char *sql;
    size_t index;
    memset(&pattern, 0, sizeof pattern);
    pattern.subject = (char *)subject;
    pattern.kind = (char *)kind;
    pattern.object = (char *)object;
    string_list_init(&parameters);
    sql = tarn_pattern_sql(&pattern, &parameters);
    query = read_prepare(context, sql);
    for (index = 0; query != NULL && index < parameters.count; index++) {
        sqlite3_bind_text(query, (int)index + 1, parameters.items[index], -1, SQLITE_TRANSIENT);
    }
    free(sql);
    string_list_free(&parameters);
    return query;
}

static void add_shape_item(read_context *context, const char *name, const char *note) {
    answer_item *item = answer_add_item(&context->answer, "shape", 0);
    answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
    answer_add_text(item, "note", note, ANSWER_SHOW_VALUE);
}

int shape_facts(read_context *context, const char *name, const char *kind, const char *subject, const char *object,
                const char *note) {
    sqlite3_stmt *query = prepare_pattern(context, kind, subject, object);
    char *columns = tarn_pattern_columns(kind);
    char *text;
    long long count = 0;
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        count++;
    }
    text = sqlite3_mprintf("%lld %s %s%s", count, kind, count == 1 ? "fact" : "facts", note);
    add_shape_item(context, name, text);
    sqlite3_free(text);
    sqlite3_reset(query);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        shape_add_fact_item(context, kind, columns, query);
    }
    sqlite3_finalize(query);
    free(columns);
    return count > 0;
}

/** The repo's names a pin of a sibling folder can carry: the last part of each alias. */
static void folder_names(const string_list *aliases, string_list *names) {
    size_t index;
    string_list_init(names);
    for (index = 0; index < aliases->count; index++) {
        const char *slash = strrchr(aliases->items[index], '/');
        const char *name = slash != NULL ? slash + 1 : aliases->items[index];
        if (!string_list_contains(names, name)) {
            string_list_push(names, name);
        }
    }
}

static int contains_ignoring_case(const string_list *list, const char *text) {
    size_t index;
    for (index = 0; index < list->count; index++) {
        if (text_equal_ignoring_case(list->items[index], text)) {
            return 1;
        }
    }
    return 0;
}

/** How a pin names the repo: `remote` by `<account>/<name>`, `folder name` by a sibling's folder, else NULL. */
static const char *pin_match(const string_list *aliases, const string_list *names, const char *target) {
    if (strchr(target, '/') != NULL) {
        return contains_ignoring_case(aliases, target) ? "remote" : NULL;
    }
    return contains_ignoring_case(names, target) ? "folder name" : NULL;
}

int shape_pinned_by(read_context *context, const char *repo) {
    sqlite3_stmt *query = prepare_pattern(context, "pins", "?", "?");
    char *columns = tarn_pattern_columns("pins");
    string_list aliases;
    string_list names;
    long long matched = 0;
    long long computed = 0;
    int pass;
    read_repo_aliases(context, repo, &aliases);
    folder_names(&aliases, &names);
    for (pass = 0; pass < 2; pass++) {
        sqlite3_reset(query);
        while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
            const char *target = read_column_value(columns, "target", query, FIRST_KIND_COLUMN);
            const char *resolution = read_column_value(columns, "resolution", query, FIRST_KIND_COLUMN);
            const char *match = target != NULL && strcmp((const char *)sqlite3_column_text(query, 0), repo) != 0
                                    ? pin_match(&aliases, &names, target)
                                    : NULL;
            if (pass == 0 && resolution != NULL && strcmp(resolution, "computed") == 0) {
                computed++;
            } else if (pass == 0 && match != NULL) {
                matched++;
            } else if (pass == 1 && match != NULL && (resolution == NULL || strcmp(resolution, "computed") != 0)) {
                answer_item *item = shape_add_fact_item(context, "pins", columns, query);
                answer_add_text(item, "matched_by", match, ANSWER_SHOW_NAMED);
            }
        }
        if (pass == 0) {
            char *note = sqlite3_mprintf("%lld %s naming %s; %lld computed %s in scope %s no repo", matched,
                                         matched == 1 ? "pin" : "pins", repo, computed,
                                         computed == 1 ? "pin" : "pins", computed == 1 ? "names" : "name");
            add_shape_item(context, "pinned-by", note);
            sqlite3_free(note);
        }
    }
    sqlite3_finalize(query);
    free(columns);
    string_list_free(&aliases);
    string_list_free(&names);
    return matched > 0;
}

/** A link's target as a path in the repo it leads into, `.` for the repo itself, or NULL when it leads elsewhere. */
static char *linked_path(const char *link_repo, const char *target, const char *repo, const string_list *aliases) {
    static const char github[] = "https://github.com/";
    size_t length = strcspn(target, "#?");
    char *path;
    if (strncmp(target, github, sizeof github - 1) != 0) {
        if (strcmp(link_repo, repo) != 0) {
            return NULL;
        }
        path = memory_copy_bytes(target, length);
    } else {
        const char *rest = NULL;
        size_t index;
        for (index = 0; rest == NULL && index < aliases->count; index++) {
            size_t alias = strlen(aliases->items[index]);
            if (strncmp(target + sizeof github - 1, aliases->items[index], alias) == 0) {
                rest = target + sizeof github - 1 + alias;
            }
        }
        if (rest == NULL) {
            return NULL;
        }
        length -= (size_t)(rest - target);
        if (length == 0 || (length == 1 && rest[0] == '/') || (length == 4 && strncmp(rest, ".git", 4) == 0)) {
            return memory_copy_string(".");
        }
        if (strncmp(rest, "/blob/", 6) != 0 && strncmp(rest, "/tree/", 6) != 0) {
            return NULL;
        }
        rest += 6;
        length -= 6;
        index = strcspn(rest, "/");
        if (index >= length) {
            return memory_copy_string(".");
        }
        path = memory_copy_bytes(rest + index + 1, length - index - 1);
    }
    length = strlen(path);
    while (length > 0 && path[length - 1] == '/') {
        path[--length] = '\0';
    }
    if (length == 0) {
        free(path);
        return memory_copy_string(".");
    }
    return path;
}

/** The section of a file holding a line: the last that starts at or before it, else the first. */
static void add_section_at(read_context *context, const char *repo, const char *file, long long line, const char *via,
                           const char *at, string_list *listed) {
    sqlite3_stmt *query = read_prepare(context, "SELECT s.line, s.title, " READ_EFFECTIVE_KIND("s", "r")
                                                " FROM section s" READ_SCOPED_SECTION
                                                "WHERE s.repo = ?1 AND s.file = ?2 ORDER BY s.line <= ?3 DESC, CASE WHEN "
                                                "s.line <= ?3 THEN -s.line ELSE s.line END LIMIT 1");
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, file, -1, SQLITE_STATIC);
    sqlite3_bind_int64(query, 3, line);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        char *name = sqlite3_mprintf("%s/%s:%lld", repo, file, sqlite3_column_int64(query, 0));
        if (!string_list_contains(listed, name)) {
            answer_item *item = answer_add_item(&context->answer, "section", 1);
            answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
            answer_add_text(item, "title", (const char *)sqlite3_column_text(query, 1), ANSWER_SHOW_VALUE);
            answer_add_text(item, "tarn_kind", (const char *)sqlite3_column_text(query, 2), ANSWER_SHOW_VALUE);
            answer_add_text(item, "via", via, ANSWER_SHOW_NAMED);
            if (at != NULL) {
                answer_add_text(item, "at", at, ANSWER_SHOW_NAMED);
            }
            string_list_push(listed, name);
        }
        sqlite3_free(name);
    }
    sqlite3_finalize(query);
}

int shape_explains(read_context *context, const tarn_target *target) {
    sqlite3_stmt *query = read_prepare(context, "SELECT l.repo, l.file, l.line, l.target, l.relation FROM link l JOIN "
                                                "scope_file r ON r.repo = l.repo AND r.file = l.file AND r.blob = l.blob "
                                                "WHERE (l.repo = ?1 AND l.relation IN ('explains', 'links-to')) OR "
                                                "(l.relation = 'links-to' AND (l.target LIKE 'https://github.com/' || ?2 "
                                                "|| '%' OR l.target LIKE 'https://github.com/' || ?3 || '%')) ORDER BY "
                                                "l.relation = 'explains' DESC, l.repo = ?1 DESC, l.repo, l.file, l.line");
    const char *wanted = target->kind == TARGET_REPO ? "." : target->path;
    string_list aliases;
    string_list listed;
    char *note;
    int found;
    read_repo_aliases(context, target->key, &aliases);
    string_list_init(&listed);
    sqlite3_bind_text(query, 1, target->key, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, aliases.items[0], -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, aliases.items[aliases.count - 1], -1, SQLITE_STATIC);
    note = target->kind == TARGET_REPO ? sqlite3_mprintf("%s", target->key)
                                       : sqlite3_mprintf("%s/%s", target->key, target->path);
    add_shape_item(context, "explains", note);
    sqlite3_free(note);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *repo = (const char *)sqlite3_column_text(query, 0);
        const char *file = (const char *)sqlite3_column_text(query, 1);
        const char *relation = (const char *)sqlite3_column_text(query, 4);
        char *path = linked_path(repo, (const char *)sqlite3_column_text(query, 3), target->key, &aliases);
        int names = path != NULL && strcmp(path, wanted) == 0 && !(strcmp(repo, target->key) == 0 &&
                                                                    strcmp(file, wanted) == 0);
        if (names) {
            int mirror = strcmp(relation, "explains") == 0;
            char *at = mirror ? NULL : sqlite3_mprintf("%s/%s:%lld", repo, file, sqlite3_column_int64(query, 2));
            add_section_at(context, repo, file, sqlite3_column_int64(query, 2), mirror ? "source doc" : "link", at,
                           &listed);
            sqlite3_free(at);
        }
        free(path);
    }
    sqlite3_finalize(query);
    found = listed.count > 0;
    string_list_free(&aliases);
    string_list_free(&listed);
    return found;
}

int shape_changed(read_context *context, const tarn_target *target, const char *since, size_t limit) {
    const char *path = target->kind == TARGET_REPO ? NULL : target->path;
    size_t shape_index = context->answer.count;
    char *entity = path != NULL ? sqlite3_mprintf("%s/%s", target->key, path) : sqlite3_mprintf("%s", target->key);
    char *note;
    long added;
    answer_add_text(answer_add_item(&context->answer, "shape", 0), "name", "changed", ANSWER_SHOW_VALUE);
    added = history_add_changes(context, target->key, path, since, limit, 1);
    if (added < 0) {
        note = sqlite3_mprintf("git could not read the history of %s%s%s", entity, since != NULL ? " since " : "",
                               since != NULL ? since : "");
    } else {
        note = sqlite3_mprintf("%lld %s to %s%s%s, newest first, at most %lld", (long long)added,
                               added == 1 ? "change" : "changes", entity, since != NULL ? " since " : "",
                               since != NULL ? since : "", (long long)limit);
    }
    answer_add_text(&context->answer.items[shape_index], "note", note, ANSWER_SHOW_VALUE);
    sqlite3_free(note);
    sqlite3_free(entity);
    return added > 0 ? 1 : added < 0 ? -1 : 0;
}

/** Adds the open tasks a queue repo holds as `task` items under a `queue` item with its counts; 1 when it holds any. */
static int add_queue(read_context *context, const char *repo) {
    sqlite3_stmt *query = read_prepare(context, "SELECT t.identifier, t.state, t.title, t.file, t.line FROM task t JOIN "
                                                "scope_file s ON s.repo = t.repo AND s.file = t.file AND s.blob = "
                                                "t.blob WHERE t.repo = ?1 ORDER BY t.file, t.line");
    size_t queue_index = context->answer.count;
    long long open = 0;
    long long closed = 0;
    char *text;
    answer_add_text(answer_add_item(&context->answer, "queue", 0), "repo", repo, ANSWER_SHOW_VALUE);
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *state = (const char *)sqlite3_column_text(query, 1);
        if (state != NULL && (strcmp(state, "open") == 0 || strcmp(state, "active") == 0 || strcmp(state, "blocked") == 0)) {
            answer_item *item = answer_add_item(&context->answer, "task", 1);
            char *where = sqlite3_mprintf("%s/%s:%lld", repo, (const char *)sqlite3_column_text(query, 3),
                                          sqlite3_column_int64(query, 4));
            answer_add_text(item, "identifier", (const char *)sqlite3_column_text(query, 0), ANSWER_SHOW_VALUE);
            answer_add_text(item, "state", state, ANSWER_SHOW_VALUE);
            answer_add_text(item, "title", (const char *)sqlite3_column_text(query, 2), ANSWER_SHOW_VALUE);
            answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
            sqlite3_free(where);
            open++;
        } else {
            closed++;
        }
    }
    sqlite3_finalize(query);
    text = sqlite3_mprintf("%lld open, %lld closed", open, closed);
    answer_add_shown(&context->answer.items[queue_index], "open", text, text);
    sqlite3_free(text);
    return open + closed > 0;
}

#define QUEUE_FILE_CONDITION "(s.file = 'TASKS.md' OR s.file GLOB '*/TASKS.md')"

/** Each repo in scope holding a queue that the statement's one parameter selects, into queues once each. */
static int collect_queues(read_context *context, const char *sql, const char *name, string_list *queues) {
    sqlite3_stmt *query = read_prepare(context, sql);
    int found = 0;
    sqlite3_bind_text(query, 1, name, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *repo = (const char *)sqlite3_column_text(query, 0);
        found = 1;
        if (!string_list_contains(queues, repo)) {
            string_list_push(queues, repo);
        }
    }
    sqlite3_finalize(query);
    return found;
}

/**
 * The queues that hold a repo's tasks: its own, else those of the repos beside it in its folder (a project's docs
 * repo), else those of its org's docs trees.
 */
static void queues_of_repo(read_context *context, const char *repo, string_list *queues) {
    if (collect_queues(context, "SELECT DISTINCT s.repo FROM scope_file s WHERE s.repo = ?1 AND " QUEUE_FILE_CONDITION,
                       repo, queues) ||
        collect_queues(context, "SELECT DISTINCT s.repo FROM scope_file s JOIN repo q ON q.key = s.repo JOIN repo r ON "
                                "r.key = ?1 WHERE q.parent IS r.parent AND " QUEUE_FILE_CONDITION " ORDER BY s.repo",
                       repo, queues)) {
        return;
    }
    collect_queues(context, "SELECT DISTINCT s.repo FROM scope_file s JOIN repo q ON q.key = s.repo JOIN repo r ON r.key "
                            "= ?1 WHERE q.org IS r.org AND s.org_tree AND " QUEUE_FILE_CONDITION " ORDER BY s.repo",
                   repo, queues);
}

int shape_queue(read_context *context, const string_list *repos, const string_list *orgs) {
    string_list queues;
    size_t index;
    int found = 0;
    string_list_init(&queues);
    for (index = 0; index < repos->count; index++) {
        queues_of_repo(context, repos->items[index], &queues);
    }
    for (index = 0; index < orgs->count; index++) {
        collect_queues(context, "SELECT DISTINCT s.repo FROM scope_file s JOIN repo r ON r.key = s.repo WHERE (r.org = ?1 "
                                "OR r.org GLOB ?1 || '/*' OR r.parent = ?1) AND " QUEUE_FILE_CONDITION " ORDER BY s.repo",
                       orgs->items[index], &queues);
    }
    for (index = 0; index < queues.count; index++) {
        found |= add_queue(context, queues.items[index]);
    }
    string_list_free(&queues);
    return found;
}

int shape_reads_env(read_context *context, const char *variable) {
    sqlite3_stmt *query = prepare_pattern(context, "reads-env", "?", variable);
    char *columns = tarn_pattern_columns("reads-env");
    size_t shape_index = context->answer.count;
    long long count = 0;
    char *note;
    answer_add_text(answer_add_item(&context->answer, "shape", 0), "name", "reads-env", ANSWER_SHOW_VALUE);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *name = read_column_value(columns, "variable", query, FIRST_KIND_COLUMN);
        const char *passed_to = read_column_value(columns, "passed_to", query, FIRST_KIND_COLUMN);
        answer_item *item = answer_add_item(&context->answer, "fact", 1);
        char *where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(query, 2),
                                      (const char *)sqlite3_column_text(query, 3), sqlite3_column_int64(query, 4));
        char *text = passed_to != NULL ? sqlite3_mprintf("passes %s to %s", name, passed_to)
                                       : sqlite3_mprintf("reads %s", name);
        answer_add_text(item, "subject", (const char *)sqlite3_column_text(query, 0), ANSWER_SHOW_VALUE);
        answer_add_text(item, "variable", name, ANSWER_SHOW_HIDDEN);
        answer_add_shown(item, "passed_to", passed_to != NULL ? passed_to : "", text);
        answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
        sqlite3_free(text);
        sqlite3_free(where);
        count++;
    }
    note = sqlite3_mprintf("%lld reads-env %s%s%s, each with the workflow or action its job or step uses", count,
                           count == 1 ? "fact" : "facts", strcmp(variable, "?") != 0 ? " naming " : "",
                           strcmp(variable, "?") != 0 ? variable : "");
    answer_add_text(&context->answer.items[shape_index], "note", note, ANSWER_SHOW_VALUE);
    sqlite3_free(note);
    sqlite3_finalize(query);
    free(columns);
    return count > 0;
}
