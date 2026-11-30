#include "directory.h"
#include "freshen.h"
#include "indexer.h"
#include "layout.h"
#include "memory.h"
#include "path.h"
#include "process.h"
#include "store.h"
#include "test_assert.h"

#include <stdarg.h>
#include <stdlib.h>

#define MAX_GIT_ARGUMENTS 16

/** Runs git in folder with the given arguments (ending with NULL) and returns its first output line, or NULL. */
static char *git_in(const char *folder, ...) {
    const char *arguments[MAX_GIT_ARGUMENTS] = {"git", "-C", folder};
    size_t count = 3;
    process_output output;
    char *line = NULL;
    va_list list;
    va_start(list, folder);
    while (count < MAX_GIT_ARGUMENTS - 1 && (arguments[count] = va_arg(list, const char *)) != NULL) {
        count++;
    }
    va_end(list);
    arguments[count] = NULL;
    if (process_run(arguments, NULL, &output) != 0) {
        fprintf(stderr, "git %s %s failed in %s\n", arguments[3], count > 4 ? arguments[4] : "", folder);
        test_failures++;
    } else {
        line = memory_copy_bytes(output.data, strcspn(output.data, "\r\n"));
    }
    process_output_free(&output);
    return line;
}

static void run_git(const char *folder, const char *first, const char *second, const char *third, const char *fourth) {
    free(git_in(folder, first, second, third, fourth, NULL));
}

static void write_file(const char *folder, const char *relative, const char *content) {
    char *path = path_join(folder, relative);
    char *parent = path_parent(path);
    directory_make_all(parent);
    EXPECT_TRUE(directory_replace_file(path, content, strlen(content)) == 0);
    free(parent);
    free(path);
}

static void commit_file(const char *folder, const char *relative, const char *content, const char *message) {
    write_file(folder, relative, content);
    run_git(folder, "add", "-A", NULL, NULL);
    run_git(folder, "commit", "-q", "-m", message);
}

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

static const test_case cases[] = {
    {"branch-choice", branch_choice},
    {"without-a-remote", without_a_remote},
    {"local-commits-ahead", local_commits_ahead},
    {"branch-local", branch_local},
    {"second-run-reads-no-blob", second_run_reads_no_blob},
    {"moved-ref-rereads-one-blob", moved_ref_rereads_one_blob},
    {"dirty-tree-recorded-not-indexed", dirty_tree_recorded_not_indexed},
    {"fetch-runs-git-fetch", fetch_runs_git_fetch},
    {"read-command-reindexes-moved-repo", read_command_reindexes_moved_repo},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
