#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "directory.h"
#include "freshen.h"
#include "indexer.h"
#include "layout.h"
#include "memory.h"
#include "path.h"
#include "process.h"
#include "store.h"
#include "test_assert.h"
#include "test_git.h"

#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <io.h>
#define make_writable(path) _chmod(path, _S_IREAD | _S_IWRITE)
#else
#define make_writable(path) chmod(path, 0644)
#endif

typedef struct {
    char *seed;
    char *upstream;
    char *root;
    char *app;
    char *work;
} fixture;

/**
 * An upstream with `main` and `development`, a seed checkout that pushes to it, and `org/app` cloned from it under the
 * root, checked out on a feature branch whose files must never be indexed.
 */
static void make_fixture(const char *work_folder, fixture *made) {
    made->work = path_join(work_folder, "work");
    made->seed = path_join(work_folder, "seed");
    made->upstream = path_join(work_folder, "upstream.git");
    made->root = path_join(work_folder, "root");
    made->app = path_join(made->root, "org/app");
    directory_make_all(made->work);
    directory_make_all(made->seed);
    directory_make_all(made->upstream);
    directory_make_all(made->app);
    free(git_in(made->upstream, "init", "-q", "--bare", NULL));
    free(git_in(made->upstream, "symbolic-ref", "HEAD", "refs/heads/main", NULL));
    free(git_in(made->seed, "init", "-q", "-b", "main", NULL));
    commit_file(made->seed, "docs/README.md", "# App\n\nThe app.\n", "start");
    commit_file(made->seed, "notes.md", "Notes.\n", "notes");
    run_git(made->seed, "checkout", "-q", "-b", "development");
    commit_file(made->seed, "docs/dev.md", "In development.\n", "develop");
    run_git(made->seed, "remote", "add", "origin", made->upstream);
    run_git(made->seed, "push", "-q", "origin", "main");
    run_git(made->seed, "push", "-q", "origin", "development");
    free(git_in(made->app, "clone", "-q", made->upstream, ".", NULL));
    run_git(made->app, "checkout", "-q", "-b", "feature");
    commit_file(made->app, "feature.md", "Only on a feature branch.\n", "feature");
}

static void free_fixture(fixture *made) {
    free(made->seed);
    free(made->upstream);
    free(made->root);
    free(made->app);
    free(made->work);
}

static tarn_store *open_store(const char *work_folder) {
    char *path = path_join(work_folder, "cache/index.sqlite");
    tarn_store *store = NULL;
    EXPECT_TRUE(tarn_store_open(path, &store) == 0);
    free(path);
    return store;
}

static tarn_index_options default_options(const fixture *made) {
    tarn_index_options options;
    options.fetch = 0;
    options.branches = TARN_BRANCHES_REMOTE;
    options.work_folder = made->work;
    return options;
}

static tarn_index_summary index_root(tarn_store *store, const fixture *made, const tarn_index_options *options) {
    tarn_layout layout;
    tarn_index_summary summary;
    memset(&summary, 0, sizeof summary);
    EXPECT_TRUE(tarn_layout_read(made->root, &layout) == 0);
    EXPECT_TRUE(tarn_index_root(store, &layout, options, &summary) == 0);
    tarn_layout_free(&layout);
    return summary;
}

/** The first column of the first row a query answers, as a new string, or "(none)". */
static char *answer(tarn_store *store, const char *sql) {
    sqlite3_stmt *query = NULL;
    char *text = NULL;
    if (sqlite3_prepare_v2(tarn_store_database(store), sql, -1, &query, NULL) == SQLITE_OK &&
        sqlite3_step(query) == SQLITE_ROW && sqlite3_column_text(query, 0) != NULL) {
        text = memory_copy_string((const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
    return text != NULL ? text : memory_copy_string("(none)");
}

static void expect_answer(tarn_store *store, const char *sql, const char *expected) {
    char *actual = answer(store, sql);
    EXPECT_TEXT(actual, expected);
    free(actual);
}

static void expect_commit(tarn_store *store, const char *role, const char *checkout, const char *ref) {
    char *expected = git_in(checkout, "rev-parse", ref, NULL);
    char *sql = sqlite3_mprintf("SELECT commit_id FROM branch_read WHERE repo = 'org/app' AND role = %Q", role);
    expect_answer(store, sql, expected != NULL ? expected : "(git failed)");
    sqlite3_free(sql);
    free(expected);
}

static void branch_choice(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    make_fixture(work_folder, &made);
    options = default_options(&made);
    index_root(store, &made, &options);
    expect_commit(store, "development", made.upstream, "development");
    expect_commit(store, "default", made.upstream, "main");
    expect_answer(store, "SELECT branch || ' ' || source FROM branch_read WHERE role = 'default'", "main remote");
    expect_answer(store, "SELECT count(*) FROM file WHERE role = 'development' AND path = 'docs/dev.md'", "1");
    expect_answer(store, "SELECT count(*) FROM file WHERE role = 'default' AND path = 'docs/dev.md'", "0");
    expect_answer(store, "SELECT count(*) FROM file WHERE path = 'feature.md'", "0");
    tarn_store_close(store);
    free_fixture(&made);
}

static void without_a_remote(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    char *solo = path_join(work_folder, "root/org/solo");
    make_fixture(work_folder, &made);
    directory_make_all(solo);
    free(git_in(solo, "init", "-q", "-b", "main", NULL));
    commit_file(solo, "a.md", "A.\n", "a");
    run_git(solo, "checkout", "-q", "-b", "development");
    commit_file(solo, "b.md", "B.\n", "b");
    run_git(solo, "checkout", "-q", "main", NULL);
    options = default_options(&made);
    index_root(store, &made, &options);
    expect_answer(store, "SELECT branch || ' ' || source FROM branch_read WHERE repo = 'org/solo' AND role = 'development'",
                  "development local");
    expect_answer(store, "SELECT branch || ' ' || source FROM branch_read WHERE repo = 'org/solo' AND role = 'default'",
                  "main local");
    expect_answer(store, "SELECT count(*) FROM file WHERE repo = 'org/solo' AND role = 'default' AND path = 'b.md'", "0");
    tarn_store_close(store);
    free(solo);
    free_fixture(&made);
}

static void make_local_commits_ahead(const fixture *made) {
    run_git(made->app, "checkout", "-q", "development", NULL);
    commit_file(made->app, "local-one.md", "One.\n", "one");
    commit_file(made->app, "local-two.md", "Two.\n", "two");
}

static void local_commits_ahead(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    make_fixture(work_folder, &made);
    make_local_commits_ahead(&made);
    options = default_options(&made);
    index_root(store, &made, &options);
    expect_commit(store, "development", made.upstream, "development");
    expect_answer(store, "SELECT ahead FROM branch_read WHERE role = 'development'", "2");
    tarn_store_close(store);
    free_fixture(&made);
}

static void branch_local(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    make_fixture(work_folder, &made);
    make_local_commits_ahead(&made);
    options = default_options(&made);
    options.branches = TARN_BRANCHES_LOCAL;
    index_root(store, &made, &options);
    expect_commit(store, "development", made.app, "development");
    expect_answer(store, "SELECT source FROM branch_read WHERE role = 'development'", "local");
    expect_answer(store, "SELECT count(*) FROM file WHERE role = 'development' AND path = 'local-two.md'", "1");
    tarn_store_close(store);
    free_fixture(&made);
}

static void second_run_reads_no_blob(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    tarn_index_summary first;
    tarn_index_summary second;
    make_fixture(work_folder, &made);
    options = default_options(&made);
    first = index_root(store, &made, &options);
    second = index_root(store, &made, &options);
    EXPECT_TRUE(first.blobs_read > 0);
    EXPECT_TRUE(second.blobs_read == 0);
    EXPECT_TRUE(second.repos_unchanged == 1 && second.repos_read == 0);
    tarn_store_close(store);
    free_fixture(&made);
}

/** A file an exclusion glob matches is never read, and leaves the index when the glob is added and returns when it goes. */
static void excluded_file_never_read(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    tarn_index_summary summary;
    string_list globs;
    static const char count_sql[] = "SELECT count(*) FROM file WHERE repo = 'org/app' AND path = 'notes.md'";
    make_fixture(work_folder, &made);
    options = default_options(&made);
    index_root(store, &made, &options);
    expect_answer(store, count_sql, "2");
    string_list_init(&globs);
    string_list_push(&globs, "org/app/note*.md");
    EXPECT_TRUE(tarn_index_set_excludes(store, &globs) == 1);
    EXPECT_TRUE(tarn_index_set_excludes(store, &globs) == 0);
    summary = index_root(store, &made, &options);
    EXPECT_TRUE(summary.repos_read == 1);
    expect_answer(store, count_sql, "0");
    expect_answer(store, "SELECT count(*) FROM file WHERE repo = 'org/app' AND path = 'docs/README.md'", "2");
    string_list_free(&globs);
    string_list_init(&globs);
    EXPECT_TRUE(tarn_index_set_excludes(store, &globs) == 1);
    index_root(store, &made, &options);
    expect_answer(store, count_sql, "2");
    string_list_free(&globs);
    tarn_store_close(store);
    free_fixture(&made);
}

static void push_a_change(const fixture *made) {
    commit_file(made->seed, "docs/dev.md", "Changed in development.\n", "change");
    run_git(made->seed, "push", "-q", "origin", "development");
}

static void moved_ref_rereads_one_blob(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    tarn_index_summary summary;
    make_fixture(work_folder, &made);
    options = default_options(&made);
    index_root(store, &made, &options);
    push_a_change(&made);
    run_git(made.app, "fetch", "-q", NULL, NULL);
    summary = index_root(store, &made, &options);
    EXPECT_TRUE(summary.blobs_read == 1);
    EXPECT_TRUE(summary.repos_read == 1);
    expect_answer(store, "SELECT first_line FROM file WHERE role = 'development' AND path = 'docs/dev.md'",
                  "Changed in development.");
    tarn_store_close(store);
    free_fixture(&made);
}

static void dirty_tree_recorded_not_indexed(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    make_fixture(work_folder, &made);
    write_file(made.app, "docs/README.md", "# Dirty\n");
    options = default_options(&made);
    index_root(store, &made, &options);
    expect_answer(store, "SELECT dirty FROM repo WHERE key = 'org/app'", "1");
    expect_answer(store, "SELECT first_line FROM file WHERE role = 'default' AND path = 'docs/README.md'", "# App");
    tarn_store_close(store);
    free_fixture(&made);
}

static void fetch_runs_git_fetch(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    char *old_head;
    make_fixture(work_folder, &made);
    old_head = git_in(made.upstream, "rev-parse", "development", NULL);
    push_a_change(&made);
    options = default_options(&made);
    index_root(store, &made, &options);
    expect_answer(store, "SELECT commit_id FROM branch_read WHERE role = 'development'", old_head);
    options.fetch = 1;
    index_root(store, &made, &options);
    expect_commit(store, "development", made.upstream, "development");
    tarn_store_close(store);
    free(old_head);
    free_fixture(&made);
}

/** A fetch that fails is named in the summary, never silent, and the repo is still read at the refs it has. */
static void failed_fetch_is_named(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    tarn_index_summary summary;
    char *missing = path_join(work_folder, "missing.git");
    make_fixture(work_folder, &made);
    run_git(made.app, "remote", "set-url", "origin", missing);
    options = default_options(&made);
    options.fetch = 1;
    summary = index_root(store, &made, &options);
    EXPECT_TRUE(summary.fetches_failed.count == 1);
    EXPECT_TEXT(summary.fetches_failed.count == 1 ? summary.fetches_failed.items[0] : "(none)", "org/app");
    EXPECT_TRUE(summary.repos_failed == 0 && summary.repos_read == 1);
    tarn_index_summary_free(&summary);
    tarn_store_close(store);
    free(missing);
    free_fixture(&made);
}

static void read_command_reindexes_moved_repo(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    tarn_index_summary summary;
    tarn_scope scope;
    make_fixture(work_folder, &made);
    string_list_init(&scope.repos);
    options = default_options(&made);
    index_root(store, &made, &options);
    EXPECT_TRUE(tarn_freshen(store, &scope, &options, &summary) == 0);
    EXPECT_TRUE(summary.repos_read == 0 && summary.blobs_read == 0);
    push_a_change(&made);
    run_git(made.app, "fetch", "-q", NULL, NULL);
    EXPECT_TRUE(tarn_freshen(store, &scope, &options, &summary) == 0);
    EXPECT_TRUE(summary.repos_read == 1 && summary.blobs_read == 1);
    expect_commit(store, "development", made.upstream, "development");
    tarn_store_close(store);
    free_fixture(&made);
}

static long long stored_number(tarn_store *store, const char *sql) {
    char *text = answer(store, sql);
    long long number = strtoll(text, NULL, 10);
    free(text);
    return number;
}

/** Waits until the clock has passed seconds, so a time written next differs from one written before. */
static void wait_past(long long seconds) {
    while ((long long)time(NULL) <= seconds) {
    }
}

static void vendored_repo_not_indexed(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    tarn_index_summary summary;
    char *vendored = path_join(work_folder, "root/org/vendor/lib");
    make_fixture(work_folder, &made);
    directory_make_all(vendored);
    free(git_in(vendored, "init", "-q", "-b", "main", NULL));
    run_git(vendored, "remote", "add", "origin", "https://github.com/someone/lib.git");
    commit_file(vendored, "docs/README.md", "# Lib\n\nA library someone else writes.\n", "lib");
    options = default_options(&made);
    summary = index_root(store, &made, &options);
    expect_answer(store, "SELECT vendored || ' ' || remote_url FROM repo WHERE key = 'org/vendor/lib'",
                  "1 https://github.com/someone/lib.git");
    expect_answer(store, "SELECT count(*) FROM file WHERE repo = 'org/vendor/lib'", "0");
    expect_answer(store, "SELECT count(*) FROM section WHERE repo = 'org/vendor/lib'", "0");
    expect_answer(store, "SELECT count(*) FROM branch_read WHERE repo = 'org/vendor/lib'", "0");
    EXPECT_TRUE(summary.repos_failed == 0);
    tarn_store_close(store);
    free(vendored);
    free_fixture(&made);
}

static void identical_blob_stored_once(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    make_fixture(work_folder, &made);
    options = default_options(&made);
    index_root(store, &made, &options);
    expect_answer(store, "SELECT count(*) FROM file WHERE repo = 'org/app' AND path = 'docs/README.md'", "2");
    expect_answer(store, "SELECT count(*) FROM section WHERE repo = 'org/app' AND file = 'docs/README.md'", "1");
    expect_answer(store, "SELECT count(*) FROM section WHERE repo = 'org/app' AND file = 'docs/dev.md'", "1");
    tarn_store_close(store);
    free_fixture(&made);
}

static void forget_roles_gone(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    make_fixture(work_folder, &made);
    options = default_options(&made);
    index_root(store, &made, &options);
    run_git(made.app, "update-ref", "-d", "refs/remotes/origin/development", NULL);
    index_root(store, &made, &options);
    expect_answer(store, "SELECT count(*) FROM branch_read WHERE repo = 'org/app' AND role = 'development'", "0");
    expect_answer(store, "SELECT count(*) FROM file WHERE repo = 'org/app' AND role = 'development'", "0");
    expect_answer(store, "SELECT count(*) FROM section WHERE repo = 'org/app' AND file = 'docs/dev.md'", "0");
    expect_answer(store, "SELECT count(*) FROM section WHERE repo = 'org/app' AND file = 'docs/README.md'", "1");
    tarn_store_close(store);
    free_fixture(&made);
}

static void file_forget_keeps_shared_content(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    make_fixture(work_folder, &made);
    options = default_options(&made);
    index_root(store, &made, &options);
    EXPECT_TRUE(tarn_store_file_forget(store, "org/app", "development", "docs/README.md") == 0);
    expect_answer(store, "SELECT group_concat(role) FROM file WHERE repo = 'org/app' AND path = 'docs/README.md'",
                  "default");
    expect_answer(store, "SELECT count(*) FROM section WHERE repo = 'org/app' AND file = 'docs/README.md'", "1");
    EXPECT_TRUE(tarn_store_file_forget(store, "org/app", "default", "docs/README.md") == 0);
    expect_answer(store, "SELECT count(*) FROM file WHERE repo = 'org/app' AND path = 'docs/README.md'", "0");
    expect_answer(store, "SELECT count(*) FROM section WHERE repo = 'org/app' AND file = 'docs/README.md'", "0");
    tarn_store_close(store);
    free_fixture(&made);
}

static void unchanged_repo_starts_no_git(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    tarn_scope scope;
    tarn_index_summary summary;
    long before;
    char *index_file;
    char *content;
    size_t length;
    make_fixture(work_folder, &made);
    string_list_init(&scope.repos);
    options = default_options(&made);
    index_root(store, &made, &options);
    before = process_run_count();
    index_root(store, &made, &options);
    EXPECT_TRUE(tarn_freshen(store, &scope, &options, &summary) == 0);
    EXPECT_TRUE(process_run_count() == before);
    expect_answer(store, "SELECT dirty FROM repo WHERE key = 'org/app'", "0");
    write_file(made.app, "docs/README.md", "# Dirty\n");
    run_git(made.app, "add", "docs/README.md", NULL, NULL);
    index_file = path_join(made.app, ".git/index");
    wait_past(stored_number(store, "SELECT index_time FROM repo WHERE key = 'org/app'"));
    EXPECT_TRUE(directory_read_file(index_file, &content, &length) == 0);
    EXPECT_TRUE(directory_replace_file(index_file, content, length) == 0);
    EXPECT_TRUE(tarn_freshen(store, &scope, &options, &summary) == 0);
    expect_answer(store, "SELECT dirty FROM repo WHERE key = 'org/app'", "1");
    free(content);
    free(index_file);
    tarn_store_close(store);
    free_fixture(&made);
}

static void unborn_head_is_empty(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    tarn_index_summary summary;
    char *empty = path_join(work_folder, "root/org/empty");
    make_fixture(work_folder, &made);
    directory_make_all(empty);
    free(git_in(empty, "init", "-q", "-b", "main", NULL));
    options = default_options(&made);
    summary = index_root(store, &made, &options);
    EXPECT_TRUE(summary.repos_failed == 0);
    expect_answer(store, "SELECT empty FROM repo WHERE key = 'org/empty'", "1");
    tarn_store_close(store);
    free(empty);
    free_fixture(&made);
}

static void fetch_refreshes_fetch_time(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    long long first;
    make_fixture(work_folder, &made);
    options = default_options(&made);
    options.fetch = 1;
    index_root(store, &made, &options);
    first = stored_number(store, "SELECT fetched_at FROM branch_read WHERE repo = 'org/app' AND role = 'default'");
    EXPECT_TRUE(first > 0);
    wait_past(first + 1);
    index_root(store, &made, &options);
    EXPECT_TRUE(stored_number(store, "SELECT fetched_at FROM branch_read WHERE repo = 'org/app' AND role = "
                                     "'default'") > first);
    tarn_store_close(store);
    free_fixture(&made);
}

static void remote_url_without_userinfo(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    char *secret = path_join(work_folder, "root/org/secret");
    make_fixture(work_folder, &made);
    directory_make_all(secret);
    free(git_in(secret, "init", "-q", "-b", "main", NULL));
    run_git(secret, "remote", "add", "origin", "https://someone:a-token@github.com/acme/secret.git");
    commit_file(secret, "README.md", "Secret.\n", "secret");
    options = default_options(&made);
    index_root(store, &made, &options);
    expect_answer(store, "SELECT remote_url || ' ' || account FROM repo WHERE key = 'org/secret'",
                  "https://github.com/acme/secret.git acme");
    tarn_store_close(store);
    free(secret);
    free_fixture(&made);
}

static void vendor_folder_in_a_repo_not_indexed(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    make_fixture(work_folder, &made);
    commit_file(made.seed, "vendor/lib/README.md", "# Lib\n\nSomeone else's notes.\n", "vendor a lib");
    commit_file(made.seed, "src/vendor/deep/notes.md", "# Deep\n\nVendored deeper.\n", "vendor deeper");
    run_git(made.seed, "push", "-q", "origin", "development");
    run_git(made.app, "fetch", "-q", NULL, NULL);
    options = default_options(&made);
    index_root(store, &made, &options);
    expect_answer(store, "SELECT count(*) FROM file WHERE repo = 'org/app' AND role = 'development'", "3");
    expect_answer(store, "SELECT count(*) FROM file WHERE path LIKE 'vendor/%' OR path LIKE '%/vendor/%'", "0");
    expect_answer(store, "SELECT count(*) FROM section WHERE file LIKE 'vendor/%' OR file LIKE '%/vendor/%'", "0");
    tarn_store_close(store);
    free_fixture(&made);
}

/** `org/app` alone, without a remote, holding two C files and a README in one commit. */
static void make_solo_fixture(const char *work_folder, fixture *made) {
    memset(made, 0, sizeof *made);
    made->work = path_join(work_folder, "work");
    made->root = path_join(work_folder, "root");
    made->app = path_join(made->root, "org/app");
    directory_make_all(made->work);
    directory_make_all(made->app);
    free(git_in(made->app, "init", "-q", "-b", "main", NULL));
    run_git(made->app, "config", "core.autocrlf", "false", NULL);
    write_file(made->app, "src/alpha.c", "int alpha_symbol;\n");
    write_file(made->app, "lib/gamma.c", "int gamma_symbol;\n");
    commit_file(made->app, "docs/README.md", "# App\n\nThe app.\n", "the fixture");
}

/** Truncates the loose object id names to nothing, as a disk that lost it mid-write leaves it. */
static void empty_object(const fixture *made, const char *id) {
    char relative[64];
    char *path;
    FILE *file;
    snprintf(relative, sizeof relative, ".git/objects/%.2s/%s", id, id + 2);
    path = path_join(made->app, relative);
    EXPECT_TRUE(make_writable(path) == 0);
    file = fopen(path, "wb");
    EXPECT_TRUE(file != NULL);
    if (file != NULL) {
        fclose(file);
    }
    free(path);
}

static void empty_object_at(const fixture *made, const char *revision) {
    char *id = git_in(made->app, "rev-parse", revision, NULL);
    if (id != NULL) {
        empty_object(made, id);
    }
    free(id);
}

static const char symbols_sql[] = "SELECT group_concat(identifier) FROM (SELECT identifier FROM fact_references WHERE "
                                  "identifier LIKE '%\\_symbol' ESCAPE '\\' ORDER BY identifier)";

static void unreadable_blob_skipped_and_counted(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    make_solo_fixture(work_folder, &made);
    empty_object_at(&made, "HEAD:src/alpha.c");
    options = default_options(&made);
    index_root(store, &made, &options);
    expect_answer(store, symbols_sql, "gamma_symbol");
    expect_answer(store, "SELECT first_line FROM file WHERE repo = 'org/app' AND path = 'docs/README.md'", "# App");
    expect_answer(store, "SELECT count(DISTINCT object) FROM unreadable WHERE repo = 'org/app'", "1");
    tarn_store_close(store);
    free_fixture(&made);
}

static void unreadable_tree_skipped_and_counted(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    make_solo_fixture(work_folder, &made);
    empty_object_at(&made, "HEAD:lib");
    options = default_options(&made);
    index_root(store, &made, &options);
    expect_answer(store, symbols_sql, "alpha_symbol");
    expect_answer(store, "SELECT first_line FROM file WHERE repo = 'org/app' AND path = 'docs/README.md'", "# App");
    expect_answer(store, "SELECT count(DISTINCT object) FROM unreadable WHERE repo = 'org/app'", "1");
    tarn_store_close(store);
    free_fixture(&made);
}

/** A repo git cannot read at all is tried again only once its refs move, not on every run that changed nothing. */
static void failed_repo_not_retried_until_its_refs_move(const char *work_folder) {
    fixture made;
    tarn_store *store = open_store(work_folder);
    tarn_index_options options;
    tarn_index_summary summary;
    char *tree;
    char *commit;
    long before;
    make_solo_fixture(work_folder, &made);
    tree = git_in(made.app, "rev-parse", "HEAD^{tree}", NULL);
    empty_object_at(&made, "HEAD");
    options = default_options(&made);
    summary = index_root(store, &made, &options);
    EXPECT_TRUE(summary.repos_failed == 1);
    expect_answer(store, "SELECT count(*) FROM repo WHERE key = 'org/app'", "1");
    before = process_run_count();
    summary = index_root(store, &made, &options);
    EXPECT_TRUE(summary.repos_failed == 1);
    EXPECT_TRUE(process_run_count() == before);
    commit = git_in(made.app, "commit-tree", tree != NULL ? tree : "", "-m", "start again", NULL);
    run_git(made.app, "update-ref", "refs/heads/main", commit != NULL ? commit : "", NULL);
    summary = index_root(store, &made, &options);
    EXPECT_TRUE(summary.repos_failed == 0 && summary.repos_read == 1);
    expect_answer(store, symbols_sql, "alpha_symbol,gamma_symbol");
    free(commit);
    free(tree);
    tarn_store_close(store);
    free_fixture(&made);
}

static const test_case cases[] = {
    {"branch-choice", branch_choice},
    {"without-a-remote", without_a_remote},
    {"local-commits-ahead", local_commits_ahead},
    {"branch-local", branch_local},
    {"second-run-reads-no-blob", second_run_reads_no_blob},
    {"moved-ref-rereads-one-blob", moved_ref_rereads_one_blob},
    {"dirty-tree-recorded-not-indexed", dirty_tree_recorded_not_indexed},
    {"fetch-runs-git-fetch", fetch_runs_git_fetch},
    {"failed-fetch-is-named", failed_fetch_is_named},
    {"read-command-reindexes-moved-repo", read_command_reindexes_moved_repo},
    {"vendored-repo-not-indexed", vendored_repo_not_indexed},
    {"identical-blob-stored-once", identical_blob_stored_once},
    {"forget-roles-gone", forget_roles_gone},
    {"file-forget-keeps-shared-content", file_forget_keeps_shared_content},
    {"unchanged-repo-starts-no-git", unchanged_repo_starts_no_git},
    {"excluded-file-never-read", excluded_file_never_read},
    {"unborn-head-is-empty", unborn_head_is_empty},
    {"fetch-refreshes-fetch-time", fetch_refreshes_fetch_time},
    {"remote-url-without-userinfo", remote_url_without_userinfo},
    {"vendor-folder-in-a-repo-not-indexed", vendor_folder_in_a_repo_not_indexed},
    {"unreadable-blob-skipped-and-counted", unreadable_blob_skipped_and_counted},
    {"unreadable-tree-skipped-and-counted", unreadable_tree_skipped_and_counted},
    {"failed-repo-not-retried-until-its-refs-move", failed_repo_not_retried_until_its_refs_move},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
