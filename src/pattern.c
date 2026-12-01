#include "pattern.h"

#include "memory.h"
#include "schema.h"
#include "sqlite3.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHAIN_DEPTH 32

/**
 * A relation the written layer and the layout hold, queried like a fact kind: `edges` selects subject, object, repo,
 * file and line, then `columns` in order, for the repos in scope; `prelude` is a further CTE it reads, or NULL.
 */
typedef struct {
    const char *name;
    const char *columns;
    const char *prelude;
    const char *edges;
} pattern_relation;

static const pattern_relation relations[] = {
    {"contains", "kind", NULL,
     "SELECT parent, key, NULL, NULL, NULL, kind FROM org WHERE parent IS NOT NULL UNION ALL SELECT r.parent, r.key, "
     "r.key, NULL, NULL, 'repo' FROM repo r JOIN scope_read s ON s.repo = r.key WHERE r.parent IS NOT NULL"},
    {"remote", "host account url", NULL,
     "SELECT r.key, r.host || '/' || r.account, r.key, NULL, NULL, r.host, r.account, r.remote_url FROM repo r JOIN "
     "scope_read s ON s.repo = r.key WHERE r.account IS NOT NULL"},
    {"links-to", "", NULL,
     "SELECT l.repo || '/' || l.file, CASE WHEN l.target LIKE '%://%' THEN l.target ELSE l.repo || '/' || l.target "
     "END, l.repo, l.file, l.line FROM link l JOIN scope_file s ON s.repo = l.repo AND s.file = l.file AND s.blob = "
     "l.blob WHERE l.relation = 'links-to'"},
    {"explains", "", NULL,
     "SELECT l.repo || '/' || l.file, CASE WHEN l.target = '.' THEN l.repo ELSE l.repo || '/' || l.target END, "
     "l.repo, l.file, l.line FROM link l JOIN scope_file s ON s.repo = l.repo AND s.file = l.file AND s.blob = l.blob "
     "WHERE l.relation = 'explains'"},
    {"answers", "question", NULL,
     "SELECT l.repo || '/' || l.file, CASE WHEN l.target LIKE '%://%' THEN l.target ELSE l.repo || '/' || l.target "
     "END, l.repo, l.file, l.line, (SELECT question FROM faq q WHERE q.repo = l.repo AND q.file = l.file AND q.blob = "
     "l.blob AND q.line < l.line ORDER BY q.line DESC LIMIT 1) FROM link l JOIN scope_file s ON s.repo = l.repo AND "
     "s.file = l.file AND s.blob = l.blob WHERE l.relation = 'answers'"},
    {"names", "state title",
     "task_name(identifier, state, title, repo, file, line, name, rest) AS (SELECT t.identifier, t.state, t.title, "
     "t.repo, t.file, t.line, NULL, t.names || ' ' FROM task t JOIN scope_file s ON s.repo = t.repo AND s.file = "
     "t.file AND s.blob = t.blob UNION ALL SELECT identifier, state, title, repo, file, line, substr(rest, 1, "
     "instr(rest, ' ') - 1), substr(rest, instr(rest, ' ') + 1) FROM task_name WHERE rest <> '')",
     "SELECT identifier, name, repo, file, line, state, title FROM task_name WHERE name <> ''"},
    {"holds-task-state", "title", NULL,
     "SELECT t.identifier, t.state, t.repo, t.file, t.line, t.title FROM task t JOIN scope_file s ON s.repo = t.repo "
     "AND s.file = t.file AND s.blob = t.blob"},
};

static const size_t relation_count = sizeof relations / sizeof relations[0];
static const char fact_common_columns[] = "branch commit_id extractor";

static const pattern_relation *find_relation(const char *kind) {
    size_t index;
    for (index = 0; index < relation_count; index++) {
        if (strcmp(relations[index].name, kind) == 0) {
            return &relations[index];
        }
    }
    return NULL;
}

static const tarn_fact_kind *find_fact_kind(const char *kind) {
    size_t index;
    for (index = 0; index < tarn_fact_kind_count; index++) {
        if (strcmp(tarn_fact_kinds[index].kind, kind) == 0) {
            return &tarn_fact_kinds[index];
        }
    }
    return NULL;
}

char *tarn_pattern_columns(const char *kind) {
    const pattern_relation *relation = find_relation(kind);
    const tarn_fact_kind *fact = relation == NULL ? find_fact_kind(kind) : NULL;
    char *columns;
    if (relation != NULL) {
        return memory_copy_string(relation->columns);
    }
    if (fact == NULL) {
        return NULL;
    }
    columns = memory_allocate(strlen(fact->columns) + sizeof fact_common_columns + 1);
    sprintf(columns, "%s%s%s", fact->columns, fact->columns[0] != '\0' ? " " : "", fact_common_columns);
    return columns;
}

char *tarn_pattern_kinds(void) {
    size_t total = 1;
    size_t index;
    char *kinds;
    for (index = 0; index < relation_count; index++) {
        total += strlen(relations[index].name) + 2;
    }
    for (index = 0; index < tarn_fact_kind_count; index++) {
        total += strlen(tarn_fact_kinds[index].kind) + 2;
    }
    kinds = memory_allocate(total);
    kinds[0] = '\0';
    for (index = 0; index < relation_count + tarn_fact_kind_count; index++) {
        if (index > 0) {
            strcat(kinds, ", ");
        }
        strcat(kinds, index < relation_count ? relations[index].name : tarn_fact_kinds[index - relation_count].kind);
    }
    return kinds;
}

/** Whether word is one of the space-separated names in list. */
static int listed(const char *list, const char *word) {
    size_t length = strlen(word);
    const char *at = list;
    while ((at = strstr(at, word)) != NULL) {
        if ((at == list || at[-1] == ' ') && (at[length] == '\0' || at[length] == ' ')) {
            return 1;
        }
        at += length;
    }
    return 0;
}

typedef struct {
    const char *start;
    size_t length;
    size_t column;
} pattern_word;

static size_t split_words(const char *text, pattern_word **words) {
    size_t count = 0;
    size_t index = 0;
    *words = NULL;
    while (text[index] != '\0') {
        size_t start;
        while (text[index] == ' ' || text[index] == '\t') {
            index++;
        }
        if (text[index] == '\0') {
            break;
        }
        start = index;
        while (text[index] != '\0' && text[index] != ' ' && text[index] != '\t') {
            index++;
        }
        *words = memory_resize(*words, (count + 1) * sizeof **words);
        (*words)[count].start = text + start;
        (*words)[count].length = index - start;
        (*words)[count].column = start + 1;
        count++;
    }
    return count;
}

static int fail(pattern_error *error, size_t column, const char *message, const char *detail) {
    error->column = column;
    snprintf(error->message, sizeof error->message, "%s%s", message, detail != NULL ? detail : "");
    return -1;
}

static int parse_filter(const pattern_word *word, const char *columns, pattern_filter *filter, pattern_error *error) {
    const char *equals = memchr(word->start, '=', word->length);
    if (equals == NULL || equals == word->start || equals == word->start + word->length - 1) {
        return fail(error, word->column, "a filter reads <column>=<value>", NULL);
    }
    filter->name = memory_copy_bytes(word->start, (size_t)(equals - word->start));
    filter->value = memory_copy_bytes(equals + 1, word->length - (size_t)(equals - word->start) - 1);
    if (!listed(columns, filter->name)) {
        int result =
            fail(error, word->column, "no such column; this kind has: ", columns[0] != '\0' ? columns : "none");
        free(filter->name);
        free(filter->value);
        return result;
    }
    return 0;
}

static int parse_kind(const pattern_word *word, tarn_pattern *pattern, pattern_error *error) {
    char *kinds;
    int result;
    pattern->chain = word->length > 1 && word->start[word->length - 1] == '*';
    pattern->kind = memory_copy_bytes(word->start, word->length - (size_t)pattern->chain);
    if (find_relation(pattern->kind) != NULL || find_fact_kind(pattern->kind) != NULL) {
        return 0;
    }
    kinds = tarn_pattern_kinds();
    result = fail(error, word->column, "no such kind; the kinds are: ", kinds);
    free(kinds);
    return result;
}

static int parse_words(const char *text, const pattern_word *words, size_t count, tarn_pattern *pattern,
                       pattern_error *error) {
    char *columns;
    size_t index;
    int result = 0;
    if (count < 3) {
        return fail(error, count == 0 ? 1 : words[count - 1].column + words[count - 1].length + 1,
                    count == 0 ? "a pattern reads <subject> <kind>[*] <object> [<column>=<value> ...]"
                               : count == 1 ? "a kind is missing" : "an object is missing",
                    NULL);
    }
    (void)text;
    pattern->subject = memory_copy_bytes(words[0].start, words[0].length);
    pattern->object = memory_copy_bytes(words[2].start, words[2].length);
    if (parse_kind(&words[1], pattern, error) != 0) {
        return -1;
    }
    columns = tarn_pattern_columns(pattern->kind);
    pattern->filters = memory_allocate((count - 3) * sizeof *pattern->filters + 1);
    for (index = 3; index < count && result == 0; index++) {
        result = parse_filter(&words[index], columns, &pattern->filters[pattern->filter_count], error);
        if (result == 0) {
            pattern->filter_count++;
        }
    }
    free(columns);
    return result;
}

int tarn_pattern_parse(const char *text, tarn_pattern *pattern, pattern_error *error) {
    pattern_word *words;
    size_t count = split_words(text, &words);
    int result;
    memset(pattern, 0, sizeof *pattern);
    memset(error, 0, sizeof *error);
    result = parse_words(text, words, count, pattern, error);
    free(words);
    if (result != 0) {
        tarn_pattern_free(pattern);
    }
    return result;
}

void tarn_pattern_free(tarn_pattern *pattern) {
    size_t index;
    for (index = 0; index < pattern->filter_count; index++) {
        free(pattern->filters[index].name);
        free(pattern->filters[index].value);
    }
    free(pattern->filters);
    free(pattern->subject);
    free(pattern->kind);
    free(pattern->object);
    memset(pattern, 0, sizeof *pattern);
}

typedef struct {
    char *text;
    size_t length;
} sql_text;

static void append(sql_text *sql, const char *text) {
    size_t added = strlen(text);
    sql->text = memory_resize(sql->text, sql->length + added + 1);
    memcpy(sql->text + sql->length, text, added + 1);
    sql->length += added;
}

/** The edge list's column names: subject, object, repo, file, line, then the kind's own as c1, c2 and on. */
static size_t column_count(const char *columns) {
    size_t count = 0;
    const char *at = columns;
    while (*at != '\0') {
        while (*at == ' ') {
            at++;
        }
        if (*at != '\0') {
            count++;
        }
        while (*at != '\0' && *at != ' ') {
            at++;
        }
    }
    return count;
}

static void append_edge_names(sql_text *sql, size_t count) {
    size_t index;
    char name[32];
    append(sql, "edge(subject, object, repo, file, line");
    for (index = 0; index < count; index++) {
        snprintf(name, sizeof name, ", c%zu", index + 1);
        append(sql, name);
    }
    append(sql, ")");
}

static void append_fact_edges(sql_text *sql, const tarn_fact_kind *fact) {
    char *first = memory_copy_bytes(fact->columns, strcspn(fact->columns, " "));
    const char *at = fact->columns;
    char *select = sqlite3_mprintf("SELECT f.repo, f.\"%w\", f.repo, f.file, f.line", first);
    append(sql, select);
    sqlite3_free(select);
    while (*at != '\0') {
        size_t length = strcspn(at, " ");
        char *column = memory_copy_bytes(at, length);
        char *part = sqlite3_mprintf(", f.\"%w\"", column);
        append(sql, part);
        sqlite3_free(part);
        free(column);
        at += length;
        while (*at == ' ') {
            at++;
        }
    }
    select = sqlite3_mprintf(", b.branch, b.commit_id, f.extractor FROM \"fact_%w\" f JOIN scope_file c ON c.repo = "
                             "f.repo AND c.file = f.file AND c.blob = f.blob JOIN scope_read s ON s.repo = f.repo JOIN "
                             "branch_read b ON b.repo = f.repo AND b.role = s.role",
                             fact->name);
    append(sql, select);
    sqlite3_free(select);
    free(first);
}

/**
 * A subject or object condition on column; `?` adds none. With resolution, the column holding a fact's resolution, a
 * computed fact's expression text matches too, ignoring case: the text as a part of it, or the glob over it, so
 * `pins *core*` finds `${WEIVEL_CORE_SOURCE_DIR}`.
 */
static void append_match(sql_text *sql, const char *column, const char *resolution, const char *value,
                         string_list *parameters) {
    char *condition;
    char *computed = NULL;
    if (strcmp(value, "?") == 0) {
        return;
    }
    if (strchr(value, '*') != NULL) {
        if (resolution != NULL) {
            computed = sqlite3_mprintf(" OR (%s = 'computed' AND lower(%s) GLOB lower(?))", resolution, column);
        }
        condition = sqlite3_mprintf(" AND (%s GLOB ?%s)", column, computed != NULL ? computed : "");
        string_list_push(parameters, value);
    } else {
        if (resolution != NULL) {
            computed = sqlite3_mprintf(" OR (%s = 'computed' AND instr(lower(%s), lower(?)) > 0)", resolution, column);
        }
        condition = sqlite3_mprintf(" AND (%s = ? OR substr(%s, -length(?) - 1) = '/' || ?%s)", column, column,
                                    computed != NULL ? computed : "");
        string_list_push(parameters, value);
        string_list_push(parameters, value);
        string_list_push(parameters, value);
    }
    if (computed != NULL) {
        string_list_push(parameters, value);
    }
    append(sql, condition);
    sqlite3_free(condition);
    sqlite3_free(computed);
}

static size_t column_position(const char *columns, const char *name) {
    size_t position = 1;
    const char *at = columns;
    while (*at != '\0') {
        size_t length = strcspn(at, " ");
        if (length == strlen(name) && strncmp(at, name, length) == 0) {
            return position;
        }
        position++;
        at += length;
        while (*at == ' ') {
            at++;
        }
    }
    return 0;
}

static void append_filters(sql_text *sql, const tarn_pattern *pattern, const char *columns, string_list *parameters) {
    size_t index;
    char condition[48];
    for (index = 0; index < pattern->filter_count; index++) {
        snprintf(condition, sizeof condition, " AND c%zu = ?", column_position(columns, pattern->filters[index].name));
        append(sql, condition);
        string_list_push(parameters, pattern->filters[index].value);
    }
}

static void append_column_list(sql_text *sql, const char *prefix, size_t count) {
    size_t index;
    char name[48];
    for (index = 0; index < count; index++) {
        snprintf(name, sizeof name, ", %sc%zu", prefix, index + 1);
        append(sql, name);
    }
}

static void append_chain(sql_text *sql, const tarn_pattern *pattern, size_t count, const char *resolution,
                         string_list *parameters) {
    char *depth;
    append(sql, ", chain(start, subject, object, repo, file, line, depth");
    append_column_list(sql, "", count);
    append(sql, ") AS (SELECT subject, subject, object, repo, file, line, 1");
    append_column_list(sql, "", count);
    append(sql, " FROM matched WHERE 1");
    append_match(sql, "subject", NULL, pattern->subject, parameters);
    append(sql, " UNION SELECT chain.start, matched.subject, matched.object, matched.repo, matched.file, "
                "matched.line, chain.depth + 1");
    append_column_list(sql, "matched.", count);
    depth = sqlite3_mprintf(" FROM chain JOIN matched ON matched.subject = chain.object WHERE chain.depth < %d)",
                            CHAIN_DEPTH);
    append(sql, depth);
    sqlite3_free(depth);
    append(sql, " SELECT start, object, repo, file, line, min(depth)");
    append_column_list(sql, "", count);
    append(sql, " FROM chain WHERE 1");
    append_match(sql, "object", resolution, pattern->object, parameters);
    append(sql, " GROUP BY start, object ORDER BY start, min(depth), object");
}

char *tarn_pattern_sql(const tarn_pattern *pattern, string_list *parameters) {
    const pattern_relation *relation = find_relation(pattern->kind);
    char *columns = tarn_pattern_columns(pattern->kind);
    size_t count = column_count(columns);
    size_t resolution_position = relation == NULL ? column_position(columns, "resolution") : 0;
    char resolution[32];
    sql_text sql = {NULL, 0};
    snprintf(resolution, sizeof resolution, "c%zu", resolution_position);
    append(&sql, "WITH RECURSIVE ");
    if (relation != NULL && relation->prelude != NULL) {
        append(&sql, relation->prelude);
        append(&sql, ", ");
    }
    append_edge_names(&sql, count);
    append(&sql, " AS (");
    if (relation != NULL) {
        append(&sql, relation->edges);
    } else {
        append_fact_edges(&sql, find_fact_kind(pattern->kind));
    }
    append(&sql, "), matched AS (SELECT * FROM edge WHERE 1");
    append_filters(&sql, pattern, columns, parameters);
    append(&sql, ")");
    if (pattern->chain) {
        append_chain(&sql, pattern, count, resolution_position > 0 ? resolution : NULL, parameters);
    } else {
        append(&sql, " SELECT subject, object, repo, file, line, 1");
        append_column_list(&sql, "", count);
        append(&sql, " FROM matched WHERE 1");
        append_match(&sql, "subject", NULL, pattern->subject, parameters);
        append_match(&sql, "object", resolution_position > 0 ? resolution : NULL, pattern->object, parameters);
        append(&sql, " ORDER BY subject, object, repo, file, line");
    }
    free(columns);
    return sql.text;
}
