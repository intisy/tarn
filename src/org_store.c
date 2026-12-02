#include "org_store.h"

#include "org_listing.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int run(tarn_store *store, const char *sql, const char *first, const char *second) {
    sqlite3_stmt *statement = NULL;
    int done;
    if (sqlite3_prepare_v2(tarn_store_database(store), sql, -1, &statement, NULL) != SQLITE_OK) {
        sqlite3_finalize(statement);
        return -1;
    }
    sqlite3_bind_text(statement, 1, first, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 2, second, -1, SQLITE_STATIC);
    sqlite3_bind_int64(statement, 3, (long long)time(NULL));
    done = sqlite3_step(statement) == SQLITE_DONE;
    sqlite3_finalize(statement);
    return done ? 0 : -1;
}

static int store_repo(tarn_store *store, const org_listed_repo *repo) {
    sqlite3_stmt *statement = NULL;
    int done;
    if (sqlite3_prepare_v2(tarn_store_database(store),
                           "INSERT OR REPLACE INTO host_repo(host, account, name, private, archived) "
                           "VALUES (?, ?, ?, ?, ?)",
                           -1, &statement, NULL) != SQLITE_OK) {
        sqlite3_finalize(statement);
        return -1;
    }
    sqlite3_bind_text(statement, 1, repo->host, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 2, repo->account, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 3, repo->name, -1, SQLITE_STATIC);
    sqlite3_bind_int(statement, 4, repo->visible != 1);
    sqlite3_bind_int(statement, 5, repo->archived);
    done = sqlite3_step(statement) == SQLITE_DONE;
    sqlite3_finalize(statement);
    return done ? 0 : -1;
}

static int forget_accounts(tarn_store *store, const org_listing *listing) {
    size_t index;
    for (index = 0; index < listing->count; index++) {
        const org_listed_repo *repo = &listing->items[index];
        if (run(store, "DELETE FROM host_repo WHERE host = ?1 AND account = ?2", repo->host, repo->account) != 0) {
            return -1;
        }
    }
    return 0;
}

/** Replaces the org's accounts' listings in one transaction, so a run stopped midway leaves the previous one whole. */
static int store_listing(tarn_store *store, const org_listing *listing) {
    int result = tarn_store_execute(store, "BEGIN IMMEDIATE") == 0 ? forget_accounts(store, listing) : -1;
    size_t index;
    for (index = 0; result == 0 && index < listing->count; index++) {
        result = store_repo(store, &listing->items[index]);
        if (result == 0) {
            result = run(store,
                         "INSERT OR REPLACE INTO host_listing(host, account, listed_at, status) "
                         "VALUES (?1, ?2, ?3, 'listed')",
                         listing->items[index].host, listing->items[index].account);
        }
    }
    if (result == 0) {
        return tarn_store_execute(store, "COMMIT");
    }
    tarn_store_execute(store, "ROLLBACK");
    return -1;
}

void org_store_list(tarn_store *store, const tarn_layout *layout) {
    size_t index;
    for (index = 0; index < layout->count; index++) {
        const tarn_layout_node *node = &layout->nodes[index];
        org_listing listing;
        org_listing_status status;
        if (node->kind != LAYOUT_ORG) {
            continue;
        }
        status = org_listing_read(node->name, layout->root, &listing);
        if (status == ORG_LISTED || status == ORG_LISTED_IN_PART) {
            if (store_listing(store, &listing) != 0) {
                fprintf(stderr, "tarn: the index refused the listing of %s\n", node->name);
            }
        }
        if (status != ORG_LISTED) {
            char *reason = org_listing_reason(status, node->name);
            fprintf(stderr, "tarn: %s, so its repos not on disk are not shown\n", reason);
            free(reason);
        }
        org_listing_free(&listing);
        if (status == ORG_NAULA_MISSING) {
            return;
        }
    }
}
