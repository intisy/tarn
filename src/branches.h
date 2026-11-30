#ifndef TARN_BRANCHES_H
#define TARN_BRANCHES_H

#include "git_refs.h"

#include <stddef.h>

/** Read every repo at its remote refs as last fetched (the default), or at its local branches (`--branch local`). */
typedef enum { TARN_BRANCHES_REMOTE, TARN_BRANCHES_LOCAL } tarn_branch_mode;

/** One branch a repo is read at: the role it plays, the ref read, and where it came from. */
typedef struct {
    const char *role;
    char *branch;
    char *ref;
    char commit[GIT_COMMIT_LENGTH + 1];
    /** "remote" or "local". */
    const char *source;
    /** Commits the local branch of the same name has beyond the remote ref, or 0. */
    long ahead;
    long long fetched_at;
} tarn_branch_choice;

typedef struct {
    tarn_branch_choice items[2];
    size_t count;
} tarn_branch_choices;

#define TARN_ROLE_DEVELOPMENT "development"
#define TARN_ROLE_DEFAULT "default"

/**
 * The branches a checkout is read at (spec 5.6): its development branch where it has one and its default branch, from
 * the remote refs of the last fetch, else from the local branch of that name, else HEAD; never the working tree. Refs
 * are read from the git folders, and git runs only to count local commits ahead, when count_commits_ahead is set and
 * the local branch differs. Returns 0, or -1 when the checkout's git folder cannot be read.
 */
int tarn_branches_choose(const char *checkout, tarn_branch_mode mode, int count_commits_ahead,
                         tarn_branch_choices *choices);
void tarn_branch_choices_free(tarn_branch_choices *choices);

#endif
