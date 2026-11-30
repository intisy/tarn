#ifndef TARN_INDEXER_H
#define TARN_INDEXER_H

#include "branches.h"
#include "layout.h"
#include "store.h"

#include <stddef.h>

typedef struct {
    /** Runs `git fetch` in each repo before its refs are read. */
    int fetch;
    tarn_branch_mode branches;
    /** A folder tarn may write scratch files to, the cache place; `git cat-file --batch` reads its input from there. */
    const char *work_folder;
    /** The key of the one repo to index, the others left as they are; NULL indexes every repo. */
    const char *only_repo;
} tarn_index_options;

typedef struct {
    size_t repos_read;
    size_t repos_unchanged;
    size_t repos_failed;
    size_t blobs_read;
} tarn_index_summary;

/**
 * Indexes every repo of the layout, each in one transaction: a repo whose refs did not move since the last run is not
 * read again, and of one that moved only the files whose blob changed are. Repos the layout no longer holds are
 * forgotten, unless options name one repo to index. Returns 0, or -1 when the store refused a write.
 */
int tarn_index_root(tarn_store *store, const tarn_layout *layout, const tarn_index_options *options,
                    tarn_index_summary *summary);

/**
 * Indexes one repo already known to the store, at the location the store gives for it under root; what a read command
 * runs for a repo whose refs moved.
 */
int tarn_index_known_repo(tarn_store *store, const char *root, const char *repo, const tarn_index_options *options,
                          tarn_index_summary *summary);

/** The key a layout node is stored under: its path, or the root folder's name for the org named after the root. */
const char *tarn_node_key(const tarn_layout_node *node);

#endif
