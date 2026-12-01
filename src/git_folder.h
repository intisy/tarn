#ifndef TARN_GIT_FOLDER_H
#define TARN_GIT_FOLDER_H

/**
 * Where a checkout's git data lives: its own folder (HEAD, the index) and the common folder (config, refs, objects),
 * which differ for a worktree and are the same for a plain checkout or a submodule.
 */
typedef struct {
    char *own;
    char *common;
} git_folders;

/** Reads `<checkout>/.git`, a folder or a `gitdir:` file; returns 0, or -1 when the checkout has no readable one. */
int git_folders_find(const char *checkout, git_folders *folders);
void git_folders_free(git_folders *folders);
/**
 * When the checkout's index file was last written, in seconds, or 0 when it has none. Staging, committing and a
 * status that refreshes the index all write it, which is the cheap signal that the working tree may have changed.
 */
long long git_index_time(const char *checkout);

#endif
