#include "sqlite3.h"

#include <stdio.h>
#include <string.h>

static int execute(sqlite3 *database, const char *statement) {
    char *error = NULL;
    if (sqlite3_exec(database, statement, NULL, NULL, &error) != SQLITE_OK) {
        fprintf(stderr, "%s: %s\n", statement, error != NULL ? error : "unknown error");
        sqlite3_free(error);
        return 0;
    }
    return 1;
}

static int finds_only_the_matching_row(sqlite3 *database) {
    sqlite3_stmt *query = NULL;
    int found = 0;
    int matched_title = 0;
    if (sqlite3_prepare_v2(database, "SELECT title FROM section WHERE section MATCH 'workflow' ORDER BY bm25(section)",
                           -1, &query, NULL) != SQLITE_OK) {
        fprintf(stderr, "prepare: %s\n", sqlite3_errmsg(database));
        return 0;
    }
    while (sqlite3_step(query) == SQLITE_ROW) {
        found++;
        matched_title = strcmp((const char *)sqlite3_column_text(query, 0), "reusable workflows") == 0;
    }
    sqlite3_finalize(query);
    if (found != 1 || !matched_title) {
        fprintf(stderr, "expected one row titled reusable workflows, found %d\n", found);
        return 0;
    }
    return 1;
}

int main(void) {
    sqlite3 *database = NULL;
    int passed;
    if (sqlite3_open(":memory:", &database) != SQLITE_OK) {
        fprintf(stderr, "open: %s\n", sqlite3_errmsg(database));
        sqlite3_close(database);
        return 1;
    }
    passed = execute(database, "CREATE VIRTUAL TABLE section USING fts5(title, body)") &&
             execute(database, "INSERT INTO section VALUES ('reusable workflows', 'a workflow called by others')") &&
             execute(database, "INSERT INTO section VALUES ('the store', 'one file in the cache place')") &&
             finds_only_the_matching_row(database);
    sqlite3_close(database);
    return passed ? 0 : 1;
}
