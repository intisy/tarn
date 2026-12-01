#include "config.h"
#include "memory.h"
#include "path.h"
#include "places.h"
#include "store.h"
#include "test_assert.h"

#include "sqlite3.h"

#include <stdlib.h>

typedef struct {
    const char *name;
    const char *value;
} variable;

static const char *lookup(const void *context, const char *name) {
    const variable *variables = context;
    size_t index;
    for (index = 0; variables[index].name != NULL; index++) {
        if (strcmp(variables[index].name, name) == 0) {
            return variables[index].value;
        }
    }
    return NULL;
}

static void expect_places(tarn_system system, const variable *variables, const char *cache, const char *state) {
    tarn_environment environment;
    tarn_place_paths paths;
    environment.system = system;
    environment.lookup = lookup;
    environment.context = variables;
    EXPECT_TRUE(tarn_places(&environment, &paths) == 0);
    EXPECT_TEXT(paths.cache, cache);
    EXPECT_TEXT(paths.state, state);
    tarn_place_paths_free(&paths);
}

static void places_on_windows(const char *work_folder) {
    static const variable variables[] = {
        {"LOCALAPPDATA", "C:\\Users\\a\\AppData\\Local"}, {"HOME", "/ignored"}, {NULL, NULL}};
    (void)work_folder;
    expect_places(TARN_SYSTEM_WINDOWS, variables, "C:\\Users\\a\\AppData\\Local/tarn/cache",
                  "C:\\Users\\a\\AppData\\Local/tarn");
}

static void places_on_macos(const char *work_folder) {
    static const variable variables[] = {{"HOME", "/Users/a"}, {"XDG_CACHE_HOME", "/ignored"}, {NULL, NULL}};
    (void)work_folder;
    expect_places(TARN_SYSTEM_MACOS, variables, "/Users/a/Library/Caches/tarn",
                  "/Users/a/Library/Application Support/tarn");
}

static void places_on_linux_from_xdg(const char *work_folder) {
    static const variable variables[] = {
        {"HOME", "/home/a"}, {"XDG_CACHE_HOME", "/xdg/cache"}, {"XDG_STATE_HOME", "/xdg/state"}, {NULL, NULL}};
    (void)work_folder;
    expect_places(TARN_SYSTEM_LINUX, variables, "/xdg/cache/tarn", "/xdg/state/tarn");
}

static void places_on_linux_from_home(const char *work_folder) {
    static const variable variables[] = {{"HOME", "/home/a"}, {"XDG_CACHE_HOME", ""}, {NULL, NULL}};
    (void)work_folder;
    expect_places(TARN_SYSTEM_LINUX, variables, "/home/a/.cache/tarn", "/home/a/.local/state/tarn");
}

static void overrides_win_on_every_system(const char *work_folder) {
    static const variable variables[] = {{"HOME", "/home/a"},
                                         {"LOCALAPPDATA", "C:/Local"},
                                         {"XDG_CACHE_HOME", "/xdg/cache"},
                                         {"TARN_CACHE", "/override/cache"},
                                         {"TARN_STATE", "/override/state"},
                                         {NULL, NULL}};
    (void)work_folder;
    expect_places(TARN_SYSTEM_WINDOWS, variables, "/override/cache", "/override/state");
    expect_places(TARN_SYSTEM_MACOS, variables, "/override/cache", "/override/state");
    expect_places(TARN_SYSTEM_LINUX, variables, "/override/cache", "/override/state");
}

static void refuses_without_a_home(const char *work_folder) {
    static const variable variables[] = {{NULL, NULL}};
    tarn_environment environment;
    tarn_place_paths paths;
    (void)work_folder;
    environment.lookup = lookup;
    environment.context = variables;
    environment.system = TARN_SYSTEM_WINDOWS;
    EXPECT_TRUE(tarn_places(&environment, &paths) != 0);
    environment.system = TARN_SYSTEM_MACOS;
    EXPECT_TRUE(tarn_places(&environment, &paths) != 0);
    environment.system = TARN_SYSTEM_LINUX;
    EXPECT_TRUE(tarn_places(&environment, &paths) != 0);
}

static void root_remembered(const char *work_folder) {
    char *state = path_join(work_folder, "state/nested");
    char *root = NULL;
    EXPECT_TRUE(tarn_config_read_root(state, &root) != 0);
    EXPECT_TRUE(tarn_config_write_root(state, "F:/Documents/GitHub") == 0);
    EXPECT_TRUE(tarn_config_read_root(state, &root) == 0);
    EXPECT_TEXT(root, "F:/Documents/GitHub");
    free(root);
    EXPECT_TRUE(tarn_config_write_root(state, "/home/a/code") == 0);
    EXPECT_TRUE(tarn_config_read_root(state, &root) == 0);
    EXPECT_TEXT(root, "/home/a/code");
    free(root);
    free(state);
}

static long long count_rows(tarn_store *store, const char *query) {
    sqlite3_stmt *statement = NULL;
    long long count = -1;
    if (sqlite3_prepare_v2(tarn_store_database(store), query, -1, &statement, NULL) == SQLITE_OK &&
        sqlite3_step(statement) == SQLITE_ROW) {
        count = sqlite3_column_int64(statement, 0);
    }
    sqlite3_finalize(statement);
    return count;
}

static int execute(tarn_store *store, const char *statement) {
    return sqlite3_exec(tarn_store_database(store), statement, NULL, NULL, NULL) == SQLITE_OK;
}

static char *store_path(const char *work_folder) {
    return path_join(work_folder, "cache/index.sqlite");
}

static void insert_repo(tarn_store *store, const char *repo, const char *purpose) {
    char *statement = sqlite3_mprintf("INSERT INTO repo(key, purpose) VALUES (%Q, %Q)", repo, purpose);
    EXPECT_TRUE(execute(store, statement));
    sqlite3_free(statement);
}

static void rebuilt_on_older_schema(const char *work_folder) {
    char *path = store_path(work_folder);
    tarn_store *store = NULL;
    EXPECT_TRUE(tarn_store_open(path, &store) == 0);
    insert_repo(store, "weivel/core", "The engine.");
    EXPECT_TRUE(execute(store, "UPDATE meta SET value = 'an older schema' WHERE key = 'schema'"));
    tarn_store_close(store);
    EXPECT_TRUE(tarn_store_open(path, &store) == 0);
    EXPECT_TRUE(count_rows(store, "SELECT count(*) FROM repo") == 0);
    EXPECT_TRUE(count_rows(store, "SELECT count(*) FROM meta WHERE key = 'schema' AND value <> 'an older schema'") ==
                1);
    tarn_store_close(store);
    free(path);
}

static void kept_when_schema_matches(const char *work_folder) {
    char *path = store_path(work_folder);
    tarn_store *store = NULL;
    EXPECT_TRUE(tarn_store_open(path, &store) == 0);
    insert_repo(store, "weivel/core", "The engine.");
    tarn_store_close(store);
    EXPECT_TRUE(tarn_store_open(path, &store) == 0);
    EXPECT_TRUE(count_rows(store, "SELECT count(*) FROM repo") == 1);
    tarn_store_close(store);
    free(path);
}

static char *first_text(tarn_store *store, const char *sql) {
    sqlite3_stmt *query = NULL;
    char *text = NULL;
    if (sqlite3_prepare_v2(tarn_store_database(store), sql, -1, &query, NULL) == SQLITE_OK &&
        sqlite3_step(query) == SQLITE_ROW && sqlite3_column_text(query, 0) != NULL) {
        text = memory_copy_string((const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
    return text;
}

static void writes_ahead_of_a_log(const char *work_folder) {
    char *path = store_path(work_folder);
    tarn_store *store = NULL;
    char *mode;
    char *synchronous;
    EXPECT_TRUE(tarn_store_open(path, &store) == 0);
    mode = first_text(store, "PRAGMA journal_mode");
    synchronous = first_text(store, "PRAGMA synchronous");
    EXPECT_TEXT(mode, "wal");
    EXPECT_TEXT(synchronous, "1");
    free(mode);
    free(synchronous);
    tarn_store_close(store);
    free(path);
}

/** Nothing asks for a phrase or NEAR, so the full-text index keeps columns but not positions. */
static void search_keeps_no_positions(const char *work_folder) {
    char *path = store_path(work_folder);
    tarn_store *store = NULL;
    char *definition;
    EXPECT_TRUE(tarn_store_open(path, &store) == 0);
    definition = first_text(store, "SELECT sql FROM sqlite_master WHERE name = 'section_search'");
    EXPECT_TRUE(definition != NULL && strstr(definition, "detail = 'column'") != NULL);
    free(definition);
    tarn_store_close(store);
    free(path);
}

static void write_old_facts(tarn_store *store) {
    EXPECT_TRUE(tarn_store_repo_begin(store, "weivel/core") == 0);
    insert_repo(store, "weivel/core", "old");
    EXPECT_TRUE(tarn_store_repo_commit(store) == 0);
}

static void rewrite_without_committing(tarn_store *store) {
    EXPECT_TRUE(tarn_store_repo_begin(store, "weivel/core") == 0);
    EXPECT_TRUE(tarn_store_repo_forget(store, "weivel/core") == 0);
    insert_repo(store, "weivel/core", "new");
}

static void expect_old_facts(tarn_store *store) {
    EXPECT_TRUE(count_rows(store, "SELECT count(*) FROM repo WHERE key = 'weivel/core' AND purpose = 'old'") == 1);
    EXPECT_TRUE(count_rows(store, "SELECT count(*) FROM repo") == 1);
}

static void abandoned_repo_keeps_old_facts(const char *work_folder) {
    char *path = store_path(work_folder);
    tarn_store *store = NULL;
    EXPECT_TRUE(tarn_store_open(path, &store) == 0);
    write_old_facts(store);
    rewrite_without_committing(store);
    EXPECT_TRUE(tarn_store_repo_abandon(store) == 0);
    expect_old_facts(store);
    tarn_store_close(store);
    free(path);
}

/** Ends the process inside an open repo transaction, as a kill would, so the next open finds a hot journal. */
static void killed_mid_repo(const char *work_folder) {
    char *path = store_path(work_folder);
    tarn_store *store = NULL;
    EXPECT_TRUE(tarn_store_open(path, &store) == 0);
    write_old_facts(store);
    rewrite_without_committing(store);
    fflush(NULL);
    _Exit(test_failures == 0 ? 0 : 1);
}

static void after_kill_old_facts_remain(const char *work_folder) {
    char *path = store_path(work_folder);
    tarn_store *store = NULL;
    EXPECT_TRUE(tarn_store_open(path, &store) == 0);
    expect_old_facts(store);
    tarn_store_close(store);
    free(path);
}

static const test_case cases[] = {
    {"places-on-windows", places_on_windows},
    {"places-on-macos", places_on_macos},
    {"places-on-linux-from-xdg", places_on_linux_from_xdg},
    {"places-on-linux-from-home", places_on_linux_from_home},
    {"overrides-win-on-every-system", overrides_win_on_every_system},
    {"refuses-without-a-home", refuses_without_a_home},
    {"root-remembered", root_remembered},
    {"rebuilt-on-older-schema", rebuilt_on_older_schema},
    {"kept-when-schema-matches", kept_when_schema_matches},
    {"writes-ahead-of-a-log", writes_ahead_of_a_log},
    {"search-keeps-no-positions", search_keeps_no_positions},
    {"abandoned-repo-keeps-old-facts", abandoned_repo_keeps_old_facts},
    {"killed-mid-repo", killed_mid_repo},
    {"after-kill-old-facts-remain", after_kill_old_facts_remain},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
