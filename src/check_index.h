#ifndef TARN_CHECK_INDEX_H
#define TARN_CHECK_INDEX_H

#include "string_list.h"

/**
 * The index one `tarn check` builds of the repo it checks, alone, in a new folder under the temporary folder, and
 * deletes when it closes: the trees of the commits it reads and the identifiers of the files it reads at them. It
 * never opens the cache place, so a check never depends on a developer's index (spec 5.7).
 */
typedef struct check_index check_index;

/** How a name stands in the identifier index at a commit. */
typedef enum { NAME_ABSENT, NAME_REFERENCED, NAME_DECLARED } name_presence;

/** Makes the folder and opens the index for the checkout; NULL when neither can be made. */
check_index *check_index_open(const char *temporary_folder, const char *checkout);
/** Closes the index and deletes its folder. */
void check_index_close(check_index *index);
/** Reads the tree of commit, once per commit; returns 0, or -1 when git cannot read it. */
int check_index_read_tree(check_index *index, const char *commit);
/**
 * Whether the tree of commit, read before, holds name as a path: a file or folder from the repo root, or the end of
 * one after a `/`, so `check-docs.yml` names `.github/workflows/check-docs.yml`.
 */
int check_index_has_path(check_index *index, const char *commit, const char *name);
/**
 * Reads, through the identifier extractor, every code file of commit's tree that holds one of names as a word, so the
 * identifier index answers for those names at that commit. Returns 0, or -1 when git cannot be asked.
 */
int check_index_read_names(check_index *index, const char *commit, const string_list *names);
/**
 * Whether a file of commit's tree posts name as an identifier, NAME_DECLARED when a header does; ask after
 * check_index_read_names covered the name.
 */
name_presence check_index_name(check_index *index, const char *commit, const char *name);

#endif
