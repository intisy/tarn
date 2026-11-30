#ifndef TARN_GIT_BATCH_H
#define TARN_GIT_BATCH_H

#include "git_refs.h"
#include "string_list.h"

#include <stddef.h>

typedef struct {
    char *path;
    char blob[GIT_COMMIT_LENGTH + 1];
} git_tree_entry;

typedef struct {
    git_tree_entry *items;
    size_t count;
} git_tree;

/** Every blob of a commit's tree with its path, by one `git ls-tree -r -z`; returns 0, or -1 when git failed. */
int git_tree_read(const char *checkout, const char *commit, git_tree *tree);
void git_tree_free(git_tree *tree);

typedef void (*git_blob_reader)(void *context, const char *blob, const char *content, size_t length);

/**
 * Reads the given blobs by one `git cat-file --batch`, whose input is written to input_path first, and hands each to
 * reader in the order git answers. Returns 0, or -1 when git failed or answered in a form it should not.
 */
int git_blobs_read(const char *checkout, const string_list *blobs, const char *input_path, git_blob_reader reader,
                   void *context);

#endif
