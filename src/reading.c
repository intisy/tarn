#include "reading.h"

#include "command.h"
#include "directory.h"
#include "freshen.h"
#include "layout.h"
#include "memory.h"
#include "path.h"
#include "places.h"
#include "string_list.h"
#include "text.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/** Which repos a read covers before roles are chosen: every one, or those a SQL condition on `repo` selects. */
typedef struct {
    char *description;
    char *condition;
    char *value;
} scope_choice;

int read_parse_options(int argument_count, char **arguments, const char *usage, int accepts_ask_options,
                       read_options *options) {
    int index;
    memset(options, 0, sizeof *options);
    options->words = memory_allocate((size_t)argument_count * sizeof *options->words + 1);
    for (index = 1; index < argument_count; index++) {
        const char *argument = arguments[index];
        int has_value = command_has_value(index, argument_count);
        if (strcmp(argument, "--json") == 0) {
            options->json = 1;
        } else if (strcmp(argument, "--all") == 0) {
            options->all = 1;
        } else if (strcmp(argument, "--tests") == 0 && accepts_ask_options) {
            options->tests = 1;
        } else if (strcmp(argument, "--limit") == 0 && accepts_ask_options && has_value &&
                   atoi(arguments[index + 1]) > 0) {
            options->limit = (size_t)atoi(arguments[++index]);
        } else if (strcmp(argument, "--org") == 0 && has_value) {
            options->org = arguments[++index];
        } else if (strcmp(argument, "--repo") == 0 && has_value) {
            options->repo = arguments[++index];
        } else if (strcmp(argument, "--branch") == 0 && has_value &&
                   (strcmp(arguments[index + 1], "development") == 0 || strcmp(arguments[index + 1], "default") == 0)) {
            options->branch = strcmp(arguments[++index], "default") == 0 ? READ_BRANCH_DEFAULT : READ_BRANCH_DEVELOPMENT;
        } else if (command_is_option(argument)) {
            fprintf(stderr, "tarn: %s is not an option here\n%s", argument, usage);
            free((void *)options->words);
            options->words = NULL;
            return 0;
        } else {
            options->words[options->word_count++] = argument;
        }
    }
    if ((options->all != 0) + (options->org != NULL) + (options->repo != NULL) > 1) {
        fprintf(stderr, "tarn: --all, --org and --repo each set the scope; give one\n%s", usage);
        free((void *)options->words);
        options->words = NULL;
        return 0;
    }
    return 1;
}

static sqlite3_stmt *prepare(read_context *context, const char *sql) {
    sqlite3_stmt *statement = NULL;
    sqlite3_prepare_v2(tarn_store_database(context->store), sql, -1, &statement, NULL);
    return statement;
}

static char *column_copy(sqlite3_stmt *statement, int column) {
    const unsigned char *text = sqlite3_column_text(statement, column);
    return text != NULL ? memory_copy_string((const char *)text) : NULL;
}

void read_format_day(long long seconds, char day[11]) {
    time_t moment = (time_t)seconds;
    struct tm *parts = gmtime(&moment);
    if (parts == NULL || strftime(day, 11, "%Y-%m-%d", parts) == 0) {
        strcpy(day, "unknown");
    }
}

/** The single key of `table` named by name: the key itself, else the one key ending in `/<name>`. */
static char *find_key(read_context *context, const char *table, const char *name, string_list *candidates) {
    char *sql = sqlite3_mprintf("SELECT key FROM \"%w\" WHERE key = ?1 UNION SELECT key FROM \"%w\" WHERE "
                                "NOT EXISTS (SELECT 1 FROM \"%w\" WHERE key = ?1) AND substr(key, -length(?1) - 1) = "
                                "'/' || ?1 ORDER BY 1",
                                table, table, table);
    sqlite3_stmt *query = prepare(context, sql);
    sqlite3_free(sql);
    string_list_init(candidates);
    sqlite3_bind_text(query, 1, name, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        string_list_push(candidates, (const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
    return candidates->count == 1 ? memory_copy_string(candidates->items[0]) : NULL;
}

static char *find_key_or_say(read_context *context, const char *table, const char *what, const char *name) {
    string_list candidates;
    char *key = find_key(context, table, name, &candidates);
    size_t index;
    if (key == NULL && candidates.count == 0) {
        fprintf(stderr, "tarn: the index holds no %s named %s\n", what, name);
    } else if (key == NULL) {
        fprintf(stderr, "tarn: %s names %zu of them; give one of:\n", name, candidates.count);
        for (index = 0; index < candidates.count; index++) {
            fprintf(stderr, "  %s\n", candidates.items[index]);
        }
    }
    string_list_free(&candidates);
    return key;
}

static char *org_kind(read_context *context, const char *key) {
    sqlite3_stmt *query = prepare(context, "SELECT kind FROM org WHERE key = ?");
    char *kind = NULL;
    sqlite3_bind_text(query, 1, key, -1, SQLITE_STATIC);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        kind = column_copy(query, 0);
    }
    sqlite3_finalize(query);
    return kind;
}

static void choose_org(read_context *context, const char *key, scope_choice *choice) {
    char *kind = org_kind(context, key);
    int group = kind != NULL && strcmp(kind, "group") == 0;
    choice->value = memory_copy_string(key);
    if (group) {
        choice->description = sqlite3_mprintf("group %s", key);
        choice->condition = memory_copy_string("substr(key, 1, length(?1) + 1) = ?1 || '/'");
    } else {
        choice->description = sqlite3_mprintf("%s %s and its sub-orgs", kind != NULL ? kind : "org", key);
        choice->condition = memory_copy_string("org = ?1 OR substr(org, 1, length(?1) + 1) = ?1 || '/'");
    }
    free(kind);
}

/** The working directory relative to root with forward slashes, or NULL when it lies outside root. */
static char *working_relative_to(const char *root) {
    char *working = directory_working();
    char *absolute = working != NULL ? tarn_absolute_path(working, working) : NULL;
    size_t length = strlen(root);
    char *relative = NULL;
    free(working);
    if (absolute == NULL) {
        return NULL;
    }
#ifdef _WIN32
    if (strlen(absolute) >= length && _strnicmp(absolute, root, length) == 0 &&
        (absolute[length] == '\0' || absolute[length] == '/')) {
#else
    if (strncmp(absolute, root, length) == 0 && (absolute[length] == '\0' || absolute[length] == '/')) {
#endif
        relative = memory_copy_string(absolute[length] == '/' ? absolute + length + 1 : absolute + length);
    }
    free(absolute);
    return relative;
}

/** The org or sub-org holding a path relative to the root: a repo's owner, else the deepest org or sub-org folder. */
static char *owner_of_path(read_context *context, char *relative) {
    sqlite3_stmt *repo = prepare(context, "SELECT org FROM repo WHERE key = ?");
    sqlite3_stmt *org = prepare(context, "SELECT kind FROM org WHERE key = ? AND kind IN ('org', 'sub-org')");
    char *owner = NULL;
    while (owner == NULL && relative[0] != '\0') {
        char *slash;
        sqlite3_reset(repo);
        sqlite3_reset(org);
        sqlite3_bind_text(repo, 1, relative, -1, SQLITE_STATIC);
        sqlite3_bind_text(org, 1, relative, -1, SQLITE_STATIC);
        if (sqlite3_step(repo) == SQLITE_ROW) {
            owner = column_copy(repo, 0);
        } else if (sqlite3_step(org) == SQLITE_ROW) {
            owner = memory_copy_string(relative);
        }
        slash = strrchr(relative, '/');
        if (slash == NULL) {
            break;
        }
        *slash = '\0';
    }
    sqlite3_finalize(repo);
    sqlite3_finalize(org);
    return owner;
}

static int key_exists(read_context *context, const char *table, const char *key) {
    char *sql = sqlite3_mprintf("SELECT 1 FROM \"%w\" WHERE key = ?", table);
    sqlite3_stmt *query = prepare(context, sql);
    int exists;
    sqlite3_free(sql);
    sqlite3_bind_text(query, 1, key, -1, SQLITE_STATIC);
    exists = query != NULL && sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    return exists;
}

/** The longest leading part of name, cut at a slash, that is a repo key, as a new string, or NULL. */
static char *repo_prefix(read_context *context, const char *name) {
    char *prefix = memory_copy_string(name);
    for (;;) {
        char *slash;
        if (key_exists(context, "repo", prefix)) {
            return prefix;
        }
        slash = strrchr(prefix, '/');
        if (slash == NULL) {
            free(prefix);
            return NULL;
        }
        *slash = '\0';
    }
}

static char *unique_key(read_context *context, const char *table, const char *name) {
    string_list candidates;
    char *key = find_key(context, table, name, &candidates);
    string_list_free(&candidates);
    return key;
}

/** The scope of a name given to show or open: the repo whose key starts it, else the org it names, else every org. */
static int choose_target_scope(read_context *context, scope_choice *choice) {
    char *name = memory_copy_bytes(context->options.target_name, strcspn(context->options.target_name, "#:"));
    char *repo = repo_prefix(context, name);
    char *org = NULL;
    if (repo == NULL && !key_exists(context, "org", name)) {
        repo = unique_key(context, "repo", name);
    }
    if (repo == NULL) {
        org = unique_key(context, "org", name);
    }
    if (repo != NULL) {
        choice->description = sqlite3_mprintf("repo %s", repo);
        choice->condition = memory_copy_string("key = ?1");
        choice->value = repo;
    } else if (org != NULL) {
        choose_org(context, org, choice);
    } else {
        choice->description = sqlite3_mprintf("all orgs");
    }
    free(org);
    free(name);
    return 0;
}

static int choose_scope(read_context *context, scope_choice *choice) {
    char *key = NULL;
    memset(choice, 0, sizeof *choice);
    if (context->options.repo != NULL) {
        key = find_key_or_say(context, "repo", "repo", context->options.repo);
        if (key == NULL) {
            return EXIT_BAD_USAGE;
        }
        choice->description = sqlite3_mprintf("repo %s", key);
        choice->condition = memory_copy_string("key = ?1");
        choice->value = key;
        return 0;
    }
    if (context->options.org != NULL) {
        key = find_key_or_say(context, "org", "org", context->options.org);
        if (key == NULL) {
            return EXIT_BAD_USAGE;
        }
    } else if (!context->options.all && context->options.target_name != NULL) {
        return choose_target_scope(context, choice);
    } else if (!context->options.all) {
        char *relative = working_relative_to(context->root);
        key = relative != NULL ? owner_of_path(context, relative) : NULL;
        free(relative);
    }
    if (key == NULL) {
        choice->description = sqlite3_mprintf("all orgs");
        return 0;
    }
    choose_org(context, key, choice);
    free(key);
    return 0;
}

static void free_choice(scope_choice *choice) {
    sqlite3_free(choice->description);
    free(choice->condition);
    free(choice->value);
}

static void list_scope_repos(read_context *context, const scope_choice *choice, string_list *repos) {
    char *sql = sqlite3_mprintf("SELECT key FROM repo%s%s ORDER BY key", choice->condition != NULL ? " WHERE " : "",
                                choice->condition != NULL ? choice->condition : "");
    sqlite3_stmt *query = prepare(context, sql);
    sqlite3_free(sql);
    string_list_init(repos);
    if (choice->value != NULL) {
        sqlite3_bind_text(query, 1, choice->value, -1, SQLITE_STATIC);
    }
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        string_list_push(repos, (const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
}

static void freshen_scope(read_context *context, const string_list *repos) {
    char *mode = tarn_store_meta(context->store, "branches");
    tarn_index_options options;
    tarn_index_summary summary;
    tarn_scope scope;
    size_t index;
    options.fetch = 0;
    options.branches = mode != NULL && strcmp(mode, "local") == 0 ? TARN_BRANCHES_LOCAL : TARN_BRANCHES_REMOTE;
    options.work_folder = context->cache;
    string_list_init(&scope.repos);
    for (index = 0; index < repos->count; index++) {
        string_list_push(&scope.repos, repos->items[index]);
    }
    if (repos->count > 0) {
        tarn_freshen(context->store, &scope, &options, &summary);
    }
    string_list_free(&scope.repos);
    free(mode);
}

static int fill_scope_table(read_context *context, const string_list *repos) {
    sqlite3_stmt *insert;
    size_t index;
    if (tarn_store_execute(context->store, "DROP TABLE IF EXISTS temp.scope_read") != 0 ||
        tarn_store_execute(context->store, "CREATE TEMP TABLE scope_read(repo TEXT PRIMARY KEY, role TEXT, "
                                           "org_tree INTEGER DEFAULT 0, dirty INTEGER DEFAULT 0)") != 0) {
        return -1;
    }
    insert = prepare(context, "INSERT INTO scope_read(repo, role, dirty) SELECT key, (SELECT role FROM branch_read "
                              "WHERE repo = ?1 AND (role = 'default' OR ?2) ORDER BY role = 'development' DESC LIMIT "
                              "1), dirty FROM repo WHERE key = ?1");
    for (index = 0; insert != NULL && index < repos->count; index++) {
        sqlite3_reset(insert);
        sqlite3_bind_text(insert, 1, repos->items[index], -1, SQLITE_STATIC);
        sqlite3_bind_int(insert, 2, context->options.branch == READ_BRANCH_DEVELOPMENT);
        sqlite3_step(insert);
    }
    sqlite3_finalize(insert);
    return tarn_store_execute(context->store,
                              "UPDATE scope_read SET org_tree = EXISTS (SELECT 1 FROM file WHERE file.repo = "
                              "scope_read.repo AND file.role = scope_read.role AND path = 'VERSION' AND first_line "
                              "GLOB 'tarn [0-9]*' AND first_line NOT GLOB 'tarn *[^0-9]*'); DROP TABLE IF EXISTS "
                              "temp.scope_file; CREATE TEMP TABLE scope_file AS SELECT f.repo, f.path AS file, f.blob, "
                              "s.org_tree, s.dirty FROM file f JOIN scope_read s ON s.repo = f.repo AND s.role = "
                              "f.role; CREATE INDEX temp.scope_file_by_content ON scope_file(repo, file, blob)");
}

static long long scope_number(read_context *context, const char *sql) {
    sqlite3_stmt *query = prepare(context, sql);
    long long number = 0;
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        number = sqlite3_column_int64(query, 0);
    }
    sqlite3_finalize(query);
    return number;
}

/** A count as a number for JSON and, under its own name, as words for the text form. */
static void add_counted(answer_item *scope, const char *number_name, const char *text_name, long long count,
                        const char *words) {
    char *text = sqlite3_mprintf("%lld %s", count, words);
    answer_add_number(scope, number_name, count, ANSWER_SHOW_HIDDEN);
    answer_add_text(scope, text_name, text, ANSWER_SHOW_VALUE);
    sqlite3_free(text);
}

static void add_fetch_times(read_context *context, answer_item *scope) {
    static const char from_sql[] = "SELECT min(fetched_at) FROM branch_read b JOIN scope_read s ON s.repo = b.repo AND "
                                   "s.role = b.role WHERE source = 'remote' AND fetched_at > 0";
    static const char to_sql[] = "SELECT max(fetched_at) FROM branch_read b JOIN scope_read s ON s.repo = b.repo AND "
                                 "s.role = b.role WHERE source = 'remote' AND fetched_at > 0";
    long long from = scope_number(context, from_sql);
    long long to = scope_number(context, to_sql);
    long long unknown = scope_number(context, "SELECT count(*) FROM branch_read b JOIN scope_read s ON s.repo = b.repo "
                                              "AND s.role = b.role WHERE source = 'remote' AND fetched_at = 0");
    long long local = scope_number(context, "SELECT count(*) FROM branch_read b JOIN scope_read s ON s.repo = b.repo "
                                            "AND s.role = b.role WHERE source = 'local'");
    char from_day[11];
    char to_day[11];
    if (from > 0) {
        char *range;
        read_format_day(from, from_day);
        read_format_day(to, to_day);
        range = strcmp(from_day, to_day) == 0 ? sqlite3_mprintf("%s", from_day)
                                              : sqlite3_mprintf("%s to %s", from_day, to_day);
        answer_add_text(scope, "fetched", range, ANSWER_SHOW_NAMED);
        sqlite3_free(range);
    }
    if (unknown > 0) {
        add_counted(scope, "fetch_unknown_count", "fetch_unknown", unknown, "with no fetch time");
    }
    if (local > 0) {
        add_counted(scope, "local_ref_count", "local_refs", local, "at local refs");
    }
}

/** The day of the oldest host listing an answer may use, so its age is on the first line. */
static void add_listing_time(read_context *context, answer_item *scope) {
    long long listed = scope_number(context, "SELECT min(listed_at) FROM host_listing WHERE status = 'listed'");
    char day[11];
    if (listed > 0) {
        read_format_day(listed, day);
        char text[32];
        snprintf(text, sizeof text, "hosts listed %s", day);
        answer_add_shown(scope, "hosts_listed", day, text);
    }
}

static void fill_scope_fields(read_context *context, const char *description) {
    answer_item *scope = &context->answer.scope;
    char *mode = tarn_store_meta(context->store, "branches");
    long long dirty = scope_number(context, "SELECT count(*) FROM scope_read WHERE dirty");
    const char *branch = context->options.branch == READ_BRANCH_DEFAULT ? "default" : "development else default";
    answer_add_text(scope, "description", description, ANSWER_SHOW_VALUE);
    long long repos = scope_number(context, "SELECT count(*) FROM scope_read");
    add_counted(scope, "repo_count", "repos", repos, repos == 1 ? "repo" : "repos");
    answer_add_text(scope, "branch", branch, ANSWER_SHOW_NAMED);
    if (mode != NULL && strcmp(mode, "local") == 0) {
        answer_add_text(scope, "branches", "local branches", ANSWER_SHOW_VALUE);
    }
    add_fetch_times(context, scope);
    add_listing_time(context, scope);
    if (dirty > 0) {
        add_counted(scope, "dirty_count", "dirty", dirty, "dirty");
    }
    free(mode);
}

static int open_store(read_context *context) {
    tarn_environment environment = tarn_environment_of_process();
    tarn_place_paths places;
    char *store_path;
    if (tarn_places(&environment, &places) != 0) {
        fputs("tarn: the cache place cannot be found; set TARN_CACHE\n", stderr);
        return EXIT_REFUSED;
    }
    context->cache = memory_copy_string(places.cache);
    tarn_place_paths_free(&places);
    store_path = path_join(context->cache, TARN_STORE_FILE);
    if (tarn_store_open(store_path, &context->store) != 0) {
        fprintf(stderr, "tarn: the index %s cannot be opened\n", store_path);
        free(store_path);
        return EXIT_REFUSED;
    }
    free(store_path);
    context->root = tarn_store_meta(context->store, "root");
    if (context->root == NULL) {
        fputs("tarn: the index is empty; run tarn index --root <folder> first\n", stderr);
        return EXIT_REFUSED;
    }
    return 0;
}

int read_open(read_context *context, const char *command, const read_options *options) {
    scope_choice choice;
    string_list repos;
    int result;
    memset(context, 0, sizeof *context);
    context->options = *options;
    answer_init(&context->answer, command);
    result = open_store(context);
    if (result == 0) {
        result = choose_scope(context, &choice);
    }
    if (result != 0) {
        return result;
    }
    list_scope_repos(context, &choice, &repos);
    freshen_scope(context, &repos);
    if (fill_scope_table(context, &repos) != 0) {
        fputs("tarn: the index refused the scope\n", stderr);
        result = EXIT_REFUSED;
    } else {
        fill_scope_fields(context, choice.description);
    }
    string_list_free(&repos);
    free_choice(&choice);
    return result;
}

void read_close(read_context *context) {
    if (context->store != NULL) {
        tarn_store_close(context->store);
    }
    answer_free(&context->answer);
    free(context->cache);
    free(context->root);
    free((void *)context->options.words);
    memset(context, 0, sizeof *context);
}

void read_finish(read_context *context, FILE *out) {
    if (context->options.json) {
        answer_write_json(&context->answer, out);
    } else {
        answer_write_text(&context->answer, out);
    }
    read_close(context);
}

void read_add_purpose(answer_item *item, const char *name, const char *purpose) {
    if (purpose != NULL) {
        answer_add_text(item, name, purpose, ANSWER_SHOW_VALUE);
    } else {
        answer_add_shown_number(item, "purpose_missing", 1, "(no purpose sentence)");
    }
}

int read_repo_dirty(read_context *context, const char *repo) {
    sqlite3_stmt *query = prepare(context, "SELECT dirty FROM scope_read WHERE repo = ?");
    int dirty = 0;
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        dirty = sqlite3_column_int(query, 0);
    }
    sqlite3_finalize(query);
    return dirty;
}

char *read_find_key(read_context *context, const char *table, const char *name, string_list *candidates) {
    return find_key(context, table, name, candidates);
}

/** A remote URL's repo name: its last path segment without `.git`. */
static char *remote_repo_name(const char *url) {
    size_t length = strlen(url);
    size_t start;
    while (length > 0 && url[length - 1] == '/') {
        length--;
    }
    if (length > 4 && strncmp(url + length - 4, ".git", 4) == 0) {
        length -= 4;
    }
    start = length;
    while (start > 0 && url[start - 1] != '/' && url[start - 1] != ':') {
        start--;
    }
    return memory_copy_bytes(url + start, length - start);
}

void read_repo_aliases(read_context *context, const char *key, string_list *aliases) {
    sqlite3_stmt *query = prepare(context, "SELECT account, remote_url FROM repo WHERE key = ?");
    string_list_init(aliases);
    string_list_push(aliases, key);
    sqlite3_bind_text(query, 1, key, -1, SQLITE_STATIC);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW && sqlite3_column_text(query, 0) != NULL &&
        sqlite3_column_text(query, 1) != NULL) {
        char *name = remote_repo_name((const char *)sqlite3_column_text(query, 1));
        char *alias = sqlite3_mprintf("%s/%s", (const char *)sqlite3_column_text(query, 0), name);
        if (!string_list_contains(aliases, alias)) {
            string_list_push(aliases, alias);
        }
        sqlite3_free(alias);
        free(name);
    }
    sqlite3_finalize(query);
}

sqlite3_stmt *read_tasks_naming(read_context *context, const char *key, int open_only) {
    string_list aliases;
    sqlite3_stmt *query;
    read_repo_aliases(context, key, &aliases);
    query = prepare(context,
                    "SELECT t.identifier, t.state, t.title, t.repo, t.file, t.line FROM task t JOIN file f ON "
                    "f.repo = t.repo AND f.path = t.file AND f.blob = t.blob AND f.role = (SELECT role FROM "
                    "branch_read b WHERE b.repo = t.repo ORDER BY role = 'development' DESC LIMIT 1) WHERE "
                    "(t.repo = ?1 OR instr(' ' || t.names || ' ', ' ' || ?1 || ' ') > 0 OR instr(' ' || t.names || ' ', "
                    "' ' || ?2 || ' ') > 0) AND (NOT ?3 OR t.state IN ('open', 'active', 'blocked')) ORDER BY t.state IN "
                    "('open', 'active', 'blocked') DESC, t.repo, t.file, t.line");
    sqlite3_bind_text(query, 1, aliases.items[0], -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(query, 2, aliases.items[aliases.count - 1], -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(query, 3, open_only);
    string_list_free(&aliases);
    return query;
}

void read_add_fact_object(answer_item *item, const char *object, const char *resolution, const char *where) {
    if (resolution != NULL && strcmp(resolution, "computed") == 0) {
        char *text = sqlite3_mprintf("computed at %s", where);
        answer_add_text(item, "object", object, ANSWER_SHOW_HIDDEN);
        answer_add_shown(item, "computed_at", where, text);
        answer_add_text(item, "expression", object, ANSWER_SHOW_VALUE);
        sqlite3_free(text);
    } else {
        answer_add_text(item, "object", object, ANSWER_SHOW_VALUE);
    }
}

const char *read_column_value(const char *columns, const char *name, sqlite3_stmt *row, int first) {
    const char *at = columns;
    int column = first;
    while (*at != '\0') {
        size_t length = strcspn(at, " ");
        if (length == strlen(name) && strncmp(at, name, length) == 0) {
            return (const char *)sqlite3_column_text(row, column);
        }
        column++;
        at += length;
        while (*at == ' ') {
            at++;
        }
    }
    return NULL;
}

sqlite3_stmt *read_prepare(read_context *context, const char *sql) {
    return prepare(context, sql);
}
