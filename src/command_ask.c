#include "command.h"
#include "memory.h"
#include "pattern.h"
#include "rank.h"
#include "reading.h"
#include "references.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char usage[] = "usage: tarn ask \"<words>\" [--json] [--records] [--limit <n>] [--all | --org <org> | "
                            "--repo <repo>] [--branch development|default]\n";

#define DEFAULT_LIMIT 10
#define MOST_SHARED_NAME 3

/** A shape the words can be read as: the words that select it, any of each group, and the fact kind it reads. */
typedef struct {
    const char *name;
    const char *const *first;
    const char *const *second;
    const char *fact_kind;
} ask_shape;

static const char *const writing[] = {"write", "writes", "writing", "written", "wrote", NULL};
static const char *const reading_words[] = {"read", "reads", "reading", NULL};
static const char *const files[] = {"file", "files", "path", "paths", NULL};
static const char *const calling[] = {"call", "calls", "calling", "called", "caller", "callers", NULL};
static const char *const workflows[] = {"workflow", "workflows", ".yml", NULL};
static const char *const pinning[] = {"pin", "pins", "pinned", "pinning", NULL};
static const char *const tasks_words[] = {"task", "tasks", "queue", NULL};
static const char *const using_words[] = {"use",        "uses",       "using",       "used",      "consume",
                                          "consumes",   "consuming",  "consumer",    "consumers", "reference",
                                          "references", "referencing", "mention",    "mentions",  NULL};

static const ask_shape shapes[] = {
    {"files written", writing, files, "writes-file"},
    {"files read", reading_words, files, "reads-file"},
    {"who-calls", calling, workflows, "calls-workflow"},
    {"who-calls", calling, NULL, "references"},
    {"uses", using_words, NULL, "references"},
    {"pins", pinning, NULL, "pins"},
    {"tasks", tasks_words, NULL, NULL},
};

typedef struct {
    string_list words;
    string_list terms;
    string_list repos;
    string_list orgs;
    const ask_shape *shape;
    int what_is;
    const char *question;
} ask_reading;

/** The question's words in lower case, with dots, slashes and hyphens kept so names such as `merge.yml` survive. */
static void split_words(const char *question, string_list *words) {
    const unsigned char *at = (const unsigned char *)question;
    string_list_init(words);
    while (*at != '\0') {
        char word[128];
        size_t length = 0;
        while (*at != '\0' && !(isalnum(*at) || *at >= 0x80 || *at == '.' || *at == '_')) {
            at++;
        }
        while (*at != '\0' && (isalnum(*at) || *at >= 0x80 || strchr("._/-", *at) != NULL)) {
            if (length + 1 < sizeof word) {
                word[length++] = (char)tolower(*at);
            }
            at++;
        }
        while (length > 0 && strchr(".-/", word[length - 1]) != NULL) {
            length--;
        }
        word[length] = '\0';
        if (length > 0) {
            string_list_push(words, word);
        }
    }
}

static int has_any(const string_list *words, const char *const *group) {
    size_t index;
    size_t word;
    if (group == NULL) {
        return 1;
    }
    for (index = 0; group[index] != NULL; index++) {
        for (word = 0; word < words->count; word++) {
            const char *candidate = words->items[word];
            size_t length = strlen(candidate);
            size_t wanted = strlen(group[index]);
            if (strcmp(candidate, group[index]) == 0 ||
                (group[index][0] == '.' && length > wanted && strcmp(candidate + length - wanted, group[index]) == 0)) {
                return 1;
            }
        }
    }
    return 0;
}

/**
 * A key counts as named when a word of the question is the key itself, or is its last part, ignoring case, when that
 * part has 3 letters or more and at most MOST_SHARED_NAME entities share it: `docs` names no repo on a tree where every
 * org has one.
 */
static void find_named(read_context *context, const char *sql, const string_list *words, string_list *found) {
    sqlite3_stmt *query = read_prepare(context, sql);
    string_list_init(found);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *key = (const char *)sqlite3_column_text(query, 0);
        const char *name = (const char *)sqlite3_column_text(query, 1);
        int shared = sqlite3_column_int(query, 2) > MOST_SHARED_NAME;
        char lowered[256];
        size_t index;
        for (index = 0; name[index] != '\0' && index + 1 < sizeof lowered; index++) {
            lowered[index] = (char)tolower((unsigned char)name[index]);
        }
        lowered[index] = '\0';
        if (((strlen(lowered) >= 3 && !shared && string_list_contains(words, lowered)) ||
             string_list_contains(words, key)) &&
            !string_list_contains(found, key)) {
            string_list_push(found, key);
        }
    }
    sqlite3_finalize(query);
}

static void read_question(read_context *context, const char *question, ask_reading *reading) {
    size_t index;
    memset(reading, 0, sizeof *reading);
    reading->question = question;
    split_words(question, &reading->words);
    tarn_rank_terms(question, &reading->terms);
    find_named(context,
               "SELECT r.key, r.name, (SELECT count(*) FROM repo o WHERE lower(o.name) = lower(r.name)) FROM repo r "
               "JOIN scope_read s ON s.repo = r.key ORDER BY r.key",
               &reading->words, &reading->repos);
    find_named(context,
               "SELECT key, name, (SELECT count(*) FROM org o WHERE lower(o.name) = lower(org.name)) FROM org WHERE "
               "kind IN ('org', 'sub-org') ORDER BY key",
               &reading->words, &reading->orgs);
    for (index = 0; reading->shape == NULL && index < sizeof shapes / sizeof shapes[0]; index++) {
        if (has_any(&reading->words, shapes[index].first) && has_any(&reading->words, shapes[index].second) &&
            (shapes[index].fact_kind != NULL || reading->repos.count > 0)) {
            reading->shape = &shapes[index];
        }
    }
    reading->what_is = reading->shape == NULL && reading->repos.count > 0 && reading->words.count >= 2 &&
                       strcmp(reading->words.items[0], "what") == 0 &&
                       (strcmp(reading->words.items[1], "is") == 0 || strcmp(reading->words.items[1], "'s") == 0);
}

static void free_reading(ask_reading *reading) {
    string_list_free(&reading->words);
    string_list_free(&reading->terms);
    string_list_free(&reading->repos);
    string_list_free(&reading->orgs);
}

static char *joined_list(const string_list *list, const char *separator) {
    size_t total = 1;
    size_t index;
    char *text;
    for (index = 0; index < list->count; index++) {
        total += strlen(list->items[index]) + strlen(separator);
    }
    text = memory_allocate(total);
    text[0] = '\0';
    for (index = 0; index < list->count; index++) {
        if (index > 0) {
            strcat(text, separator);
        }
        strcat(text, list->items[index]);
    }
    return text;
}

static void add_reading_item(read_context *context, const ask_reading *reading) {
    answer_item *item = answer_add_item(&context->answer, "read as", 0);
    const char *shape = reading->shape != NULL ? reading->shape->name : reading->what_is ? "what-is" : "sections";
    char *terms = joined_list(&reading->terms, " ");
    char *named = joined_list(&reading->repos, ", ");
    char *orgs = joined_list(&reading->orgs, ", ");
    char *text;
    answer_add_text(item, "shape", shape, ANSWER_SHOW_VALUE);
    text = sqlite3_mprintf("words %s", terms[0] != '\0' ? terms : "(none)");
    answer_add_shown(item, "words", terms, text);
    sqlite3_free(text);
    if (named[0] != '\0') {
        text = sqlite3_mprintf("names %s", named);
        answer_add_shown(item, "repos", named, text);
        sqlite3_free(text);
    }
    if (orgs[0] != '\0') {
        text = sqlite3_mprintf("orgs %s", orgs);
        answer_add_shown(item, "orgs", orgs, text);
        sqlite3_free(text);
    }
    free(terms);
    free(named);
    free(orgs);
}

static int answer_tasks(read_context *context, const ask_reading *reading) {
    size_t index;
    int answered = 0;
    for (index = 0; index < reading->repos.count; index++) {
        sqlite3_stmt *tasks = read_tasks_naming(context, reading->repos.items[index], 0);
        while (tasks != NULL && sqlite3_step(tasks) == SQLITE_ROW) {
            answer_item *item = answer_add_item(&context->answer, "task", 0);
            char *where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(tasks, 3),
                                          (const char *)sqlite3_column_text(tasks, 4), sqlite3_column_int64(tasks, 5));
            answer_add_text(item, "identifier", (const char *)sqlite3_column_text(tasks, 0), ANSWER_SHOW_VALUE);
            answer_add_text(item, "state", (const char *)sqlite3_column_text(tasks, 1), ANSWER_SHOW_VALUE);
            answer_add_text(item, "title", (const char *)sqlite3_column_text(tasks, 2), ANSWER_SHOW_VALUE);
            answer_add_text(item, "names", reading->repos.items[index], ANSWER_SHOW_HIDDEN);
            answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
            sqlite3_free(where);
            answered = 1;
        }
        sqlite3_finalize(tasks);
    }
    return answered;
}

static int answer_what_is(read_context *context, const ask_reading *reading) {
    sqlite3_stmt *query = read_prepare(context, "SELECT purpose FROM repo WHERE key = ?");
    size_t index;
    for (index = 0; index < reading->repos.count; index++) {
        answer_item *item = answer_add_item(&context->answer, "purpose", 0);
        const char *purpose;
        sqlite3_reset(query);
        sqlite3_bind_text(query, 1, reading->repos.items[index], -1, SQLITE_STATIC);
        purpose = query != NULL && sqlite3_step(query) == SQLITE_ROW ? (const char *)sqlite3_column_text(query, 0)
                                                                     : NULL;
        answer_add_text(item, "repo", reading->repos.items[index], ANSWER_SHOW_VALUE);
        read_add_purpose(item, "text", purpose);
    }
    sqlite3_finalize(query);
    return reading->repos.count > 0;
}

/** The word naming the object a shape is asked about, one holding a dot or a slash such as `merge.yml`, or `?`. */
static const char *shape_object(const ask_reading *reading) {
    size_t index;
    for (index = 0; index < reading->words.count; index++) {
        const char *word = reading->words.items[index];
        if (strchr(word, '.') != NULL || strchr(word, '/') != NULL) {
            return word;
        }
    }
    return "?";
}

static void add_fact_item(read_context *context, const char *kind, const char *columns, sqlite3_stmt *row) {
    answer_item *item = answer_add_item(&context->answer, "fact", 1);
    const char *at = columns + strcspn(columns, " ");
    int column = 7;
    answer_add_text(item, "subject", (const char *)sqlite3_column_text(row, 0), ANSWER_SHOW_VALUE);
    answer_add_text(item, "fact_kind", kind, ANSWER_SHOW_VALUE);
    answer_add_text(item, "object", (const char *)sqlite3_column_text(row, 1), ANSWER_SHOW_VALUE);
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
    {
        char *where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(row, 2),
                                      (const char *)sqlite3_column_text(row, 3), sqlite3_column_int64(row, 4));
        answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
        sqlite3_free(where);
    }
}

/**
 * A shape over one fact kind: every fact of it in scope, about the object the words name when they name one. The
 * file shapes say which languages they read, since only CMake is extracted for them so far.
 */
static int answer_fact_shape(read_context *context, const ask_shape *shape, const char *columns,
                             const ask_reading *reading) {
    tarn_pattern pattern;
    string_list parameters;
    sqlite3_stmt *query;
    answer_item *item;
    char *sql;
    char *note;
    long long count = 0;
    size_t index;
    memset(&pattern, 0, sizeof pattern);
    pattern.subject = "?";
    pattern.kind = (char *)shape->fact_kind;
    pattern.object = (char *)shape_object(reading);
    string_list_init(&parameters);
    sql = tarn_pattern_sql(&pattern, &parameters);
    query = read_prepare(context, sql);
    for (index = 0; query != NULL && index < parameters.count; index++) {
        sqlite3_bind_text(query, (int)index + 1, parameters.items[index], -1, SQLITE_STATIC);
    }
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        count++;
    }
    item = answer_add_item(&context->answer, "shape", 0);
    note = sqlite3_mprintf("%lld %s %s%s", count, shape->fact_kind, count == 1 ? "fact" : "facts",
                           strcmp(shape->fact_kind, "writes-file") == 0 || strcmp(shape->fact_kind, "reads-file") == 0
                               ? ", read from CMake only; the gate decided against path extractors for C, TypeScript and shell"
                               : "");
    answer_add_text(item, "name", shape->name, ANSWER_SHOW_VALUE);
    answer_add_text(item, "note", note, ANSWER_SHOW_VALUE);
    sqlite3_free(note);
    sqlite3_reset(query);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        add_fact_item(context, shape->fact_kind, columns, query);
    }
    sqlite3_finalize(query);
    free(sql);
    string_list_free(&parameters);
    return count > 0;
}

/** Whether the length bytes at text equal word, ignoring ASCII case. */
static int starts_ignoring_case(const char *text, const char *word, size_t length) {
    size_t index;
    for (index = 0; index < length; index++) {
        if (text[index] == '\0' || tolower((unsigned char)text[index]) != tolower((unsigned char)word[index])) {
            return 0;
        }
    }
    return 1;
}

static int is_question_word(const char *word) {
    static const char *const ignored[] = {"who",  "what", "which", "where", "how",  "the", "a",   "an",  "of",
                                          "is",   "are",  "does",  "do",    "that", "this", "our", "we", "in",
                                          "to",   "it",   "its",   "by",    NULL};
    size_t index;
    for (index = 0; ignored[index] != NULL; index++) {
        if (strcmp(word, ignored[index]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int in_group(const char *word, const char *const *group) {
    size_t index;
    for (index = 0; group != NULL && group[index] != NULL; index++) {
        if (strcmp(word, group[index]) == 0) {
            return 1;
        }
    }
    return 0;
}

/**
 * The symbol a references shape asks about, spelt as the question spells it, since identifiers are compared by case:
 * the first word after the shape's own word that is neither a question word nor another of the shape's words.
 */
static char *symbol_asked(const char *question, const ask_reading *reading) {
    size_t index;
    int after = 0;
    for (index = 0; index < reading->words.count; index++) {
        const char *word = reading->words.items[index];
        if (in_group(word, reading->shape->first)) {
            after = 1;
        } else if (after && !is_question_word(word)) {
            size_t length = strlen(word);
            const char *at;
            for (at = question; *at != '\0'; at++) {
                if (starts_ignoring_case(at, word, length)) {
                    return memory_copy_bytes(at, length);
                }
            }
            return memory_copy_string(word);
        }
    }
    return NULL;
}

/**
 * Every file in scope posting the symbol as a name or as an underscore-separated part of one (`runtime_processes_run`
 * for `processes`), once per file with the line it first appears on and the names it posts.
 */
static int answer_references(read_context *context, const char *question, const ask_reading *reading) {
    char *symbol = symbol_asked(question, reading);
    sqlite3_stmt *query;
    answer_item *item;
    char *note;
    long long file_count = 0;
    if (symbol == NULL) {
        return 0;
    }
    query = read_prepare(context, "SELECT f.repo, f.file, min(f.line), group_concat(DISTINCT f.identifier) FROM "
                                  "fact_references f JOIN scope_file s ON s.repo = f.repo AND s.file = f.file AND s.blob = "
                                  "f.blob WHERE f.identifier = ?1 OR f.identifier GLOB ?1 || '_*' OR f.identifier GLOB '*_' "
                                  "|| ?1 OR f.identifier GLOB '*_' || ?1 || '_*' GROUP BY f.repo, f.file ORDER BY f.repo, "
                                  "f.file");
    sqlite3_bind_text(query, 1, symbol, -1, SQLITE_TRANSIENT);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        file_count++;
    }
    item = answer_add_item(&context->answer, "shape", 0);
    note = sqlite3_mprintf("%lld %s name %s or a name holding it as a part; not extracted: %s", file_count,
                           file_count == 1 ? "file" : "files", symbol, TARN_REFERENCES_NOT_EXTRACTED);
    answer_add_text(item, "name", reading->shape->name, ANSWER_SHOW_VALUE);
    answer_add_text(item, "note", note, ANSWER_SHOW_VALUE);
    sqlite3_free(note);
    sqlite3_reset(query);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        char *where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(query, 0),
                                      (const char *)sqlite3_column_text(query, 1), sqlite3_column_int64(query, 2));
        item = answer_add_item(&context->answer, "file", 1);
        answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
        answer_add_text(item, "names", (const char *)sqlite3_column_text(query, 3), ANSWER_SHOW_VALUE);
        sqlite3_free(where);
    }
    sqlite3_finalize(query);
    free(symbol);
    return file_count > 0;
}

/** Runs the shape the words were read as; returns 1 when it answered with facts. */
static int answer_shape(read_context *context, const ask_reading *reading) {
    char *columns;
    if (reading->what_is) {
        return answer_what_is(context, reading);
    }
    if (reading->shape == NULL) {
        return 0;
    }
    if (reading->shape->fact_kind == NULL) {
        return answer_tasks(context, reading);
    }
    columns = tarn_pattern_columns(reading->shape->fact_kind);
    if (columns == NULL) {
        answer_item *item = answer_add_item(&context->answer, "shape", 0);
        char *note = sqlite3_mprintf("the fact kind %s is not built yet", reading->shape->fact_kind);
        answer_add_text(item, "name", reading->shape->name, ANSWER_SHOW_VALUE);
        answer_add_text(item, "note", note, ANSWER_SHOW_VALUE);
        sqlite3_free(note);
        return 0;
    }
    if (strcmp(reading->shape->fact_kind, "references") == 0) {
        free(columns);
        return answer_references(context, reading->question, reading);
    }
    {
        int answered = answer_fact_shape(context, reading->shape, columns, reading);
        free(columns);
        return answered;
    }
}

typedef struct {
    char *repo;
    char *file;
} doc_key;

/** Where an FAQ target points: a path in the FAQ's own repo, or a GitHub URL of a repo the index holds. */
static int resolve_target(read_context *context, const char *faq_repo, const char *target, doc_key *key) {
    static const char github[] = "https://github.com/";
    const char *account = target + sizeof github - 1;
    const char *name;
    const char *after;
    const char *path;
    sqlite3_stmt *query;
    char *account_and_name;
    key->repo = NULL;
    key->file = NULL;
    if (strncmp(target, github, sizeof github - 1) != 0) {
        key->repo = memory_copy_string(faq_repo);
        key->file = memory_copy_string(target);
        return 1;
    }
    name = strchr(account, '/');
    after = name != NULL ? strchr(name + 1, '/') : NULL;
    if (after == NULL || (strncmp(after, "/blob/", 6) != 0 && strncmp(after, "/tree/", 6) != 0)) {
        return 0;
    }
    path = strchr(after + 6, '/');
    account_and_name = memory_copy_bytes(account, (size_t)(after - account));
    query = read_prepare(context, "SELECT key FROM repo WHERE account IS NOT NULL ORDER BY key");
    while (key->repo == NULL && query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *repo = (const char *)sqlite3_column_text(query, 0);
        string_list aliases;
        read_repo_aliases(context, repo, &aliases);
        if (string_list_contains(&aliases, account_and_name)) {
            key->repo = memory_copy_string(repo);
            key->file = memory_copy_string(path != NULL ? path + 1 : "");
        }
        string_list_free(&aliases);
    }
    sqlite3_finalize(query);
    free(account_and_name);
    return key->repo != NULL;
}

/** The first section of the doc a target names, or of its folder's README. */
static int add_target_section(read_context *context, const doc_key *key, size_t *rank, string_list *listed) {
    sqlite3_stmt *query = read_prepare(context, "SELECT s.file, s.line, s.title, s.tarn_kind FROM section s"
                                                READ_SCOPED_SECTION "WHERE s.repo = ?1 AND (s.file = ?2 OR s.file = "
                                                "?2 || '/README.md') ORDER BY s.file = ?2 DESC, s.line LIMIT 1");
    int added = 0;
    sqlite3_bind_text(query, 1, key->repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, key->file, -1, SQLITE_STATIC);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *file = (const char *)sqlite3_column_text(query, 0);
        char *doc = sqlite3_mprintf("%s/%s", key->repo, file);
        if (!string_list_contains(listed, doc)) {
            answer_item *item = answer_add_item(&context->answer, "section", 1);
            char *name = sqlite3_mprintf("%s:%lld", doc, sqlite3_column_int64(query, 1));
            answer_add_number(item, "rank", (long long)++*rank, ANSWER_SHOW_VALUE);
            answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
            answer_add_text(item, "title", (const char *)sqlite3_column_text(query, 2), ANSWER_SHOW_VALUE);
            answer_add_text(item, "via", "faq", ANSWER_SHOW_NAMED);
            answer_add_text(item, "repo", key->repo, ANSWER_SHOW_HIDDEN);
            answer_add_text(item, "file", file, ANSWER_SHOW_HIDDEN);
            string_list_push(listed, doc);
            sqlite3_free(name);
            added = 1;
        }
        sqlite3_free(doc);
    }
    sqlite3_finalize(query);
    return added;
}

static void follow_faq_targets(read_context *context, sqlite3_stmt *entry, size_t *rank, string_list *listed) {
    const char *repo = (const char *)sqlite3_column_text(entry, 0);
    const char *targets = (const char *)sqlite3_column_text(entry, 4);
    const char *at = targets != NULL ? targets : "";
    while (*at != '\0') {
        size_t length = strcspn(at, "\n");
        char *target = memory_copy_bytes(at, length);
        doc_key key;
        if (resolve_target(context, repo, target, &key)) {
            add_target_section(context, &key, rank, listed);
        }
        free(key.repo);
        free(key.file);
        free(target);
        at += length;
        while (*at == '\n') {
            at++;
        }
    }
}

/** FAQ entries are never answers: each that matches is shown with the sections its links lead to. */
static int answer_faq(read_context *context, const ask_reading *reading, size_t *rank, string_list *listed) {
    sqlite3_stmt *query = read_prepare(context, "SELECT q.repo, q.file, q.line, q.question, q.targets FROM faq q JOIN "
                                                "scope_file r ON r.repo = q.repo AND r.file = q.file AND r.blob = "
                                                "q.blob ORDER BY q.repo, q.file, q.line");
    int found = 0;
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        answer_item *item;
        char *where;
        if (!tarn_rank_faq_matches(&reading->words, (const char *)sqlite3_column_text(query, 3))) {
            continue;
        }
        item = answer_add_item(&context->answer, "faq", 0);
        where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(query, 0),
                                (const char *)sqlite3_column_text(query, 1), sqlite3_column_int64(query, 2));
        answer_add_text(item, "question", (const char *)sqlite3_column_text(query, 3), ANSWER_SHOW_VALUE);
        answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
        sqlite3_free(where);
        follow_faq_targets(context, query, rank, listed);
        found = 1;
    }
    sqlite3_finalize(query);
    return found;
}

static answer_item *listed_item(tarn_answer *answer, const ranked_doc *doc) {
    size_t index;
    for (index = 0; index < answer->count; index++) {
        const char *repo = answer_field_value(&answer->items[index], "repo");
        const char *file = answer_field_value(&answer->items[index], "file");
        if (strcmp(answer->items[index].kind, "section") == 0 && repo != NULL && file != NULL &&
            strcmp(repo, doc->repo) == 0 && strcmp(file, doc->file) == 0) {
            return &answer->items[index];
        }
    }
    return NULL;
}

/**
 * Lists the ranked docs after those an FAQ entry led to. Each doc carries `section_rank`, its place in the ranking
 * alone, so how well the sections rank can be read apart from what the FAQ adds.
 */
static void add_ranked(read_context *context, const ranked_docs *docs, size_t *rank, string_list *listed) {
    size_t index;
    for (index = 0; index < docs->count; index++) {
        const ranked_doc *doc = &docs->items[index];
        char *key = sqlite3_mprintf("%s/%s", doc->repo, doc->file);
        char *name;
        char score[32];
        answer_item *item;
        if (string_list_contains(listed, key)) {
            item = listed_item(&context->answer, doc);
            if (item != NULL) {
                answer_add_number(item, "section_rank", (long long)index + 1, ANSWER_SHOW_HIDDEN);
            }
            sqlite3_free(key);
            continue;
        }
        string_list_push(listed, key);
        name = sqlite3_mprintf("%s:%lld", key, doc->line);
        item = answer_add_item(&context->answer, "section", 0);
        answer_add_number(item, "rank", (long long)++*rank, ANSWER_SHOW_VALUE);
        answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
        answer_add_text(item, "title", doc->title, ANSWER_SHOW_VALUE);
        answer_add_text(item, "tarn_kind", doc->kind, ANSWER_SHOW_VALUE);
        if (read_repo_dirty(context, doc->repo)) {
            answer_add_text(item, "dirty", "dirty", ANSWER_SHOW_VALUE);
        }
        answer_add_text(item, "repo", doc->repo, ANSWER_SHOW_HIDDEN);
        answer_add_text(item, "file", doc->file, ANSWER_SHOW_HIDDEN);
        snprintf(score, sizeof score, "%.4f", doc->score);
        answer_add_text(item, "score", score, ANSWER_SHOW_HIDDEN);
        answer_add_text(item, "excerpt", doc->excerpt, ANSWER_SHOW_HIDDEN);
        answer_add_number(item, "section_rank", (long long)index + 1, ANSWER_SHOW_HIDDEN);
        sqlite3_free(name);
        sqlite3_free(key);
    }
}

static void record_gap(read_context *context, const char *question) {
    sqlite3_stmt *insert = read_prepare(context, "INSERT INTO gap(asked_at, question, scope) VALUES (?, ?, ?)");
    answer_item *item = answer_add_item(&context->answer, "gap", 0);
    sqlite3_bind_int64(insert, 1, (long long)time(NULL));
    sqlite3_bind_text(insert, 2, question, -1, SQLITE_STATIC);
    sqlite3_bind_text(insert, 3, answer_field_value(&context->answer.scope, "description"), -1, SQLITE_STATIC);
    if (insert != NULL) {
        sqlite3_step(insert);
    }
    sqlite3_finalize(insert);
    answer_add_text(item, "note", "no fact and no section answers this; it is in the gap log (tarn gaps)",
                    ANSWER_SHOW_VALUE);
}

static int ask(read_context *context, const char *question) {
    ask_reading reading;
    ranked_docs docs;
    rank_options options;
    string_list listed;
    size_t rank = 0;
    int answered;
    read_question(context, question, &reading);
    add_reading_item(context, &reading);
    answered = answer_shape(context, &reading);
    string_list_init(&listed);
    answered |= answer_faq(context, &reading, &rank, &listed);
    options.entity_orgs = &reading.orgs;
    options.records = context->options.records;
    options.limit = context->options.limit > 0 ? context->options.limit : DEFAULT_LIMIT;
    if (tarn_rank_docs(context, &reading.terms, &options, &docs) != 0) {
        fprintf(stderr, "tarn: the index refused the search: %s\n",
                sqlite3_errmsg(tarn_store_database(context->store)));
        string_list_free(&listed);
        free_reading(&reading);
        return EXIT_REFUSED;
    }
    add_ranked(context, &docs, &rank, &listed);
    if (!answered && rank == 0) {
        record_gap(context, question);
    }
    tarn_ranked_docs_free(&docs);
    string_list_free(&listed);
    free_reading(&reading);
    return 0;
}

static char *joined_words(const read_options *options) {
    size_t total = 1;
    int index;
    char *question;
    for (index = 0; index < options->word_count; index++) {
        total += strlen(options->words[index]) + 1;
    }
    question = memory_allocate(total);
    question[0] = '\0';
    for (index = 0; index < options->word_count; index++) {
        if (index > 0) {
            strcat(question, " ");
        }
        strcat(question, options->words[index]);
    }
    return question;
}

int command_ask_run(int argument_count, char **arguments) {
    read_options options;
    read_context context;
    char *question;
    int result;
    if (!read_parse_options(argument_count, arguments, usage, 1, &options)) {
        return EXIT_BAD_USAGE;
    }
    if (options.word_count == 0) {
        fputs(usage, stderr);
        free((void *)options.words);
        return EXIT_BAD_USAGE;
    }
    question = joined_words(&options);
    result = read_open(&context, "ask", &options);
    if (result == 0) {
        answer_add_text(&context.answer.scope, "question", question, ANSWER_SHOW_HIDDEN);
        result = ask(&context, question);
    }
    free(question);
    if (result != 0) {
        read_close(&context);
        return result;
    }
    read_finish(&context, stdout);
    return 0;
}
