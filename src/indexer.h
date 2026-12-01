#ifndef TARN_INDEXER_H
#define TARN_INDEXER_H

#include "branches.h"
#include "extractor.h"
#include "layout.h"
#include "store.h"
#include "string_list.h"

#include <stddef.h>

typedef struct {
    /** Runs `git fetch` in each repo before its refs are read. */
    int fetch;
    tarn_branch_mode branches;
    /** A folder tarn may write scratch files to, the cache place; `git cat-file --batch` reads its input from there. */
    const char *work_folder;
} tarn_index_options;

typedef struct {
    size_t repos_read;
    size_t repos_unchanged;
    size_t repos_failed;
    /** Checkouts with no commit yet, whose HEAD is unborn. */
    size_t repos_empty;
    /** Checkouts under a `vendor` folder: listed with their remote and never read. */
    size_t repos_vendored;
    size_t blobs_read;
    /** The objects git could not read in the repos read, each counted once per repo; the rest of each repo is read. */
    size_t objects_unreadable;
    /** Per extractor, in the order of tarn_extractors, the constructs it met and could not read. */
    size_t unread[TARN_EXTRACTOR_COUNT + 1];
    /** The repos whose `git fetch` failed under `--fetch`, by key; each is still read at the refs it has. */
    string_list fetches_failed;
} tarn_index_summary;

/** The globs the store excludes, each matched against `<repo>/<path>`, into globs, which the caller frees. */
void tarn_index_excludes(tarn_store *store, string_list *globs);
/**
 * Remembers the globs the store excludes from every later read, `index` and a read command's freshening alike. When
 * they differ from those remembered, every repo is read again at its next index, so a newly excluded file is forgotten
 * and a newly admitted one read. Returns 1 when they changed, 0 when not, -1 when the store refused.
 */
int tarn_index_set_excludes(tarn_store *store, const string_list *globs);

/** Frees what a summary holds beyond its counts. */
void tarn_index_summary_free(tarn_index_summary *summary);

/**
 * Indexes every repo of the layout, each in one transaction: a repo whose refs did not move since the last run is not
 * read again, and of one that moved only the files whose blob changed are. Repos the layout no longer holds are
 * forgotten. Returns 0, or -1 when the store refused a write.
 */
int tarn_index_root(tarn_store *store, const tarn_layout *layout, const tarn_index_options *options,
                    tarn_index_summary *summary);

/**
 * Indexes one repo already known to the store, at the location the store gives for it under root; what a read command
 * runs for a repo whose refs moved.
 */
int tarn_index_known_repo(tarn_store *store, const char *root, const char *repo, const tarn_index_options *options,
                          tarn_index_summary *summary);

/**
 * Indexes the one repo of a layout read for its org alone: the org's folders are stored beside every other org's, and
 * no repo outside the layout is forgotten.
 */
int tarn_index_placed_repo(tarn_store *store, const tarn_layout *layout, size_t repo,
                           const tarn_index_options *options, tarn_index_summary *summary);

/** Whether a checkout's index file was written since the store last asked git about its working tree. */
int tarn_index_time_changed(tarn_store *store, const char *repo, const char *checkout);

/** The key a layout node is stored under: its path relative to the root. */
const char *tarn_node_key(const tarn_layout_node *node);

#endif
