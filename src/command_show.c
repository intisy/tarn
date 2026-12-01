#include "command.h"
#include "history.h"
#include "memory.h"
#include "reading.h"
#include "schema.h"
#include "target.h"

#include <stdlib.h>
#include <string.h>

static const char usage[] = "usage: tarn show <org | repo | repo/folder | repo/file[#heading | :line]> [--json] "
                            "[--all | --org <org> | --repo <repo>] [--branch development|default]\n";

static char *joined(const char *first, const char *separator, const char *second) {
    char *text = memory_allocate(strlen(first) + strlen(separator) + strlen(second) + 1);
    sprintf(text, "%s%s%s", first, separator, second);
    return text;
}

static void add_reason(answer_item *item, const char *reason) {
    char *text = joined("by ", "", reason);
    answer_add_shown(item, "reason", reason, text);
    free(text);
}

static void add_repo_line(read_context *context, const char *key, int depth) {
    sqlite3_stmt *query = read_prepare(context, "SELECT purpose, follows_tarn FROM repo WHERE key = ?");
    answer_item *item = answer_add_item(&context->answer, "repo", depth);
    answer_add_text(item, "key", key, ANSWER_SHOW_VALUE);
    sqlite3_bind_text(query, 1, key, -1, SQLITE_STATIC);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *purpose = (const char *)sqlite3_column_text(query, 0);
        const char *follows = (const char *)sqlite3_column_text(query, 1);
        read_add_purpose(item, "purpose", purpose);
        if (follows != NULL) {
            char *text = joined("follows tarn ", "", follows);
            answer_add_shown(item, "follows_tarn", follows, text);
            free(text);
        }
    }
    sqlite3_finalize(query);
}

static void show_org(read_context *context, const tarn_target *target) {
    sqlite3_stmt *self = read_prepare(context, "SELECT kind, reason FROM org WHERE key = ?");
    sqlite3_stmt *children = read_prepare(context,
                                          "SELECT key, kind, reason, 0 FROM org WHERE parent = ?1 UNION ALL SELECT "
                                          "r.key, 'repo', NULL, s.org_tree FROM repo r JOIN scope_read s ON s.repo = "
                                          "r.key WHERE r.parent = ?1 ORDER BY 1");
    sqlite3_bind_text(self, 1, target->key, -1, SQLITE_STATIC);
    if (self != NULL && sqlite3_step(self) == SQLITE_ROW) {
        answer_item *item = answer_add_item(&context->answer, (const char *)sqlite3_column_text(self, 0), 0);
        answer_add_text(item, "key", target->key, ANSWER_SHOW_VALUE);
        add_reason(item, (const char *)sqlite3_column_text(self, 1));
    }
    sqlite3_bind_text(children, 1, target->key, -1, SQLITE_STATIC);
    while (children != NULL && sqlite3_step(children) == SQLITE_ROW) {
        const char *key = (const char *)sqlite3_column_text(children, 0);
        const char *kind = (const char *)sqlite3_column_text(children, 1);
        if (strcmp(kind, "repo") == 0) {
            add_repo_line(context, key, 1);
            if (sqlite3_column_int(children, 3)) {
                answer_add_shown_number(&context->answer.items[context->answer.count - 1], "docs_tree", 1,
                                        "the org docs tree");
            }
        } else {
            answer_item *item = answer_add_item(&context->answer, kind, 1);
            answer_add_text(item, "key", key, ANSWER_SHOW_VALUE);
            add_reason(item, (const char *)sqlite3_column_text(children, 2));
        }
    }
    sqlite3_finalize(self);
    sqlite3_finalize(children);
}

static void add_read_at(read_context *context, answer_item *item, const char *key) {
    sqlite3_stmt *query = read_prepare(context, "SELECT b.branch, b.commit_id, b.ref, b.source, b.fetched_at, b.ahead "
                                                "FROM branch_read b JOIN scope_read s ON s.repo = b.repo AND s.role = "
                                                "b.role WHERE b.repo = ?");
    sqlite3_bind_text(query, 1, key, -1, SQLITE_STATIC);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *branch = (const char *)sqlite3_column_text(query, 0);
        const char *commit = (const char *)sqlite3_column_text(query, 1);
        const char *ref = (const char *)sqlite3_column_text(query, 2);
        int remote = strcmp((const char *)sqlite3_column_text(query, 3), "remote") == 0;
        long long fetched = sqlite3_column_int64(query, 4);
        long long ahead = sqlite3_column_int64(query, 5);
        char day[11] = "unknown";
        char *text;
        if (fetched > 0) {
            read_format_day(fetched, day);
        }
        text = remote ? sqlite3_mprintf("%s at %.7s (%s, fetched %s)", branch, commit, ref, day)
                      : sqlite3_mprintf("%s at %.7s (local branch)", branch, commit);
        answer_add_shown(item, "read_at", text, text);
        answer_add_text(item, "branch", branch, ANSWER_SHOW_HIDDEN);
        answer_add_text(item, "commit", commit, ANSWER_SHOW_HIDDEN);
        answer_add_text(item, "ref", ref, ANSWER_SHOW_HIDDEN);
        if (fetched > 0) {
            answer_add_text(item, "fetched", day, ANSWER_SHOW_HIDDEN);
        }
        if (ahead > 0) {
            sqlite3_free(text);
            text = sqlite3_mprintf("%lld local commits ahead", ahead);
            answer_add_shown_number(item, "ahead", ahead, text);
        }
        sqlite3_free(text);
    }
    sqlite3_finalize(query);
}

static void show_repo_header(read_context *context, const char *key) {
    sqlite3_stmt *query = read_prepare(context, "SELECT org, follows_tarn, dirty, purpose, host, account, remote_url, "
                                                "vendored, empty, (SELECT count(DISTINCT object) FROM unreadable WHERE "
                                                "unreadable.repo = repo.key) FROM repo WHERE key = ?");
    answer_item *item = answer_add_item(&context->answer, "repo", 0);
    answer_add_text(item, "key", key, ANSWER_SHOW_VALUE);
    sqlite3_bind_text(query, 1, key, -1, SQLITE_STATIC);
    if (query == NULL || sqlite3_step(query) != SQLITE_ROW) {
        sqlite3_finalize(query);
        return;
    }
    if (sqlite3_column_text(query, 0) != NULL) {
        answer_add_text(item, "org", (const char *)sqlite3_column_text(query, 0), ANSWER_SHOW_NAMED);
    } else {
        answer_add_shown_number(item, "root_repo", 1, "root repo, in no org");
    }
    if (sqlite3_column_text(query, 1) != NULL) {
        char *text = joined("follows tarn ", "", (const char *)sqlite3_column_text(query, 1));
        answer_add_shown(item, "follows_tarn", (const char *)sqlite3_column_text(query, 1), text);
        free(text);
    }
    add_read_at(context, item, key);
    if (sqlite3_column_int(query, 2)) {
        answer_add_shown_number(item, "dirty", 1, "dirty");
    }
    if (sqlite3_column_int(query, 7)) {
        answer_add_shown_number(item, "vendored", 1, "vendored, never read");
    }
    if (sqlite3_column_int(query, 8)) {
        answer_add_shown_number(item, "empty", 1, "empty");
    }
    if (sqlite3_column_int64(query, 9) > 0) {
        long long count = sqlite3_column_int64(query, 9);
        char text[64];
        snprintf(text, sizeof text, "%lld %s unreadable", count, count == 1 ? "object" : "objects");
        answer_add_shown_number(item, "objects_unreadable", count, text);
    }
    item = answer_add_item(&context->answer, "purpose", 1);
    read_add_purpose(item, "text", (const char *)sqlite3_column_text(query, 3));
    if (sqlite3_column_text(query, 6) != NULL) {
        item = answer_add_item(&context->answer, "remote", 1);
        answer_add_text(item, "host", (const char *)sqlite3_column_text(query, 4), ANSWER_SHOW_HIDDEN);
        answer_add_text(item, "account", (const char *)sqlite3_column_text(query, 5), ANSWER_SHOW_HIDDEN);
        answer_add_text(item, "url", (const char *)sqlite3_column_text(query, 6), ANSWER_SHOW_VALUE);
    } else {
        answer_add_item(&context->answer, "no remote", 1);
    }
    sqlite3_finalize(query);
}

/** One line per current doc: the name to show next and the doc's first heading. */
static void show_repo_docs(read_context *context, const char *key) {
    sqlite3_stmt *query = read_prepare(
        context, "SELECT f.path, (SELECT title FROM section WHERE section.repo = f.repo AND section.file = f.path AND "
                 "section.blob = f.blob ORDER BY line LIMIT 1) FROM file f JOIN scope_read s ON s.repo = f.repo AND "
                 "s.role = f.role WHERE f.repo = ? AND " READ_EFFECTIVE_KIND("f", "s") " = 'current' ORDER BY "
                 "f.path");
    sqlite3_bind_text(query, 1, key, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        answer_item *item = answer_add_item(&context->answer, "doc", 1);
        char *name = joined(key, "/", (const char *)sqlite3_column_text(query, 0));
        answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
        answer_add_text(item, "title", (const char *)sqlite3_column_text(query, 1), ANSWER_SHOW_VALUE);
        free(name);
    }
    sqlite3_finalize(query);
}

static long long fact_count(read_context *context, const char *kind, const char *key) {
    char *sql = sqlite3_mprintf("SELECT count(*) FROM \"fact_%w\" f JOIN scope_file s ON s.repo = f.repo AND s.file = "
                                "f.file AND s.blob = f.blob WHERE f.repo = ?",
                                kind);
    sqlite3_stmt *query = read_prepare(context, sql);
    long long count = 0;
    sqlite3_free(sql);
    sqlite3_bind_text(query, 1, key, -1, SQLITE_STATIC);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        count = sqlite3_column_int64(query, 0);
    }
    sqlite3_finalize(query);
    return count;
}

static void show_repo_facts(read_context *context, const char *key) {
    size_t index;
    if (tarn_fact_kind_count == 0) {
        answer_item *item = answer_add_item(&context->answer, "facts", 1);
        answer_add_shown(item, "note", "no fact kind is built yet", "no fact kind is built yet");
        return;
    }
    for (index = 0; index < tarn_fact_kind_count; index++) {
        answer_item *item = answer_add_item(&context->answer, "facts", 1);
        answer_add_text(item, "kind", tarn_fact_kinds[index].kind, ANSWER_SHOW_VALUE);
        answer_add_number(item, "count", fact_count(context, tarn_fact_kinds[index].name, key), ANSWER_SHOW_VALUE);
    }
}

static void add_task_item(read_context *context, sqlite3_stmt *row, int depth) {
    answer_item *item = answer_add_item(&context->answer, "task", depth);
    char *where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(row, 3),
                                  (const char *)sqlite3_column_text(row, 4), sqlite3_column_int64(row, 5));
    answer_add_text(item, "identifier", (const char *)sqlite3_column_text(row, 0), ANSWER_SHOW_VALUE);
    answer_add_text(item, "state", (const char *)sqlite3_column_text(row, 1), ANSWER_SHOW_VALUE);
    answer_add_text(item, "title", (const char *)sqlite3_column_text(row, 2), ANSWER_SHOW_VALUE);
    answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
    sqlite3_free(where);
}

#define LAST_CHANGES 3

static void show_repo(read_context *context, const tarn_target *target) {
    sqlite3_stmt *tasks;
    show_repo_header(context, target->key);
    show_repo_docs(context, target->key);
    show_repo_facts(context, target->key);
    tasks = read_tasks_naming(context, target->key, 1);
    while (tasks != NULL && sqlite3_step(tasks) == SQLITE_ROW) {
        add_task_item(context, tasks, 1);
    }
    sqlite3_finalize(tasks);
    history_add_changes(context, target->key, NULL, NULL, LAST_CHANGES, 1);
}

static void add_body_lines(read_context *context, const char *body, int depth) {
    const char *line = body;
    while (*line != '\0') {
        size_t length = strcspn(line, "\n");
        char *text = memory_copy_bytes(line, length);
        answer_item *item = answer_add_item(&context->answer, "line", depth);
        item->show_kind = 0;
        answer_add_text(item, "text", text, ANSWER_SHOW_VALUE);
        free(text);
        line += length;
        if (*line == '\n') {
            line++;
        }
    }
}

static void show_section(read_context *context, const tarn_target *target) {
    sqlite3_stmt *query = read_prepare(context, "SELECT s.title, s.body, " READ_EFFECTIVE_KIND("s", "r")
                                                " FROM section s" READ_SCOPED_SECTION
                                                "WHERE s.repo = ? AND s.file = ? AND s.line = ?");
    sqlite3_bind_text(query, 1, target->key, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, target->path, -1, SQLITE_STATIC);
    sqlite3_bind_int64(query, 3, target->line);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        answer_item *item = answer_add_item(&context->answer, "section", 0);
        char *name = sqlite3_mprintf("%s/%s:%lld", target->key, target->path, target->line);
        answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
        answer_add_text(item, "title", (const char *)sqlite3_column_text(query, 0), ANSWER_SHOW_VALUE);
        answer_add_text(item, "tarn_kind", (const char *)sqlite3_column_text(query, 2), ANSWER_SHOW_VALUE);
        sqlite3_free(name);
        add_body_lines(context, (const char *)sqlite3_column_text(query, 1), 1);
    }
    sqlite3_finalize(query);
}

static void show_file(read_context *context, const tarn_target *target) {
    sqlite3_stmt *query = read_prepare(context, "SELECT s.line, s.title FROM section s" READ_SCOPED_SECTION
                                                "WHERE s.repo = ? AND s.file = ? ORDER BY s.line");
    sqlite3_stmt *kind = read_prepare(context, "SELECT " READ_EFFECTIVE_KIND("f", "r")
                                               " FROM file f JOIN scope_read r ON r.repo = f.repo AND r.role = "
                                               "f.role WHERE f.repo = ? AND f.path = ?");
    answer_item *item = answer_add_item(&context->answer, "file", 0);
    char *name = joined(target->key, "/", target->path);
    answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
    sqlite3_bind_text(kind, 1, target->key, -1, SQLITE_STATIC);
    sqlite3_bind_text(kind, 2, target->path, -1, SQLITE_STATIC);
    if (kind != NULL && sqlite3_step(kind) == SQLITE_ROW && sqlite3_column_text(kind, 0) != NULL) {
        answer_add_text(item, "tarn_kind", (const char *)sqlite3_column_text(kind, 0), ANSWER_SHOW_VALUE);
    }
    sqlite3_bind_text(query, 1, target->key, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, target->path, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        char *section = sqlite3_mprintf("%s:%lld", name, sqlite3_column_int64(query, 0));
        item = answer_add_item(&context->answer, "section", 1);
        answer_add_text(item, "name", section, ANSWER_SHOW_VALUE);
        answer_add_text(item, "title", (const char *)sqlite3_column_text(query, 1), ANSWER_SHOW_VALUE);
        sqlite3_free(section);
    }
    free(name);
    sqlite3_finalize(kind);
    sqlite3_finalize(query);
    history_add_changes(context, target->key, target->path, NULL, LAST_CHANGES, 1);
}

static void show_folder_explanation(read_context *context, const tarn_target *target) {
    sqlite3_stmt *query = read_prepare(context, "SELECT l.file FROM link l JOIN scope_file r ON r.repo = l.repo AND "
                                                "r.file = l.file AND r.blob = l.blob WHERE l.repo = ? AND l.relation = "
                                                "'explains' AND l.target = ? ORDER BY l.file");
    sqlite3_stmt *body = read_prepare(context, "SELECT s.body FROM section s" READ_SCOPED_SECTION
                                               "WHERE s.repo = ? AND s.file = ? ORDER BY s.line LIMIT 1");
    sqlite3_bind_text(query, 1, target->key, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, target->path, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *file = (const char *)sqlite3_column_text(query, 0);
        answer_item *item = answer_add_item(&context->answer, "explained by", 1);
        char *name = joined(target->key, "/", file);
        answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
        free(name);
        sqlite3_reset(body);
        sqlite3_bind_text(body, 1, target->key, -1, SQLITE_STATIC);
        sqlite3_bind_text(body, 2, file, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(body) == SQLITE_ROW && sqlite3_column_text(body, 0) != NULL) {
            add_body_lines(context, (const char *)sqlite3_column_text(body, 0), 2);
        }
    }
    sqlite3_finalize(body);
    sqlite3_finalize(query);
}

static void show_folder(read_context *context, const tarn_target *target) {
    sqlite3_stmt *files = read_prepare(context, "SELECT f.path FROM file f JOIN scope_read r ON r.repo = f.repo AND "
                                                "r.role = f.role WHERE f.repo = ?1 AND substr(f.path, 1, length(?2) + "
                                                "1) = ?2 || '/' ORDER BY f.path");
    sqlite3_stmt *linked = read_prepare(context, "SELECT l.repo, l.file, l.line FROM link l JOIN scope_file r ON "
                                                 "r.repo = l.repo AND r.file = l.file AND r.blob = l.blob WHERE "
                                                 "l.relation = 'links-to' AND l.target = ?2 AND l.repo = ?1 ORDER BY "
                                                 "l.file, l.line");
    answer_item *item = answer_add_item(&context->answer, "folder", 0);
    char *name = joined(target->key, "/", target->path);
    answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
    free(name);
    show_folder_explanation(context, target);
    sqlite3_bind_text(files, 1, target->key, -1, SQLITE_STATIC);
    sqlite3_bind_text(files, 2, target->path, -1, SQLITE_STATIC);
    while (files != NULL && sqlite3_step(files) == SQLITE_ROW) {
        char *file = joined(target->key, "/", (const char *)sqlite3_column_text(files, 0));
        item = answer_add_item(&context->answer, "file", 1);
        answer_add_text(item, "name", file, ANSWER_SHOW_VALUE);
        free(file);
    }
    sqlite3_bind_text(linked, 1, target->key, -1, SQLITE_STATIC);
    sqlite3_bind_text(linked, 2, target->path, -1, SQLITE_STATIC);
    while (linked != NULL && sqlite3_step(linked) == SQLITE_ROW) {
        char *where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(linked, 0),
                                      (const char *)sqlite3_column_text(linked, 1), sqlite3_column_int64(linked, 2));
        item = answer_add_item(&context->answer, "linked from", 1);
        answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
        sqlite3_free(where);
    }
    sqlite3_finalize(files);
    sqlite3_finalize(linked);
    history_add_changes(context, target->key, target->path, NULL, LAST_CHANGES, 1);
}

int command_show_run(int argument_count, char **arguments) {
    read_options options;
    read_context context;
    tarn_target target;
    int result;
    if (!read_parse_options(argument_count, arguments, usage, 0, &options)) {
        return EXIT_BAD_USAGE;
    }
    if (options.word_count != 1) {
        fputs(usage, stderr);
        free((void *)options.words);
        return EXIT_BAD_USAGE;
    }
    options.target_name = options.words[0];
    memset(&target, 0, sizeof target);
    result = read_open(&context, "show", &options);
    if (result == 0) {
        result = tarn_target_resolve(&context, options.words[0], &target);
    }
    if (result != 0) {
        tarn_target_free(&target);
        read_close(&context);
        return result;
    }
    if (target.kind == TARGET_ORG) {
        show_org(&context, &target);
    } else if (target.kind == TARGET_REPO) {
        show_repo(&context, &target);
    } else if (target.kind == TARGET_FOLDER) {
        show_folder(&context, &target);
    } else if (target.kind == TARGET_FILE) {
        show_file(&context, &target);
    } else {
        show_section(&context, &target);
    }
    tarn_target_free(&target);
    read_finish(&context, stdout);
    return 0;
}
