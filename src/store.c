#include "store.h"

#include "directory.h"
#include "memory.h"
#include "path.h"
#include "schema.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct tarn_store {
    sqlite3 *database;
};

int tarn_store_execute(tarn_store *store, const char *statement) {
    char *error = NULL;
    if (sqlite3_exec(store->database, statement, NULL, NULL, &error) != SQLITE_OK) {
        fprintf(stderr, "tarn: the index refused a statement: %s\n", error != NULL ? error : "unknown error");
        sqlite3_free(error);
        return -1;
    }
    return 0;
}

char *tarn_store_meta(tarn_store *store, const char *key) {
    sqlite3_stmt *query = NULL;
    char *value = NULL;
    if (sqlite3_prepare_v2(store->database, "SELECT value FROM meta WHERE key = ?", -1, &query, NULL) != SQLITE_OK) {
        return NULL;
    }
    sqlite3_bind_text(query, 1, key, -1, SQLITE_STATIC);
    if (sqlite3_step(query) == SQLITE_ROW && sqlite3_column_text(query, 0) != NULL) {
        value = memory_copy_string((const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
    return value;
}

int tarn_store_set_meta(tarn_store *store, const char *key, const char *value) {
    sqlite3_stmt *statement = NULL;
    int done;
    if (sqlite3_prepare_v2(store->database, "INSERT OR REPLACE INTO meta(key, value) VALUES (?, ?)", -1, &statement,
                           NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_text(statement, 1, key, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 2, value, -1, SQLITE_STATIC);
    done = sqlite3_step(statement) == SQLITE_DONE;
    sqlite3_finalize(statement);
    return done ? 0 : -1;
}

static int has_meta_table(tarn_store *store) {
    sqlite3_stmt *query = NULL;
    int found;
    if (sqlite3_prepare_v2(store->database, "SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = 'meta'", -1,
                           &query, NULL) != SQLITE_OK) {
        return 0;
    }
    found = sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    return found;
}

static int is_current(tarn_store *store, const char *digest) {
    char *stored;
    int same;
    if (!has_meta_table(store)) {
        return 0;
    }
    stored = tarn_store_meta(store, "schema");
    same = stored != NULL && strcmp(stored, digest) == 0;
    free(stored);
    return same;
}

static int is_empty(tarn_store *store) {
    sqlite3_stmt *query = NULL;
    int empty;
    if (sqlite3_prepare_v2(store->database, "SELECT 1 FROM sqlite_master", -1, &query, NULL) != SQLITE_OK) {
        return 0;
    }
    empty = sqlite3_step(query) != SQLITE_ROW;
    sqlite3_finalize(query);
    return empty;
}

static int create_tables(tarn_store *store, const char *digest) {
    char *script = tarn_schema_script();
    int created = tarn_store_execute(store, "BEGIN") == 0 && tarn_store_execute(store, script) == 0 &&
                  tarn_store_set_meta(store, "schema", digest) == 0 && tarn_store_execute(store, "COMMIT") == 0;
    free(script);
    return created ? 0 : -1;
}

static int open_database(const char *path, tarn_store *store) {
    if (sqlite3_open_v2(path, &store->database, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK) {
        sqlite3_close(store->database);
        store->database = NULL;
        return -1;
    }
    sqlite3_busy_timeout(store->database, 5000);
    return sqlite3_exec(store->database, "PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL", NULL, NULL,
                        NULL) == SQLITE_OK
               ? 0
               : -1;
}

static int remove_beside(const char *path, const char *suffix) {
    char *beside = memory_allocate(strlen(path) + strlen(suffix) + 1);
    int removed;
    strcpy(beside, path);
    strcat(beside, suffix);
    removed = directory_remove_file(beside);
    free(beside);
    return removed;
}

static int delete_store_files(const char *path) {
    return directory_remove_file(path) == 0 && remove_beside(path, "-journal") == 0 &&
                   remove_beside(path, "-wal") == 0 && remove_beside(path, "-shm") == 0
               ? 0
               : -1;
}

/** Opens the file, deleting it first when it holds tables of another schema; 1 when ready, 0 to fail. */
static int open_current(const char *path, tarn_store *store, const char *digest) {
    if (open_database(path, store) != 0) {
        return 0;
    }
    if (is_current(store, digest)) {
        return 1;
    }
    if (!is_empty(store)) {
        sqlite3_close(store->database);
        if (delete_store_files(path) != 0 || open_database(path, store) != 0) {
            return 0;
        }
    }
    return create_tables(store, digest) == 0;
}

int tarn_store_open(const char *path, tarn_store **store) {
    char *folder = path_parent(path);
    char *digest = tarn_schema_digest();
    tarn_store *opened = memory_allocate(sizeof *opened);
    int ready;
    opened->database = NULL;
    ready = (folder[0] == '\0' || directory_make_all(folder) == 0) && open_current(path, opened, digest);
    free(folder);
    free(digest);
    if (!ready) {
        tarn_store_close(opened);
        *store = NULL;
        return -1;
    }
    *store = opened;
    return 0;
}

void tarn_store_close(tarn_store *store) {
    if (store == NULL) {
        return;
    }
    sqlite3_close(store->database);
    free(store);
}

sqlite3 *tarn_store_database(tarn_store *store) {
    return store->database;
}

int tarn_store_repo_begin(tarn_store *store, const char *repo) {
    (void)repo;
    return tarn_store_execute(store, "BEGIN IMMEDIATE");
}

int tarn_store_repo_commit(tarn_store *store) {
    return tarn_store_execute(store, "COMMIT");
}

int tarn_store_repo_abandon(tarn_store *store) {
    return tarn_store_execute(store, "ROLLBACK");
}

static int delete_repo_rows(tarn_store *store, const char *table, const char *repo) {
    char *statement = sqlite3_mprintf("DELETE FROM \"%w\" WHERE %s = %Q", table,
                                      strcmp(table, "repo") == 0 ? "key" : "repo", repo);
    int deleted = tarn_store_execute(store, statement);
    sqlite3_free(statement);
    return deleted;
}

/** Deletes the fact rows of the content rows the condition selects, then those content rows. */
static int forget_facts(tarn_store *store, const char *content_condition) {
    size_t index;
    int result = 0;
    char *statement;
    for (index = 0; result == 0 && index < tarn_fact_kind_count; index++) {
        statement = sqlite3_mprintf("DELETE FROM \"fact_%w_data\" WHERE content IN (SELECT id FROM content c WHERE %s)",
                                    tarn_fact_kinds[index].name, content_condition);
        result = tarn_store_execute(store, statement);
        sqlite3_free(statement);
    }
    if (result == 0) {
        statement = sqlite3_mprintf("DELETE FROM content AS c WHERE %s", content_condition);
        result = tarn_store_execute(store, statement);
        sqlite3_free(statement);
    }
    return result;
}

int tarn_store_content_collect(tarn_store *store, const char *repo) {
    size_t index;
    int result = 0;
    char *condition;
    for (index = 0; result == 0 && tarn_content_tables[index] != NULL; index++) {
        const char *table = tarn_content_tables[index];
        char *statement = sqlite3_mprintf("DELETE FROM \"%w\" WHERE repo = %Q AND NOT EXISTS (SELECT 1 FROM file WHERE "
                                          "file.repo = \"%w\".repo AND file.path = \"%w\".file AND file.blob = "
                                          "\"%w\".blob)",
                                          table, repo, table, table, table);
        result = tarn_store_execute(store, statement);
        sqlite3_free(statement);
    }
    condition = sqlite3_mprintf("c.repo = %Q AND NOT EXISTS (SELECT 1 FROM file WHERE file.repo = c.repo AND "
                                "file.path = c.file AND file.blob = c.blob)",
                                repo);
    if (result == 0) {
        result = forget_facts(store, condition);
    }
    sqlite3_free(condition);
    return result;
}

/** Deletes the content rows of one file at one blob, which the caller has found no role still points at. */
static int forget_content(tarn_store *store, const char *repo, const char *file, const char *blob) {
    size_t index;
    int result = 0;
    char *condition;
    for (index = 0; result == 0 && tarn_content_tables[index] != NULL; index++) {
        char *statement = sqlite3_mprintf("DELETE FROM \"%w\" WHERE repo = %Q AND file = %Q AND blob = %Q",
                                          tarn_content_tables[index], repo, file, blob);
        result = tarn_store_execute(store, statement);
        sqlite3_free(statement);
    }
    condition = sqlite3_mprintf("c.repo = %Q AND c.file = %Q AND c.blob = %Q", repo, file, blob);
    if (result == 0) {
        result = forget_facts(store, condition);
    }
    sqlite3_free(condition);
    return result;
}

static char *stored_blob(tarn_store *store, const char *repo, const char *role, const char *file) {
    sqlite3_stmt *query = NULL;
    char *blob = NULL;
    if (sqlite3_prepare_v2(store->database, "SELECT blob FROM file WHERE repo = ? AND role = ? AND path = ?", -1,
                           &query, NULL) != SQLITE_OK) {
        return NULL;
    }
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, role, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, file, -1, SQLITE_STATIC);
    if (sqlite3_step(query) == SQLITE_ROW && sqlite3_column_text(query, 0) != NULL) {
        blob = memory_copy_string((const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
    return blob;
}

int tarn_store_content_shared(tarn_store *store, const char *repo, const char *file, const char *blob) {
    sqlite3_stmt *query = NULL;
    int shared;
    if (sqlite3_prepare_v2(store->database, "SELECT 1 FROM file WHERE repo = ? AND path = ? AND blob = ? LIMIT 1", -1,
                           &query, NULL) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, file, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, blob, -1, SQLITE_STATIC);
    shared = sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    return shared;
}

int tarn_store_file_forget(tarn_store *store, const char *repo, const char *role, const char *file) {
    char *blob = stored_blob(store, repo, role, file);
    char *statement;
    int result;
    if (blob == NULL) {
        return 0;
    }
    statement = sqlite3_mprintf("DELETE FROM file WHERE repo = %Q AND role = %Q AND path = %Q", repo, role, file);
    result = tarn_store_execute(store, statement);
    sqlite3_free(statement);
    if (result == 0 && !tarn_store_content_shared(store, repo, file, blob)) {
        result = forget_content(store, repo, file, blob);
    }
    free(blob);
    return result;
}

int tarn_store_repo_forget(tarn_store *store, const char *repo) {
    size_t index;
    for (index = 0; tarn_repo_tables[index] != NULL; index++) {
        if (delete_repo_rows(store, tarn_repo_tables[index], repo) != 0) {
            return -1;
        }
    }
    {
        char *condition = sqlite3_mprintf("c.repo = %Q", repo);
        int forgotten = forget_facts(store, condition);
        sqlite3_free(condition);
        return forgotten;
    }
}
