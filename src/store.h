#ifndef TARN_STORE_H
#define TARN_STORE_H

#include "sqlite3.h"

/** The index: one SQLite file in the cache place, a cache that is deleted and rebuilt rather than migrated. */
typedef struct tarn_store tarn_store;

#define TARN_STORE_FILE "index.sqlite"

/**
 * Opens the index at path, creating its folder and its tables when absent; a file whose stored schema digest differs
 * from this program's is deleted and created again empty. Returns 0, or -1 with *store NULL.
 */
int tarn_store_open(const char *path, tarn_store **store);
void tarn_store_close(tarn_store *store);
sqlite3 *tarn_store_database(tarn_store *store);

/**
 * One transaction per repo, so an index interrupted at any point leaves every repo fully old or fully new: begin, write
 * the repo's rows, then commit, or abandon to keep what it had.
 */
int tarn_store_repo_begin(tarn_store *store, const char *repo);
int tarn_store_repo_commit(tarn_store *store);
int tarn_store_repo_abandon(tarn_store *store);
/** Deletes every row the repo owns, its facts included; called inside the repo's transaction. */
int tarn_store_repo_forget(tarn_store *store, const char *repo);
/** Deletes every row read from one file of a repo at one role, so the file can be read again or is gone. */
int tarn_store_file_forget(tarn_store *store, const char *repo, const char *role, const char *file);

/** Runs one statement without results; returns 0 when it succeeded. */
int tarn_store_execute(tarn_store *store, const char *statement);
/** Reads one `meta` value as a new string the caller frees, or NULL when it is unset. */
char *tarn_store_meta(tarn_store *store, const char *key);
int tarn_store_set_meta(tarn_store *store, const char *key, const char *value);

#endif
