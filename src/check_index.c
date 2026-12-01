#include "check_index.h"

#include "directory.h"
#include "emit.h"
#include "extractor.h"
#include "git_batch.h"
#include "memory.h"
#include "path.h"
#include "process.h"
#include "store.h"
#include "text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOST_FOLDER_ATTEMPTS 100

static const char repo_key[] = ".";
static const char folder_prefix[] = "tarn-check-";

struct check_index {
    char *folder;
    char *checkout;
    tarn_store *store;
    tarn_emit *emit;
    const tarn_extractor *identifiers;
    string_list trees_read;
    /** `<commit> <name>` for each name already looked for at a commit. */
    string_list names_read;
    /** `<blob> <path>` for each file the extractor has read, whose identifiers are all in the index. */
    string_list contents_read;
};

/** The blobs to read for one commit, and the paths each is read at. */
typedef struct {
    check_index *index;
    string_list blobs;
    string_list paths;
    string_list path_blobs;
} blob_reading;

static const tarn_extractor *find_identifiers(void) {
    size_t index;
    for (index = 0; index < tarn_extractor_count; index++) {
        if (strcmp(tarn_extractors[index]->name, "identifiers") == 0) {
            return tarn_extractors[index];
        }
    }
    return NULL;
}

static char *make_folder(const char *temporary_folder) {
    int attempt;
    for (attempt = 0; attempt < MOST_FOLDER_ATTEMPTS; attempt++) {
        char name[64];
        char *folder;
        snprintf(name, sizeof name, "%s%ld-%d", folder_prefix, process_own_id(), attempt);
        folder = path_join(temporary_folder, name);
        if (directory_make_private(folder) == 0) {
            return folder;
        }
        free(folder);
    }
    return NULL;
}

static void remove_folder(const char *folder) {
    directory_listing listing;
    size_t index;
    if (directory_list(folder, &listing) == 0) {
        for (index = 0; index < listing.count; index++) {
            char *path = path_join(folder, listing.entries[index].name);
            directory_remove_file(path);
            free(path);
        }
        directory_listing_free(&listing);
    }
    directory_remove_folder(folder);
}

/** The process id a check folder's name `tarn-check-<pid>-<n>` carries, or 0 for any other name. */
static long folder_process(const char *name) {
    const char *scan = name + sizeof folder_prefix - 1;
    long process_id = 0;
    if (strncmp(name, folder_prefix, sizeof folder_prefix - 1) != 0 || *scan < '0' || *scan > '9') {
        return 0;
    }
    while (*scan >= '0' && *scan <= '9' && process_id < 100000000L) {
        process_id = process_id * 10 + (*scan++ - '0');
    }
    if (*scan++ != '-' || *scan < '0' || *scan > '9') {
        return 0;
    }
    scan += strspn(scan, "0123456789");
    return *scan == '\0' ? process_id : 0;
}

/** Removes the folders a check left when its process died before it could, which no running check still uses. */
static void sweep_dead_folders(const char *temporary_folder) {
    directory_listing listing;
    size_t index;
    if (directory_list(temporary_folder, &listing) != 0) {
        return;
    }
    for (index = 0; index < listing.count; index++) {
        long process_id = folder_process(listing.entries[index].name);
        if (listing.entries[index].is_directory && process_id > 0 && process_id != process_own_id() &&
            !process_is_alive(process_id)) {
            char *folder = path_join(temporary_folder, listing.entries[index].name);
            remove_folder(folder);
            free(folder);
        }
    }
    directory_listing_free(&listing);
}

check_index *check_index_open(const char *temporary_folder, const char *checkout) {
    check_index *index;
    char *folder;
    sweep_dead_folders(temporary_folder);
    folder = make_folder(temporary_folder);
    char *store_path;
    if (folder == NULL) {
        return NULL;
    }
    index = memory_allocate(sizeof *index);
    memset(index, 0, sizeof *index);
    index->folder = folder;
    index->checkout = memory_copy_string(checkout);
    index->identifiers = find_identifiers();
    string_list_init(&index->trees_read);
    string_list_init(&index->names_read);
    string_list_init(&index->contents_read);
    store_path = path_join(folder, TARN_STORE_FILE);
    if (index->identifiers == NULL || tarn_store_open(store_path, &index->store) != 0) {
        free(store_path);
        check_index_close(index);
        return NULL;
    }
    free(store_path);
    index->emit = tarn_emit_open(index->store);
    return index;
}

void check_index_close(check_index *index) {
    if (index == NULL) {
        return;
    }
    tarn_emit_close(index->emit);
    if (index->store != NULL) {
        tarn_store_close(index->store);
    }
    remove_folder(index->folder);
    string_list_free(&index->trees_read);
    string_list_free(&index->names_read);
    string_list_free(&index->contents_read);
    free(index->folder);
    free(index->checkout);
    free(index);
}

static sqlite3_stmt *prepare(check_index *index, const char *sql) {
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(tarn_store_database(index->store), sql, -1, &statement, NULL) != SQLITE_OK) {
        sqlite3_finalize(statement);
        return NULL;
    }
    return statement;
}

static void store_tree(check_index *index, const char *commit, const git_tree *tree) {
    sqlite3_stmt *insert = prepare(index, "INSERT OR IGNORE INTO file(repo, role, path, blob) VALUES (?, ?, ?, ?)");
    size_t entry;
    if (insert == NULL) {
        return;
    }
    tarn_store_execute(index->store, "BEGIN");
    for (entry = 0; entry < tree->count; entry++) {
        if (tree->items[entry].gitlink) {
            continue;
        }
        sqlite3_bind_text(insert, 1, repo_key, -1, SQLITE_STATIC);
        sqlite3_bind_text(insert, 2, commit, -1, SQLITE_STATIC);
        sqlite3_bind_text(insert, 3, tree->items[entry].path, -1, SQLITE_STATIC);
        sqlite3_bind_text(insert, 4, tree->items[entry].object, -1, SQLITE_STATIC);
        sqlite3_step(insert);
        sqlite3_reset(insert);
    }
    tarn_store_execute(index->store, "COMMIT");
    sqlite3_finalize(insert);
}

int check_index_read_tree(check_index *index, const char *commit) {
    git_tree tree;
    if (string_list_contains(&index->trees_read, commit)) {
        return 0;
    }
    if (git_tree_read(index->checkout, commit, &tree) != 0) {
        return -1;
    }
    store_tree(index, commit, &tree);
    git_tree_free(&tree);
    string_list_push(&index->trees_read, commit);
    return 0;
}

static char *trimmed_name(const char *name) {
    size_t length;
    while (text_starts_with(name, "./")) {
        name += 2;
    }
    length = strlen(name);
    while (length > 0 && name[length - 1] == '/') {
        length--;
    }
    return memory_copy_bytes(name, length);
}

int check_index_has_path(check_index *index, const char *commit, const char *name) {
    sqlite3_stmt *query = prepare(index, "SELECT 1 FROM file WHERE repo = ?1 AND role = ?2 AND (path = ?3 OR "
                                         "substr(path, 1, length(?3) + 1) = ?3 || '/' OR substr(path, -length(?3) - 1) "
                                         "= '/' || ?3 OR instr(path, '/' || ?3 || '/') > 0) LIMIT 1");
    char *trimmed = trimmed_name(name);
    int found = 0;
    if (query != NULL && trimmed[0] != '\0') {
        sqlite3_bind_text(query, 1, repo_key, -1, SQLITE_STATIC);
        sqlite3_bind_text(query, 2, commit, -1, SQLITE_STATIC);
        sqlite3_bind_text(query, 3, trimmed, -1, SQLITE_STATIC);
        found = sqlite3_step(query) == SQLITE_ROW;
    }
    sqlite3_finalize(query);
    free(trimmed);
    return found;
}

static char *read_key(const char *commit, const char *name) {
    char *key = memory_allocate(strlen(commit) + strlen(name) + 2);
    sprintf(key, "%s %s", commit, name);
    return key;
}

/** The names not looked for at commit yet, which are marked as looked for. */
static void names_unread(check_index *index, const char *commit, const string_list *names, string_list *unread) {
    size_t entry;
    string_list_init(unread);
    for (entry = 0; entry < names->count; entry++) {
        char *key = read_key(commit, names->items[entry]);
        if (!string_list_contains(&index->names_read, key)) {
            string_list_push(&index->names_read, key);
            string_list_push(unread, names->items[entry]);
        }
        free(key);
    }
}

static int write_patterns(const char *path, const string_list *names) {
    char *content = memory_copy_string("");
    size_t length = 0;
    size_t entry;
    int written;
    for (entry = 0; entry < names->count; entry++) {
        size_t added = strlen(names->items[entry]);
        content = memory_resize(content, length + added + 2);
        memcpy(content + length, names->items[entry], added);
        length += added;
        content[length++] = '\n';
        content[length] = '\0';
    }
    written = directory_replace_file(path, content, length) == 0;
    free(content);
    return written;
}

/**
 * The files of commit holding one of the names as a word, by `git grep -w -F`, which finds every file the identifier
 * index could post one in; the extractor then decides what is an identifier and what sits in a comment or string.
 * Returns 0, or -1 when git failed.
 */
static int grep_files(check_index *index, const char *commit, const string_list *names, string_list *files) {
    char *patterns = path_join(index->folder, "patterns");
    const char *arguments[] = {"git", "-C", index->checkout, "grep", "-l", "-z", "-I", "-w", "-F", "-f", patterns,
                               commit, "--", NULL};
    process_output output;
    int exit_code;
    size_t prefix = strlen(commit) + 1;
    size_t at = 0;
    string_list_init(files);
    if (!write_patterns(patterns, names)) {
        free(patterns);
        return -1;
    }
    exit_code = process_run(arguments, NULL, &output);
    while (exit_code == 0 && at < output.length) {
        const char *entry = output.data + at;
        size_t length = strlen(entry);
        if (length > prefix && strncmp(entry, commit, prefix - 1) == 0 && entry[prefix - 1] == ':') {
            string_list_push(files, entry + prefix);
        }
        at += length + 1;
    }
    process_output_free(&output);
    free(patterns);
    return exit_code == 0 || exit_code == 1 ? 0 : -1;
}

static int is_vendored(const char *path) {
    return text_starts_with(path, "vendor/") || strstr(path, "/vendor/") != NULL;
}

static char *blob_at(check_index *index, const char *commit, const char *path) {
    sqlite3_stmt *query = prepare(index, "SELECT blob FROM file WHERE repo = ? AND role = ? AND path = ?");
    char *blob = NULL;
    if (query == NULL) {
        return NULL;
    }
    sqlite3_bind_text(query, 1, repo_key, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, commit, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, path, -1, SQLITE_STATIC);
    if (sqlite3_step(query) == SQLITE_ROW) {
        blob = memory_copy_string((const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
    return blob;
}

static void read_blob(void *context, const char *blob, const char *content, size_t length) {
    blob_reading *reading = context;
    check_index *index = reading->index;
    size_t entry;
    for (entry = 0; entry < reading->paths.count; entry++) {
        if (strcmp(reading->path_blobs.items[entry], blob) == 0) {
            tarn_source source;
            memset(&source, 0, sizeof source);
            source.repo = repo_key;
            source.path = reading->paths.items[entry];
            source.content = content;
            source.length = length;
            tarn_emit_begin(index->emit, repo_key, source.path, blob, index->identifiers->name);
            index->identifiers->extract(&source, index->emit);
        }
    }
}

static void plan_reading(check_index *index, const char *commit, const string_list *files, blob_reading *reading) {
    size_t entry;
    for (entry = 0; entry < files->count; entry++) {
        const char *path = files->items[entry];
        char *blob;
        char *key;
        if (is_vendored(path) || !index->identifiers->claims(path)) {
            continue;
        }
        blob = blob_at(index, commit, path);
        key = blob == NULL ? NULL : read_key(blob, path);
        if (key != NULL && !string_list_contains(&index->contents_read, key)) {
            string_list_push(&index->contents_read, key);
            string_list_push(&reading->paths, path);
            string_list_push(&reading->path_blobs, blob);
            if (!string_list_contains(&reading->blobs, blob)) {
                string_list_push(&reading->blobs, blob);
            }
        }
        free(key);
        free(blob);
    }
}

int check_index_read_names(check_index *index, const char *commit, const string_list *names) {
    string_list unread;
    string_list files;
    blob_reading reading;
    int result;
    names_unread(index, commit, names, &unread);
    if (unread.count == 0) {
        string_list_free(&unread);
        return 0;
    }
    result = grep_files(index, commit, &unread, &files);
    reading.index = index;
    string_list_init(&reading.blobs);
    string_list_init(&reading.paths);
    string_list_init(&reading.path_blobs);
    if (result == 0) {
        plan_reading(index, commit, &files, &reading);
    }
    if (reading.blobs.count > 0) {
        char *input = path_join(index->folder, "batch-input");
        string_list unreadable;
        string_list_init(&unreadable);
        tarn_store_execute(index->store, "BEGIN");
        result = git_blobs_read(index->checkout, &reading.blobs, input, read_blob, &reading, &unreadable);
        tarn_store_execute(index->store, "COMMIT");
        string_list_free(&unreadable);
        free(input);
    }
    string_list_free(&reading.blobs);
    string_list_free(&reading.paths);
    string_list_free(&reading.path_blobs);
    string_list_free(&files);
    string_list_free(&unread);
    return result;
}

int check_index_holds_name(check_index *index, const char *commit, const char *name) {
    sqlite3_stmt *query = prepare(index, "SELECT 1 FROM fact_references r JOIN file f ON f.repo = r.repo AND f.path = "
                                         "r.file AND f.blob = r.blob WHERE f.repo = ?1 AND f.role = ?2 AND "
                                         "r.identifier = ?3 LIMIT 1");
    int held;
    if (query == NULL) {
        return 0;
    }
    sqlite3_bind_text(query, 1, repo_key, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, commit, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, name, -1, SQLITE_STATIC);
    held = sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    return held;
}
