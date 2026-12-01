#include "freshen.h"

#include "branches.h"
#include "memory.h"
#include "path.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    char *repo;
    char *location;
} known_repo;

static void list_known_repos(tarn_store *store, known_repo **repos, size_t *count) {
    sqlite3_stmt *query = NULL;
    *repos = NULL;
    *count = 0;
    if (sqlite3_prepare_v2(tarn_store_database(store),
                           "SELECT repo, min(path) FROM location JOIN repo ON repo.key = location.repo WHERE NOT "
                           "repo.vendored GROUP BY repo ORDER BY repo",
                           -1, &query,
                           NULL) != SQLITE_OK) {
        return;
    }
    while (sqlite3_step(query) == SQLITE_ROW) {
        *repos = memory_resize(*repos, (*count + 1) * sizeof **repos);
        (*repos)[*count].repo = memory_copy_string((const char *)sqlite3_column_text(query, 0));
        (*repos)[*count].location = memory_copy_string((const char *)sqlite3_column_text(query, 1));
        (*count)++;
    }
    sqlite3_finalize(query);
}

static int commit_matches(tarn_store *store, const char *repo, const tarn_branch_choice *choice) {
    sqlite3_stmt *query = NULL;
    int matches = 0;
    if (sqlite3_prepare_v2(tarn_store_database(store),
                           "SELECT 1 FROM branch_read WHERE repo = ? AND role = ? AND commit_id = ?", -1, &query,
                           NULL) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, choice->role, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, choice->commit, -1, SQLITE_STATIC);
    matches = sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    return matches;
}

static int stored_roles(tarn_store *store, const char *repo) {
    sqlite3_stmt *query = NULL;
    int count = 0;
    if (sqlite3_prepare_v2(tarn_store_database(store), "SELECT count(*) FROM branch_read WHERE repo = ?", -1, &query,
                           NULL) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    if (sqlite3_step(query) == SQLITE_ROW) {
        count = sqlite3_column_int(query, 0);
    }
    sqlite3_finalize(query);
    return count;
}

static int has_moved(tarn_store *store, const char *root, const known_repo *known, tarn_branch_mode mode) {
    char *checkout = path_join(root, known->location);
    tarn_branch_choices choices;
    size_t index;
    int moved;
    if (tarn_branches_choose(checkout, mode, 0, &choices) != 0) {
        free(checkout);
        return 0;
    }
    moved = stored_roles(store, known->repo) != (int)choices.count;
    for (index = 0; !moved && index < choices.count; index++) {
        moved = !commit_matches(store, known->repo, &choices.items[index]);
    }
    moved = moved || tarn_index_time_changed(store, known->repo, checkout);
    tarn_branch_choices_free(&choices);
    free(checkout);
    return moved;
}

static int in_scope(const tarn_scope *scope, const char *repo) {
    return scope->repos.count == 0 || string_list_contains(&scope->repos, repo);
}

int tarn_freshen(tarn_store *store, const tarn_scope *scope, const tarn_index_options *options,
                 tarn_index_summary *summary) {
    char *root = tarn_store_meta(store, "root");
    known_repo *repos;
    size_t count;
    size_t index;
    memset(summary, 0, sizeof *summary);
    if (root == NULL) {
        return -1;
    }
    list_known_repos(store, &repos, &count);
    for (index = 0; index < count; index++) {
        if (in_scope(scope, repos[index].repo) && has_moved(store, root, &repos[index], options->branches)) {
            tarn_index_known_repo(store, root, repos[index].repo, options, summary);
        }
        free(repos[index].repo);
        free(repos[index].location);
    }
    free(repos);
    free(root);
    return 0;
}
