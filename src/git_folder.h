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

#endif
