#ifndef TARN_GIT_BATCH_H
#define TARN_GIT_BATCH_H

#include "git_refs.h"
#include "string_list.h"

#include <stddef.h>

typedef struct {
    char *path;
    /** The key the file's content is stored under: its blob id, or a digest of it and the part of the tree read with it. */
    char blob[GIT_COMMIT_LENGTH + 1];
    /** The id git reads the content by: the blob, or for a submodule the commit it records. */
    char object[GIT_COMMIT_LENGTH + 1];
    /** A submodule's entry, whose object is a commit of another repo and has no content here. */
    int gitlink;
} git_tree_entry;

typedef struct {
    git_tree_entry *items;
    size_t count;
    /** The ids of the subtrees git could not read, whose files are left out. */
    string_list unreadable;
} git_tree;

/**
 * Every blob and submodule entry of a commit's tree with its path, sorted by path, by one `git ls-tree -r -z`; when
 * that fails, folder by folder, leaving out each subtree git cannot read. Returns 0, or -1 when git failed for the
 * commit's own tree.
 */
int git_tree_read(const char *checkout, const char *commit, git_tree *tree);
void git_tree_free(git_tree *tree);

typedef void (*git_blob_reader)(void *context, const char *blob, const char *content, size_t length);

/**
 * Reads the given blobs by `git cat-file --batch`, whose input is written to input_path first, and hands each to reader
 * in the order git answers. A blob git answers as missing, or stops at, is added to unreadable and the rest are read
 * by a further run. Returns 0, or -1 when git could not be run or stopped twice in a row without answering at all.
 */
int git_blobs_read(const char *checkout, const string_list *blobs, const char *input_path, git_blob_reader reader,
                   void *context, string_list *unreadable);

#endif
