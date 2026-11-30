#include "indexer.h"

#include "git_batch.h"
#include "git_log.h"
#include "memory.h"
#include "path.h"
#include "schema.h"
#include "text.h"
#include "written.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    char *path;
    char *blob;
} stored_file;

typedef struct {
    stored_file *items;
    size_t count;
} stored_files;

/** What one repo's read shares: where it is, which role is being read, and the files of that role to (re)read. */
typedef struct {
    tarn_store *store;
    const tarn_index_options *options;
    tarn_index_summary *summary;
    const char *repo;
    const char *checkout;
    const tarn_branch_choice *choice;
    const git_tree_entry **changed;
    size_t changed_count;
} repo_read;

const char *tarn_node_key(const tarn_layout_node *node) {
    return node->path[0] != '\0' ? node->path : node->name;
}

static sqlite3_stmt *prepare(tarn_store *store, const char *sql) {
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(tarn_store_database(store), sql, -1, &statement, NULL) != SQLITE_OK) {
        return NULL;
    }
    return statement;
}

static int finish(sqlite3_stmt *statement) {
    int done = statement != NULL && sqlite3_step(statement) == SQLITE_DONE;
    sqlite3_finalize(statement);
    return done ? 0 : -1;
}

static void bind_text(sqlite3_stmt *statement, int position, const char *text) {
    if (statement != NULL) {
        sqlite3_bind_text(statement, position, text, -1, SQLITE_TRANSIENT);
    }
}

static void bind_number(sqlite3_stmt *statement, int position, long long number) {
    if (statement != NULL) {
        sqlite3_bind_int64(statement, position, number);
    }
}

/** Under `vendor/` nothing is indexed, at any depth (spec 6.3). */
static int is_vendored(const char *path) {
    return text_starts_with(path, "vendor/") || strstr(path, "/vendor/") != NULL;
}

static int is_indexed_file(const char *path) {
    const char *name = path_base_name(path);
    size_t length = strlen(name);
    int markdown = length > 3 && text_equal_ignoring_case(name + length - 3, ".md");
    return !is_vendored(path) && ((markdown && tarn_written_reads(path)) || strcmp(name, "VERSION") == 0);
}

static int compare_stored(const void *left, const void *right) {
    return strcmp(((const stored_file *)left)->path, ((const stored_file *)right)->path);
}

static void load_stored_files(tarn_store *store, const char *repo, const char *role, stored_files *files) {
    sqlite3_stmt *query = prepare(store, "SELECT path, blob FROM file WHERE repo = ? AND role = ?");
    files->items = NULL;
    files->count = 0;
    bind_text(query, 1, repo);
    bind_text(query, 2, role);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        files->items = memory_resize(files->items, (files->count + 1) * sizeof *files->items);
        files->items[files->count].path = memory_copy_string((const char *)sqlite3_column_text(query, 0));
        files->items[files->count].blob = memory_copy_string((const char *)sqlite3_column_text(query, 1));
        files->count++;
    }
    sqlite3_finalize(query);
    if (files->count > 1) {
        qsort(files->items, files->count, sizeof *files->items, compare_stored);
    }
}

static void free_stored_files(stored_files *files) {
    size_t index;
    for (index = 0; index < files->count; index++) {
        free(files->items[index].path);
        free(files->items[index].blob);
    }
    free(files->items);
}

static const stored_file *find_stored(const stored_files *files, const char *path) {
    stored_file key;
    key.path = (char *)path;
    key.blob = NULL;
    return files->count == 0 ? NULL : bsearch(&key, files->items, files->count, sizeof key, compare_stored);
}

static const git_tree_entry *find_in_tree(const git_tree *tree, const char *path) {
    size_t index;
    for (index = 0; index < tree->count; index++) {
        if (strcmp(tree->items[index].path, path) == 0) {
            return &tree->items[index];
        }
    }
    return NULL;
}

static char *first_line_of(const char *content, size_t length) {
    size_t end = 0;
    if (length >= 3 && (unsigned char)content[0] == 0xEF && (unsigned char)content[1] == 0xBB &&
        (unsigned char)content[2] == 0xBF) {
        content += 3;
        length -= 3;
    }
    while (end < length && content[end] != '\n' && content[end] != '\r') {
        end++;
    }
    return memory_copy_bytes(content, end);
}

static void store_file_row(repo_read *read, const git_tree_entry *entry, const char *content, size_t length) {
    sqlite3_stmt *statement = prepare(read->store, "INSERT OR REPLACE INTO file(repo, role, path, blob, tarn_kind, "
                                                   "first_line, purpose) VALUES (?, ?, ?, ?, ?, ?, ?)");
    char *first_line = first_line_of(content, length);
    int reads = tarn_written_reads(entry->path);
    char *purpose = strcmp(path_base_name(entry->path), "README.md") == 0 ? tarn_written_purpose(content, length) : NULL;
    bind_text(statement, 1, read->repo);
    bind_text(statement, 2, read->choice->role);
    bind_text(statement, 3, entry->path);
    bind_text(statement, 4, entry->blob);
    bind_text(statement, 5, reads ? tarn_written_kind(entry->path) : NULL);
    bind_text(statement, 6, first_line);
    bind_text(statement, 7, purpose);
    finish(statement);
    free(purpose);
    free(first_line);
}

static void index_written(repo_read *read, const git_tree_entry *entry, const char *content, size_t length) {
    tarn_written_source source;
    source.repo = read->repo;
    source.role = read->choice->role;
    source.path = entry->path;
    source.content = content;
    source.length = length;
    tarn_written_index(read->store, &source);
}

static void read_blob(void *context, const char *blob, const char *content, size_t length) {
    repo_read *read = context;
    size_t index;
    read->summary->blobs_read++;
    for (index = 0; index < read->changed_count; index++) {
        const git_tree_entry *entry = read->changed[index];
        if (strcmp(entry->blob, blob) == 0) {
            store_file_row(read, entry, content, length);
            index_written(read, entry, content, length);
        }
    }
}

static void forget_files_gone(repo_read *read, const stored_files *stored, const git_tree *tree) {
    size_t index;
    for (index = 0; index < stored->count; index++) {
        const git_tree_entry *entry = find_in_tree(tree, stored->items[index].path);
        if (entry == NULL || !is_indexed_file(entry->path) || strcmp(entry->blob, stored->items[index].blob) != 0) {
            tarn_store_file_forget(read->store, read->repo, read->choice->role, stored->items[index].path);
        }
    }
}

static void collect_changed(repo_read *read, const stored_files *stored, const git_tree *tree, string_list *blobs) {
    size_t index;
    read->changed = memory_allocate((tree->count + 1) * sizeof *read->changed);
    read->changed_count = 0;
    for (index = 0; index < tree->count; index++) {
        const git_tree_entry *entry = &tree->items[index];
        const stored_file *known = find_stored(stored, entry->path);
        if (!is_indexed_file(entry->path) || (known != NULL && strcmp(known->blob, entry->blob) == 0)) {
            continue;
        }
        read->changed[read->changed_count++] = entry;
        if (!string_list_contains(blobs, entry->blob)) {
            string_list_push(blobs, entry->blob);
        }
    }
}

static int read_changed_files(repo_read *read, const git_tree *tree) {
    stored_files stored;
    string_list blobs;
    char *input_path = path_join(read->options->work_folder, "batch-input");
    int result;
    string_list_init(&blobs);
    load_stored_files(read->store, read->repo, read->choice->role, &stored);
    forget_files_gone(read, &stored, tree);
    collect_changed(read, &stored, tree, &blobs);
    result = git_blobs_read(read->checkout, &blobs, input_path, read_blob, read);
    free(read->changed);
    read->changed = NULL;
    string_list_free(&blobs);
    free_stored_files(&stored);
    free(input_path);
    return result;
}

static int store_branch_read(tarn_store *store, const char *repo, const tarn_branch_choice *choice) {
    sqlite3_stmt *statement =
        prepare(store, "INSERT OR REPLACE INTO branch_read(repo, role, branch, ref, commit_id, source, ahead, "
                       "fetched_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
    bind_text(statement, 1, repo);
    bind_text(statement, 2, choice->role);
    bind_text(statement, 3, choice->branch);
    bind_text(statement, 4, choice->ref);
    bind_text(statement, 5, choice->commit);
    bind_text(statement, 6, choice->source);
    bind_number(statement, 7, choice->ahead);
    bind_number(statement, 8, choice->fetched_at);
    return finish(statement);
}

/** The commit a role was last read at, as a new string, or NULL when it never was. */
static char *stored_commit(tarn_store *store, const char *repo, const char *role) {
    sqlite3_stmt *query = prepare(store, "SELECT commit_id FROM branch_read WHERE repo = ? AND role = ?");
    char *commit = NULL;
    bind_text(query, 1, repo);
    bind_text(query, 2, role);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW && sqlite3_column_text(query, 0) != NULL) {
        commit = memory_copy_string((const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
    return commit;
}

static int stored_role_count(tarn_store *store, const char *repo) {
    sqlite3_stmt *query = prepare(store, "SELECT count(*) FROM branch_read WHERE repo = ?");
    int count = 0;
    bind_text(query, 1, repo);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        count = sqlite3_column_int(query, 0);
    }
    sqlite3_finalize(query);
    return count;
}

static int role_is_current(tarn_store *store, const char *repo, const tarn_branch_choice *choice) {
    char *commit = stored_commit(store, repo, choice->role);
    int current = commit != NULL && strcmp(commit, choice->commit) == 0;
    free(commit);
    return current;
}

static int refs_moved(tarn_store *store, const char *repo, const tarn_branch_choices *choices) {
    size_t index;
    if (stored_role_count(store, repo) != (int)choices->count) {
        return 1;
    }
    for (index = 0; index < choices->count; index++) {
        if (!role_is_current(store, repo, &choices->items[index])) {
            return 1;
        }
    }
    return 0;
}

static void forget_role(tarn_store *store, const char *repo, const char *role) {
    char *statement = sqlite3_mprintf("DELETE FROM branch_read WHERE repo = %Q AND role = %Q", repo, role);
    size_t index;
    tarn_store_execute(store, statement);
    sqlite3_free(statement);
    for (index = 0; tarn_file_tables[index] != NULL; index++) {
        statement = sqlite3_mprintf("DELETE FROM \"%w\" WHERE repo = %Q AND role = %Q", tarn_file_tables[index], repo,
                                    role);
        tarn_store_execute(store, statement);
        sqlite3_free(statement);
    }
}

static void forget_roles_gone(tarn_store *store, const char *repo, const tarn_branch_choices *choices) {
    static const char *const roles[] = {TARN_ROLE_DEVELOPMENT, TARN_ROLE_DEFAULT};
    size_t role;
    for (role = 0; role < sizeof roles / sizeof roles[0]; role++) {
        size_t index;
        int chosen = 0;
        for (index = 0; index < choices->count; index++) {
            chosen |= strcmp(choices->items[index].role, roles[role]) == 0;
        }
        if (!chosen) {
            forget_role(store, repo, roles[role]);
        }
    }
}

static int read_role(repo_read *read) {
    git_tree tree;
    int result;
    if (role_is_current(read->store, read->repo, read->choice)) {
        return store_branch_read(read->store, read->repo, read->choice);
    }
    if (git_tree_read(read->checkout, read->choice->commit, &tree) != 0) {
        return -1;
    }
    result = read_changed_files(read, &tree);
    git_tree_free(&tree);
    return result == 0 ? store_branch_read(read->store, read->repo, read->choice) : -1;
}

/** Reads every role whose ref moved; returns 0, or -1 when git failed for one. */
static int read_branches(tarn_store *store, const char *repo, const char *checkout, const tarn_index_options *options,
                         tarn_index_summary *summary) {
    tarn_branch_choices choices;
    repo_read read;
    size_t index;
    int result = 0;
    if (tarn_branches_choose(checkout, options->branches, 1, &choices) != 0) {
        return -1;
    }
    read.store = store;
    read.options = options;
    read.summary = summary;
    read.repo = repo;
    read.checkout = checkout;
    read.changed = NULL;
    read.changed_count = 0;
    forget_roles_gone(store, repo, &choices);
    for (index = 0; index < choices.count && result == 0; index++) {
        read.choice = &choices.items[index];
        result = read_role(&read);
    }
    tarn_branch_choices_free(&choices);
    return result;
}

static int branches_unchanged(tarn_store *store, const char *repo, const char *checkout,
                              const tarn_index_options *options) {
    tarn_branch_choices choices;
    int unchanged;
    if (tarn_branches_choose(checkout, options->branches, 0, &choices) != 0) {
        return 0;
    }
    unchanged = !refs_moved(store, repo, &choices);
    tarn_branch_choices_free(&choices);
    return unchanged;
}

/** The version a repo follows, from the first line of `docs/VERSION` or a root `VERSION` reading `tarn <n>`. */
static void update_follows_and_dirty(tarn_store *store, const char *repo, const char *checkout) {
    sqlite3_stmt *statement = prepare(
        store, "UPDATE repo SET dirty = ?2, indexed_at = ?3, follows_tarn = (SELECT substr(first_line, 6) FROM file "
               "WHERE file.repo = ?1 AND path IN ('docs/VERSION', 'VERSION') AND first_line GLOB 'tarn [0-9]*' "
               "AND first_line NOT GLOB 'tarn *[^0-9]*' ORDER BY role = 'development' DESC, path = 'docs/VERSION' "
               "DESC LIMIT 1), purpose = (SELECT purpose FROM file WHERE file.repo = ?1 AND (path = 'docs/README.md' "
               "OR (path = 'README.md' AND EXISTS (SELECT 1 FROM file AS version WHERE version.repo = ?1 AND "
               "version.role = file.role AND version.path = 'VERSION' AND version.first_line GLOB 'tarn [0-9]*'))) "
               "ORDER BY role = 'development' DESC, path = 'docs/README.md' DESC LIMIT 1) WHERE key = ?1");
    int dirty = git_is_dirty(checkout);
    bind_text(statement, 1, repo);
    bind_number(statement, 2, dirty > 0);
    bind_number(statement, 3, (long long)time(NULL));
    finish(statement);
}

static int read_repo(tarn_store *store, const char *repo, const char *checkout, const tarn_index_options *options,
                     tarn_index_summary *summary) {
    if (options->fetch) {
        git_fetch(checkout);
    }
    if (branches_unchanged(store, repo, checkout, options)) {
        summary->repos_unchanged++;
        update_follows_and_dirty(store, repo, checkout);
        return 0;
    }
    if (read_branches(store, repo, checkout, options, summary) != 0) {
        summary->repos_failed++;
        return -1;
    }
    summary->repos_read++;
    update_follows_and_dirty(store, repo, checkout);
    return 0;
}

static const char *owner_key(const tarn_layout *layout, size_t index) {
    return index == LAYOUT_NO_PARENT ? NULL : tarn_node_key(&layout->nodes[index]);
}

static int store_repo_row(tarn_store *store, const tarn_layout *layout, const tarn_layout_node *node) {
    const tarn_remote *remote = tarn_remotes_primary(&node->remotes);
    sqlite3_stmt *statement =
        prepare(store, "INSERT INTO repo(key, name, org, parent, host, account, remote_url, account_differs) "
                       "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8) ON CONFLICT(key) DO UPDATE SET name = ?2, org = ?3, "
                       "parent = ?4, host = ?5, account = ?6, remote_url = ?7, account_differs = ?8");
    bind_text(statement, 1, tarn_node_key(node));
    bind_text(statement, 2, node->name);
    bind_text(statement, 3, owner_key(layout, node->owner));
    bind_text(statement, 4, owner_key(layout, node->parent));
    bind_text(statement, 5, remote != NULL ? remote->host : NULL);
    bind_text(statement, 6, remote != NULL ? remote->account : NULL);
    bind_text(statement, 7, remote != NULL ? remote->url : NULL);
    bind_text(statement, 8, node->account_differs);
    return finish(statement);
}

static int store_locations(tarn_store *store, const tarn_layout_node *node) {
    char *statement = sqlite3_mprintf("DELETE FROM location WHERE repo = %Q", tarn_node_key(node));
    size_t index;
    int result = tarn_store_execute(store, statement);
    sqlite3_free(statement);
    for (index = 0; result == 0 && index < node->locations.count; index++) {
        statement = sqlite3_mprintf("INSERT INTO location(repo, path) VALUES (%Q, %Q)", tarn_node_key(node),
                                    node->locations.items[index]);
        result = tarn_store_execute(store, statement);
        sqlite3_free(statement);
    }
    return result;
}

static int store_orgs(tarn_store *store, const tarn_layout *layout) {
    size_t index;
    int result = tarn_store_execute(store, "BEGIN IMMEDIATE") == 0 && tarn_store_execute(store, "DELETE FROM org") == 0
                     ? 0
                     : -1;
    for (index = 0; result == 0 && index < layout->count; index++) {
        const tarn_layout_node *node = &layout->nodes[index];
        sqlite3_stmt *statement;
        if (node->kind == LAYOUT_REPO) {
            continue;
        }
        statement = prepare(store, "INSERT INTO org(key, name, kind, reason, parent) VALUES (?, ?, ?, ?, ?)");
        bind_text(statement, 1, tarn_node_key(node));
        bind_text(statement, 2, node->name);
        bind_text(statement, 3, tarn_layout_kind_name(node->kind));
        bind_text(statement, 4, tarn_layout_reason_name(node->reason));
        bind_text(statement, 5, owner_key(layout, node->parent));
        result = finish(statement);
    }
    if (result == 0) {
        return tarn_store_execute(store, "COMMIT");
    }
    tarn_store_execute(store, "ROLLBACK");
    return -1;
}

static int index_layout_repo(tarn_store *store, const tarn_layout *layout, const tarn_layout_node *node,
                             const tarn_index_options *options, tarn_index_summary *summary) {
    const char *repo = tarn_node_key(node);
    char *checkout = path_join(layout->root, node->path);
    int stored;
    if (tarn_store_repo_begin(store, repo) != 0) {
        free(checkout);
        return -1;
    }
    stored = store_repo_row(store, layout, node) == 0 && store_locations(store, node) == 0 &&
             read_repo(store, repo, checkout, options, summary) == 0;
    free(checkout);
    if (stored) {
        return tarn_store_repo_commit(store);
    }
    tarn_store_repo_abandon(store);
    return 0;
}

static int layout_holds(const tarn_layout *layout, const char *repo) {
    size_t index;
    for (index = 0; index < layout->count; index++) {
        if (layout->nodes[index].kind == LAYOUT_REPO && strcmp(tarn_node_key(&layout->nodes[index]), repo) == 0) {
            return 1;
        }
    }
    return 0;
}

static void forget_repos_gone(tarn_store *store, const tarn_layout *layout) {
    sqlite3_stmt *query = prepare(store, "SELECT key FROM repo");
    string_list gone;
    size_t index;
    string_list_init(&gone);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *repo = (const char *)sqlite3_column_text(query, 0);
        if (!layout_holds(layout, repo)) {
            string_list_push(&gone, repo);
        }
    }
    sqlite3_finalize(query);
    for (index = 0; index < gone.count; index++) {
        if (tarn_store_repo_begin(store, gone.items[index]) == 0) {
            tarn_store_repo_forget(store, gone.items[index]);
            tarn_store_repo_commit(store);
        }
    }
    string_list_free(&gone);
}

int tarn_index_root(tarn_store *store, const tarn_layout *layout, const tarn_index_options *options,
                    tarn_index_summary *summary) {
    size_t index;
    memset(summary, 0, sizeof *summary);
    if (store_orgs(store, layout) != 0 || tarn_store_set_meta(store, "root", layout->root) != 0) {
        return -1;
    }
    if (options->only_repo == NULL) {
        forget_repos_gone(store, layout);
    }
    for (index = 0; index < layout->count; index++) {
        if (layout->nodes[index].kind == LAYOUT_REPO &&
            (options->only_repo == NULL || strcmp(tarn_node_key(&layout->nodes[index]), options->only_repo) == 0) &&
            index_layout_repo(store, layout, &layout->nodes[index], options, summary) != 0) {
            return -1;
        }
    }
    return 0;
}

static char *stored_location(tarn_store *store, const char *repo) {
    sqlite3_stmt *query = prepare(store, "SELECT path FROM location WHERE repo = ? ORDER BY path LIMIT 1");
    char *location = NULL;
    bind_text(query, 1, repo);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        location = memory_copy_string((const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
    return location;
}

int tarn_index_known_repo(tarn_store *store, const char *root, const char *repo, const tarn_index_options *options,
                          tarn_index_summary *summary) {
    char *location = stored_location(store, repo);
    char *checkout;
    int result;
    if (location == NULL) {
        return -1;
    }
    checkout = path_join(root, location);
    result = tarn_store_repo_begin(store, repo) == 0 ? read_repo(store, repo, checkout, options, summary) : -1;
    if (result == 0) {
        result = tarn_store_repo_commit(store);
    } else {
        tarn_store_repo_abandon(store);
    }
    free(checkout);
    free(location);
    return result;
}
