#include "indexer.h"

#include "emit.h"
#include "extractor.h"
#include "git_batch.h"
#include "git_folder.h"
#include "git_log.h"
#include "languages.h"
#include "memory.h"
#include "path.h"
#include "schema.h"
#include "text.h"
#include "written.h"

#include <stdio.h>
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
    tarn_emit *emit;
    const git_tree *tree;
    /** The objects of the role being read that git could not read. */
    string_list unreadable;
    /** The globs `tarn index --exclude` remembered, matched against `<repo>/<path>`. */
    string_list excludes;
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

static int is_claimed(const char *path) {
    size_t index;
    for (index = 0; index < tarn_extractor_count; index++) {
        if (tarn_extractors[index]->claims(path)) {
            return 1;
        }
    }
    return 0;
}

static int is_indexed_file(const char *path) {
    const char *name = path_base_name(path);
    return !is_vendored(path) && (tarn_written_reads(path) || strcmp(name, "VERSION") == 0 || is_claimed(path));
}

static int is_excluded(const repo_read *read, const char *path) {
    char *name = sqlite3_mprintf("%s/%s", read->repo, path);
    size_t index;
    int excluded = 0;
    for (index = 0; !excluded && index < read->excludes.count; index++) {
        excluded = sqlite3_strglob(read->excludes.items[index], name) == 0;
    }
    sqlite3_free(name);
    return excluded;
}

static int is_indexed_entry(const repo_read *read, const git_tree_entry *entry) {
    return !entry->gitlink && is_indexed_file(entry->path) && !is_excluded(read, entry->path);
}

static int tree_tracks_folder(const void *opaque, const char *folder) {
    const git_tree *tree = opaque;
    size_t length = strlen(folder);
    size_t index;
    for (index = 0; index < tree->count; index++) {
        const char *path = tree->items[index].path;
        if (strncmp(path, folder, length) == 0 && path[length] == '/') {
            return 1;
        }
    }
    return 0;
}

static const char *tree_gitlink(const void *opaque, const char *path) {
    const git_tree *tree = opaque;
    size_t index;
    for (index = 0; index < tree->count; index++) {
        if (tree->items[index].gitlink && strcmp(tree->items[index].path, path) == 0) {
            return tree->items[index].object;
        }
    }
    return NULL;
}

static unsigned long long digest_text(unsigned long long hash, const char *text) {
    for (; *text != '\0'; text++) {
        hash ^= (unsigned char)*text;
        hash *= 1099511628211ULL;
    }
    return hash;
}

/** Three FNV-1a runs from different offsets, together as wide as a blob id, so a key reads like one. */
typedef struct {
    unsigned long long parts[3];
} tree_digest;

static void digest_start(tree_digest *digest) {
    digest->parts[0] = 1469598103934665603ULL;
    digest->parts[1] = 1099511628211ULL + 1;
    digest->parts[2] = 14695981039346656037ULL + 2;
}

static void digest_add(tree_digest *digest, const char *text) {
    size_t part;
    for (part = 0; part < 3; part++) {
        digest->parts[part] = digest_text(digest_text(digest->parts[part], text), "\n");
    }
}

static void digest_write(const tree_digest *digest, char *out, size_t size) {
    snprintf(out, size, "%016llx%016llx%08llx", digest->parts[0], digest->parts[1], digest->parts[2] & 0xffffffffULL);
}

/** Every folder the tree holds a file under, each once: entries of one folder are adjacent in git's order. */
static void digest_folders(const git_tree *tree, char *out, size_t size) {
    tree_digest digest;
    size_t index;
    digest_start(&digest);
    for (index = 0; index < tree->count; index++) {
        const char *path = tree->items[index].path;
        const char *previous = index > 0 ? tree->items[index - 1].path : "";
        const char *slash;
        for (slash = strchr(path, '/'); slash != NULL; slash = strchr(slash + 1, '/')) {
            size_t length = (size_t)(slash - path);
            if (strncmp(previous, path, length) != 0 || previous[length] != '/') {
                char *folder = memory_copy_bytes(path, length);
                digest_add(&digest, folder);
                free(folder);
            }
        }
    }
    digest_write(&digest, out, size);
}

static void digest_gitlinks(const git_tree *tree, char *out, size_t size) {
    tree_digest digest;
    size_t index;
    digest_start(&digest);
    for (index = 0; index < tree->count; index++) {
        if (tree->items[index].gitlink) {
            digest_add(&digest, tree->items[index].path);
            digest_add(&digest, tree->items[index].object);
        }
    }
    digest_write(&digest, out, size);
}

static unsigned tree_reads_of(const char *path) {
    unsigned reads = 0;
    size_t index;
    for (index = 0; index < tarn_extractor_count; index++) {
        if (tarn_extractors[index]->claims(path)) {
            reads |= tarn_extractors[index]->tree_reads;
        }
    }
    return reads;
}

/**
 * Keys each file an extractor reading the tree claims by its blob and the part of the tree it declares, so the same
 * blob read beside another tree, on another branch or after a commit that moved only folders or gitlinks, is read
 * again rather than given facts that hold for a tree it is not in.
 */
static void key_tree_readers(git_tree *tree) {
    char folders[GIT_COMMIT_LENGTH + 1];
    char gitlinks[GIT_COMMIT_LENGTH + 1];
    size_t index;
    digest_folders(tree, folders, sizeof folders);
    digest_gitlinks(tree, gitlinks, sizeof gitlinks);
    for (index = 0; index < tree->count; index++) {
        git_tree_entry *entry = &tree->items[index];
        unsigned reads = entry->gitlink ? 0 : tree_reads_of(entry->path);
        tree_digest digest;
        if (reads == 0) {
            continue;
        }
        digest_start(&digest);
        digest_add(&digest, entry->object);
        digest_add(&digest, (reads & TARN_READS_FOLDERS) ? folders : "");
        digest_add(&digest, (reads & TARN_READS_GITLINKS) ? gitlinks : "");
        digest_write(&digest, entry->blob, sizeof entry->blob);
    }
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
    source.blob = entry->blob;
    source.path = entry->path;
    source.content = content;
    source.length = length;
    tarn_written_index(read->store, &source);
}

static void run_extractors(repo_read *read, const git_tree_entry *entry, const char *content, size_t length) {
    tarn_source source;
    size_t index;
    source.repo = read->repo;
    source.path = entry->path;
    source.content = content;
    source.length = length;
    source.tree = read->tree;
    for (index = 0; index < tarn_extractor_count; index++) {
        const tarn_extractor *extractor = tarn_extractors[index];
        if (!extractor->claims(entry->path)) {
            continue;
        }
        source.tracks_folder = (extractor->tree_reads & TARN_READS_FOLDERS) ? tree_tracks_folder : NULL;
        source.gitlink = (extractor->tree_reads & TARN_READS_GITLINKS) ? tree_gitlink : NULL;
        tarn_emit_begin(read->emit, read->repo, entry->path, entry->blob, extractor->name);
        extractor->extract(&source, read->emit);
        read->summary->unread[index] += tarn_emit_unread_count(read->emit);
    }
}

static void read_blob(void *context, const char *blob, const char *content, size_t length) {
    repo_read *read = context;
    size_t index;
    read->summary->blobs_read++;
    for (index = 0; index < read->changed_count; index++) {
        const git_tree_entry *entry = read->changed[index];
        if (strcmp(entry->object, blob) == 0) {
            store_file_row(read, entry, content, length);
            index_written(read, entry, content, length);
            run_extractors(read, entry, content, length);
        }
    }
}

static void forget_files_gone(repo_read *read, const stored_files *stored, const git_tree *tree) {
    size_t index;
    for (index = 0; index < stored->count; index++) {
        const git_tree_entry *entry = find_in_tree(tree, stored->items[index].path);
        if (entry == NULL || !is_indexed_entry(read, entry) || strcmp(entry->blob, stored->items[index].blob) != 0) {
            tarn_store_file_forget(read->store, read->repo, read->choice->role, stored->items[index].path);
        }
    }
}

/** Points this role at content another role already read from the same path and blob; nothing is read again. */
static void share_file_row(repo_read *read, const git_tree_entry *entry) {
    sqlite3_stmt *statement =
        prepare(read->store, "INSERT OR REPLACE INTO file(repo, role, path, blob, tarn_kind, first_line, purpose) "
                             "SELECT repo, ?2, path, blob, tarn_kind, first_line, purpose FROM file WHERE repo = ?1 AND "
                             "path = ?3 AND blob = ?4 LIMIT 1");
    bind_text(statement, 1, read->repo);
    bind_text(statement, 2, read->choice->role);
    bind_text(statement, 3, entry->path);
    bind_text(statement, 4, entry->blob);
    finish(statement);
}

static void collect_changed(repo_read *read, const stored_files *stored, const git_tree *tree, string_list *blobs) {
    size_t index;
    read->changed = memory_allocate((tree->count + 1) * sizeof *read->changed);
    read->changed_count = 0;
    for (index = 0; index < tree->count; index++) {
        const git_tree_entry *entry = &tree->items[index];
        const stored_file *known = find_stored(stored, entry->path);
        if (!is_indexed_entry(read, entry) || (known != NULL && strcmp(known->blob, entry->blob) == 0)) {
            continue;
        }
        if (tarn_store_content_shared(read->store, read->repo, entry->path, entry->blob)) {
            share_file_row(read, entry);
            continue;
        }
        read->changed[read->changed_count++] = entry;
        if (!string_list_contains(blobs, entry->object)) {
            string_list_push(blobs, entry->object);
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
    read->emit = tarn_emit_open(read->store);
    result = git_blobs_read(read->checkout, &blobs, input_path, read_blob, read, &read->unreadable);
    tarn_emit_close(read->emit);
    read->emit = NULL;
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
    char *statement = sqlite3_mprintf("DELETE FROM branch_read WHERE repo = %Q AND role = %Q; DELETE FROM file WHERE "
                                      "repo = %Q AND role = %Q; DELETE FROM unreadable WHERE repo = %Q AND role = %Q; "
                                      "DELETE FROM language WHERE repo = %Q AND role = %Q",
                                      repo, role, repo, role, repo, role, repo, role);
    tarn_store_execute(store, statement);
    sqlite3_free(statement);
    tarn_store_content_collect(store, repo);
}

/** Forgets each role the choices no longer hold; a role that was never read costs nothing. */
static void forget_roles_gone(tarn_store *store, const char *repo, const tarn_branch_choices *choices) {
    static const char *const roles[] = {TARN_ROLE_DEVELOPMENT, TARN_ROLE_DEFAULT};
    size_t role;
    for (role = 0; role < sizeof roles / sizeof roles[0]; role++) {
        size_t index;
        int chosen = 0;
        char *commit;
        for (index = 0; index < choices->count; index++) {
            chosen |= strcmp(choices->items[index].role, roles[role]) == 0;
        }
        commit = chosen ? NULL : stored_commit(store, repo, roles[role]);
        if (commit != NULL) {
            forget_role(store, repo, roles[role]);
        }
        free(commit);
    }
}

/** Replaces the role's list of objects git could not read with the one this read found. */
static int store_unreadable(repo_read *read) {
    char *forget = sqlite3_mprintf("DELETE FROM unreadable WHERE repo = %Q AND role = %Q", read->repo,
                                   read->choice->role);
    size_t index;
    int result = tarn_store_execute(read->store, forget);
    sqlite3_free(forget);
    for (index = 0; result == 0 && index < read->unreadable.count; index++) {
        sqlite3_stmt *statement = prepare(read->store, "INSERT OR IGNORE INTO unreadable(repo, role, object) VALUES "
                                                       "(?, ?, ?)");
        bind_text(statement, 1, read->repo);
        bind_text(statement, 2, read->choice->role);
        bind_text(statement, 3, read->unreadable.items[index]);
        result = finish(statement);
    }
    return result;
}

/**
 * Replaces the role's count of code files per language, every tracked file outside `vendor/` counted, read or not, so
 * an answer can name the languages it does not extract.
 */
static int store_languages(repo_read *read, const git_tree *tree) {
    char *forget = sqlite3_mprintf("DELETE FROM language WHERE repo = %Q AND role = %Q", read->repo, read->choice->role);
    sqlite3_stmt *statement;
    size_t index;
    int result = tarn_store_execute(read->store, forget);
    sqlite3_free(forget);
    statement = prepare(read->store, "INSERT INTO language(repo, role, language, files) VALUES (?1, ?2, ?3, 1) ON "
                                     "CONFLICT(repo, role, language) DO UPDATE SET files = files + 1");
    for (index = 0; result == 0 && statement != NULL && index < tree->count; index++) {
        const git_tree_entry *entry = &tree->items[index];
        const char *language = entry->gitlink || is_vendored(entry->path) ? NULL : tarn_language_of(entry->path);
        if (language != NULL) {
            sqlite3_reset(statement);
            bind_text(statement, 1, read->repo);
            bind_text(statement, 2, read->choice->role);
            bind_text(statement, 3, language);
            result = sqlite3_step(statement) == SQLITE_DONE ? 0 : -1;
        }
    }
    sqlite3_finalize(statement);
    return statement != NULL ? result : -1;
}

static int read_role(repo_read *read) {
    git_tree tree;
    size_t index;
    int result;
    if (role_is_current(read->store, read->repo, read->choice)) {
        return store_branch_read(read->store, read->repo, read->choice);
    }
    if (git_tree_read(read->checkout, read->choice->commit, &tree) != 0) {
        git_tree_free(&tree);
        return -1;
    }
    key_tree_readers(&tree);
    tarn_index_excludes(read->store, &read->excludes);
    string_list_init(&read->unreadable);
    for (index = 0; index < tree.unreadable.count; index++) {
        string_list_push(&read->unreadable, tree.unreadable.items[index]);
    }
    read->tree = &tree;
    result = read_changed_files(read, &tree);
    read->tree = NULL;
    if (result == 0) {
        result = store_languages(read, &tree);
    }
    git_tree_free(&tree);
    if (result == 0) {
        result = store_unreadable(read);
    }
    string_list_free(&read->unreadable);
    string_list_free(&read->excludes);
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
    read.emit = NULL;
    read.tree = NULL;
    forget_roles_gone(store, repo, &choices);
    for (index = 0; index < choices.count && result == 0; index++) {
        read.choice = &choices.items[index];
        result = read_role(&read);
    }
    tarn_branch_choices_free(&choices);
    return result;
}

/** Each role's fetch time as read now: a fetch that moved no ref still makes the answer's fetch time current. */
static void refresh_fetch_times(tarn_store *store, const char *repo, const tarn_branch_choices *choices) {
    size_t index;
    for (index = 0; index < choices->count; index++) {
        sqlite3_stmt *statement = prepare(store, "UPDATE branch_read SET fetched_at = ? WHERE repo = ? AND role = ?");
        bind_number(statement, 1, choices->items[index].fetched_at);
        bind_text(statement, 2, repo);
        bind_text(statement, 3, choices->items[index].role);
        finish(statement);
    }
}

static long long stored_index_time(tarn_store *store, const char *repo) {
    sqlite3_stmt *query = prepare(store, "SELECT index_time FROM repo WHERE key = ?");
    long long seconds = -1;
    bind_text(query, 1, repo);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW && sqlite3_column_type(query, 0) != SQLITE_NULL) {
        seconds = sqlite3_column_int64(query, 0);
    }
    sqlite3_finalize(query);
    return seconds;
}

int tarn_index_time_changed(tarn_store *store, const char *repo, const char *checkout) {
    return stored_index_time(store, repo) != git_index_time(checkout);
}

/**
 * Asks git whether the tree is dirty and how far each local branch is ahead, then remembers the index file's time
 * as it stands after the status, which may itself rewrite the index.
 */
static void refresh_working_state(tarn_store *store, const char *repo, const char *checkout,
                                  const tarn_index_options *options) {
    tarn_branch_choices choices;
    sqlite3_stmt *statement = prepare(store, "UPDATE repo SET dirty = ?2 WHERE key = ?1");
    size_t index;
    int dirty = git_is_dirty(checkout);
    bind_text(statement, 1, repo);
    bind_number(statement, 2, dirty > 0);
    finish(statement);
    if (tarn_branches_choose(checkout, options->branches, 1, &choices) == 0) {
        for (index = 0; index < choices.count; index++) {
            statement = prepare(store, "UPDATE branch_read SET ahead = ? WHERE repo = ? AND role = ?");
            bind_number(statement, 1, choices.items[index].ahead);
            bind_text(statement, 2, repo);
            bind_text(statement, 3, choices.items[index].role);
            finish(statement);
        }
        tarn_branch_choices_free(&choices);
    }
    statement = prepare(store, "UPDATE repo SET index_time = ?2 WHERE key = ?1");
    bind_text(statement, 1, repo);
    bind_number(statement, 2, git_index_time(checkout));
    finish(statement);
}

/** Each role and the commit it would be read at, so a read that failed is tried again only once one of them moves. */
static char *refs_signature(const tarn_branch_choices *choices) {
    char *signature = memory_copy_string("");
    size_t index;
    for (index = 0; index < choices->count; index++) {
        char *longer = sqlite3_mprintf("%s%s=%s;", signature, choices->items[index].role, choices->items[index].commit);
        free(signature);
        signature = memory_copy_string(longer);
        sqlite3_free(longer);
    }
    return signature;
}

static int failed_at(tarn_store *store, const char *repo, const char *signature) {
    sqlite3_stmt *query = prepare(store, "SELECT 1 FROM repo WHERE key = ? AND failed_refs = ?");
    int failed;
    bind_text(query, 1, repo);
    bind_text(query, 2, signature);
    failed = query != NULL && sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    return failed;
}

static void set_failed_refs(tarn_store *store, const char *repo, const char *signature) {
    sqlite3_stmt *statement = prepare(store, "UPDATE repo SET failed_refs = ?2 WHERE key = ?1");
    bind_text(statement, 1, repo);
    bind_text(statement, 2, signature);
    finish(statement);
}

static size_t unreadable_count(tarn_store *store, const char *repo) {
    sqlite3_stmt *query = prepare(store, "SELECT count(DISTINCT object) FROM unreadable WHERE repo = ?");
    size_t count = 0;
    bind_text(query, 1, repo);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        count = (size_t)sqlite3_column_int64(query, 0);
    }
    sqlite3_finalize(query);
    return count;
}

/**
 * Reads the roles whose refs moved inside a savepoint: a read git fails is undone, leaving the facts of the last read
 * that succeeded, and the refs it failed at are remembered so the next run does not start git for it again.
 */
static void read_moved_branches(tarn_store *store, const char *repo, const char *checkout,
                                const tarn_index_options *options, tarn_index_summary *summary, const char *signature) {
    tarn_store_execute(store, "SAVEPOINT repo_read");
    if (read_branches(store, repo, checkout, options, summary) != 0) {
        tarn_store_execute(store, "ROLLBACK TO repo_read");
        tarn_store_execute(store, "RELEASE repo_read");
        set_failed_refs(store, repo, signature);
        summary->repos_failed++;
        return;
    }
    tarn_store_execute(store, "RELEASE repo_read");
    set_failed_refs(store, repo, NULL);
    summary->objects_unreadable += unreadable_count(store, repo);
    summary->repos_read++;
}

static void set_empty(tarn_store *store, const char *repo, int empty) {
    sqlite3_stmt *statement = prepare(store, "UPDATE repo SET empty = ?2 WHERE key = ?1");
    bind_text(statement, 1, repo);
    bind_number(statement, 2, empty);
    finish(statement);
}

/** The version a repo follows, from the first line of `docs/VERSION` or a root `VERSION` reading `tarn <n>`. */
static void update_follows(tarn_store *store, const char *repo) {
    sqlite3_stmt *statement = prepare(
        store, "UPDATE repo SET indexed_at = ?3, follows_tarn = (SELECT substr(first_line, 6) FROM file "
               "WHERE file.repo = ?1 AND path IN ('docs/VERSION', 'VERSION') AND first_line GLOB 'tarn [0-9]*' "
               "AND first_line NOT GLOB 'tarn *[^0-9]*' ORDER BY role = 'development' DESC, path = 'docs/VERSION' "
               "DESC LIMIT 1), purpose = (SELECT purpose FROM file WHERE file.repo = ?1 AND (path = 'docs/README.md' "
               "OR (path = 'README.md' AND EXISTS (SELECT 1 FROM file AS version WHERE version.repo = ?1 AND "
               "version.role = file.role AND version.path = 'VERSION' AND version.first_line GLOB 'tarn [0-9]*'))) "
               "ORDER BY role = 'development' DESC, path = 'docs/README.md' DESC LIMIT 1) WHERE key = ?1");
    bind_text(statement, 1, repo);
    bind_number(statement, 3, (long long)time(NULL));
    finish(statement);
}

/**
 * A repo whose refs did not move is not read, and git is asked about its working tree only when its index file
 * changed since the last time; an unborn HEAD is an empty repo, not a failure.
 */
static int read_repo(tarn_store *store, const char *repo, const char *checkout, const tarn_index_options *options,
                     tarn_index_summary *summary) {
    tarn_branch_choices choices;
    char *signature;
    int moved;
    if (options->fetch && git_fetch(checkout) != 0) {
        string_list_push(&summary->fetches_failed, repo);
    }
    if (tarn_branches_choose(checkout, options->branches, 0, &choices) != 0) {
        summary->repos_failed++;
        return -1;
    }
    signature = refs_signature(&choices);
    if (choices.count > 0 && failed_at(store, repo, signature)) {
        tarn_branch_choices_free(&choices);
        free(signature);
        summary->repos_failed++;
        return 0;
    }
    set_empty(store, repo, choices.count == 0);
    moved = refs_moved(store, repo, &choices);
    if (choices.count == 0) {
        forget_roles_gone(store, repo, &choices);
        summary->repos_empty++;
    } else if (!moved) {
        refresh_fetch_times(store, repo, &choices);
        summary->repos_unchanged++;
    } else {
        read_moved_branches(store, repo, checkout, options, summary, signature);
    }
    tarn_branch_choices_free(&choices);
    free(signature);
    if (moved || tarn_index_time_changed(store, repo, checkout)) {
        refresh_working_state(store, repo, checkout, options);
    }
    update_follows(store, repo);
    return 0;
}

#define EXCLUDE_META "exclude"

void tarn_index_excludes(tarn_store *store, string_list *globs) {
    char *stored = tarn_store_meta(store, EXCLUDE_META);
    const char *at = stored != NULL ? stored : "";
    string_list_init(globs);
    while (*at != '\0') {
        size_t length = strcspn(at, "\n");
        if (length > 0) {
            char *glob = memory_copy_bytes(at, length);
            string_list_push(globs, glob);
            free(glob);
        }
        at += length + (at[length] == '\n');
    }
    free(stored);
}

int tarn_index_set_excludes(tarn_store *store, const string_list *globs) {
    char *stored = tarn_store_meta(store, EXCLUDE_META);
    size_t total = 1;
    size_t index;
    char *joined;
    int changed;
    for (index = 0; index < globs->count; index++) {
        total += strlen(globs->items[index]) + 1;
    }
    joined = memory_allocate(total);
    joined[0] = '\0';
    for (index = 0; index < globs->count; index++) {
        strcat(joined, globs->items[index]);
        strcat(joined, "\n");
    }
    changed = strcmp(stored != NULL ? stored : "", joined) != 0;
    if (changed && (tarn_store_set_meta(store, EXCLUDE_META, joined) != 0 ||
                    tarn_store_execute(store, "DELETE FROM branch_read") != 0)) {
        changed = -1;
    }
    free(stored);
    free(joined);
    return changed;
}

void tarn_index_summary_free(tarn_index_summary *summary) {
    string_list_free(&summary->fetches_failed);
}

static const char *owner_key(const tarn_layout *layout, size_t index) {
    return index == LAYOUT_NO_PARENT ? NULL : tarn_node_key(&layout->nodes[index]);
}

static int store_repo_row(tarn_store *store, const tarn_layout *layout, const tarn_layout_node *node) {
    const tarn_remote *remote = tarn_remotes_primary(&node->remotes);
    sqlite3_stmt *statement =
        prepare(store, "INSERT INTO repo(key, name, org, parent, host, account, remote_url, account_differs, "
                       "vendored, remote_name) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10) ON CONFLICT(key) DO "
                       "UPDATE SET name = ?2, org = ?3, parent = ?4, host = ?5, account = ?6, remote_url = ?7, "
                       "account_differs = ?8, vendored = ?9, remote_name = ?10");
    bind_text(statement, 1, tarn_node_key(node));
    bind_text(statement, 2, node->name);
    bind_text(statement, 3, owner_key(layout, node->owner));
    bind_text(statement, 4, owner_key(layout, node->parent));
    bind_text(statement, 5, remote != NULL ? remote->host : NULL);
    bind_text(statement, 6, remote != NULL ? remote->account : NULL);
    bind_text(statement, 7, remote != NULL ? remote->url : NULL);
    bind_text(statement, 8, node->account_differs);
    bind_number(statement, 9, node->vendored);
    bind_text(statement, 10, remote != NULL ? remote->repo_name : NULL);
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

static int store_orgs(tarn_store *store, const tarn_layout *layout, int replace_all) {
    size_t index;
    int result = tarn_store_execute(store, "BEGIN IMMEDIATE") == 0 &&
                         (!replace_all || tarn_store_execute(store, "DELETE FROM org") == 0)
                     ? 0
                     : -1;
    for (index = 0; result == 0 && index < layout->count; index++) {
        const tarn_layout_node *node = &layout->nodes[index];
        sqlite3_stmt *statement;
        if (node->kind == LAYOUT_REPO) {
            continue;
        }
        statement =
            prepare(store, "INSERT OR REPLACE INTO org(key, name, kind, reason, parent) VALUES (?, ?, ?, ?, ?)");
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

/** A vendored repo keeps its row, its locations and its remote, and nothing read from it. */
static int forget_vendored_content(tarn_store *store, const char *repo, tarn_index_summary *summary) {
    char *statement = sqlite3_mprintf("DELETE FROM branch_read WHERE repo = %Q; DELETE FROM file WHERE repo = %Q",
                                      repo, repo);
    int result = tarn_store_execute(store, statement);
    sqlite3_free(statement);
    summary->repos_vendored++;
    return result == 0 ? tarn_store_content_collect(store, repo) : -1;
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
             (node->vendored ? forget_vendored_content(store, repo, summary) : read_repo(store, repo, checkout, options,
                                                                                     summary)) == 0;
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
    if (store_orgs(store, layout, 1) != 0 || tarn_store_set_meta(store, "root", layout->root) != 0) {
        return -1;
    }
    forget_repos_gone(store, layout);
    for (index = 0; index < layout->count; index++) {
        if (layout->nodes[index].kind == LAYOUT_REPO &&
            index_layout_repo(store, layout, &layout->nodes[index], options, summary) != 0) {
            return -1;
        }
    }
    return 0;
}

int tarn_index_placed_repo(tarn_store *store, const tarn_layout *layout, size_t repo,
                           const tarn_index_options *options, tarn_index_summary *summary) {
    if (store_orgs(store, layout, 0) != 0) {
        return -1;
    }
    return index_layout_repo(store, layout, &layout->nodes[repo], options, summary);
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

static int is_vendored_repo(tarn_store *store, const char *repo) {
    sqlite3_stmt *query = prepare(store, "SELECT vendored FROM repo WHERE key = ?");
    int vendored = 0;
    bind_text(query, 1, repo);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        vendored = sqlite3_column_int(query, 0);
    }
    sqlite3_finalize(query);
    return vendored;
}

int tarn_index_known_repo(tarn_store *store, const char *root, const char *repo, const tarn_index_options *options,
                          tarn_index_summary *summary) {
    char *location = stored_location(store, repo);
    char *checkout;
    int result;
    if (location == NULL) {
        return -1;
    }
    if (is_vendored_repo(store, repo)) {
        free(location);
        summary->repos_vendored++;
        return 0;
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
