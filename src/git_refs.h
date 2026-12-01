#ifndef TARN_GIT_REFS_H
#define TARN_GIT_REFS_H

#include "git_folder.h"

#define GIT_COMMIT_LENGTH 40

/**
 * Resolves a ref (`HEAD`, `refs/heads/<name>`, `refs/remotes/origin/HEAD`) to a commit id straight from the git folders,
 * following symbolic refs and reading loose refs before `packed-refs`, so no process is started. Returns 0 with the id
 * in commit, or -1 when the ref does not exist.
 */
int git_ref_resolve(const git_folders *folders, const char *ref, char commit[GIT_COMMIT_LENGTH + 1]);
/** The ref a symbolic ref points to, such as `refs/remotes/origin/main` for `refs/remotes/origin/HEAD`, or NULL. */
char *git_ref_symbolic_target(const git_folders *folders, const char *ref);
/** When the checkout last fetched, from the time of its `FETCH_HEAD`, or 0 when it never has. */
long long git_last_fetch_time(const git_folders *folders);

#endif
