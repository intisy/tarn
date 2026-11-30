#include "branches.h"

#include "git_log.h"
#include "memory.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

static const char remote_prefix[] = "refs/remotes/origin/";
static const char local_prefix[] = "refs/heads/";

static char *joined(const char *prefix, const char *name) {
    char *text = memory_allocate(strlen(prefix) + strlen(name) + 1);
    strcpy(text, prefix);
    strcat(text, name);
    return text;
}

static void count_ahead(const char *checkout, const git_folders *folders, tarn_branch_choice *choice) {
    char *local_ref = joined(local_prefix, choice->branch);
    char local[GIT_COMMIT_LENGTH + 1];
    if (git_ref_resolve(folders, local_ref, local) == 0 && strcmp(local, choice->commit) != 0) {
        long ahead = git_commits_ahead(checkout, local, choice->commit);
        choice->ahead = ahead > 0 ? ahead : 0;
    }
    free(local_ref);
}

/** Reads ref into the next choice; returns 1 when it resolved, 0 when the ref does not exist. */
static int add_choice(tarn_branch_choices *choices, const git_folders *folders, const char *role, const char *branch,
                      const char *ref, const char *source) {
    tarn_branch_choice *choice = &choices->items[choices->count];
    if (git_ref_resolve(folders, ref, choice->commit) != 0) {
        return 0;
    }
    choice->role = role;
    choice->branch = memory_copy_string(branch);
    choice->ref = memory_copy_string(ref);
    choice->source = source;
    choice->ahead = 0;
    choice->fetched_at = strcmp(source, "remote") == 0 ? git_last_fetch_time(folders) : 0;
    choices->count++;
    return 1;
}

/** The remote ref of branch when the mode reads remotes and it exists, else its local branch. */
static int add_branch(tarn_branch_choices *choices, const git_folders *folders, tarn_branch_mode mode, const char *role,
                      const char *branch) {
    char *remote_ref = joined(remote_prefix, branch);
    char *local_ref = joined(local_prefix, branch);
    int added = (mode == TARN_BRANCHES_REMOTE && add_choice(choices, folders, role, branch, remote_ref, "remote")) ||
                add_choice(choices, folders, role, branch, local_ref, "local");
    free(remote_ref);
    free(local_ref);
    return added;
}

/** The default branch's name: the one origin/HEAD names when reading remotes, else the one HEAD has checked out. */
static char *default_branch_name(const git_folders *folders, tarn_branch_mode mode) {
    char *target = mode == TARN_BRANCHES_REMOTE ? git_ref_symbolic_target(folders, "refs/remotes/origin/HEAD") : NULL;
    char *name = NULL;
    if (target != NULL && text_starts_with(target, remote_prefix)) {
        name = memory_copy_string(target + sizeof remote_prefix - 1);
    }
    free(target);
    if (name == NULL) {
        target = git_ref_symbolic_target(folders, "HEAD");
        if (target != NULL && text_starts_with(target, local_prefix)) {
            name = memory_copy_string(target + sizeof local_prefix - 1);
        }
        free(target);
    }
    return name;
}

static void add_default(tarn_branch_choices *choices, const git_folders *folders, tarn_branch_mode mode) {
    char *name = default_branch_name(folders, mode);
    if (name == NULL || !add_branch(choices, folders, mode, TARN_ROLE_DEFAULT, name)) {
        add_choice(choices, folders, TARN_ROLE_DEFAULT, "HEAD", "HEAD", "local");
    }
    free(name);
}

int tarn_branches_choose(const char *checkout, tarn_branch_mode mode, int count_commits_ahead,
                         tarn_branch_choices *choices) {
    git_folders folders;
    size_t index;
    choices->count = 0;
    if (git_folders_find(checkout, &folders) != 0) {
        return -1;
    }
    add_branch(choices, &folders, mode, TARN_ROLE_DEVELOPMENT, "development");
    add_default(choices, &folders, mode);
    for (index = 0; count_commits_ahead && index < choices->count; index++) {
        if (strcmp(choices->items[index].source, "remote") == 0) {
            count_ahead(checkout, &folders, &choices->items[index]);
        }
    }
    git_folders_free(&folders);
    return 0;
}

void tarn_branch_choices_free(tarn_branch_choices *choices) {
    size_t index;
    for (index = 0; index < choices->count; index++) {
        free(choices->items[index].branch);
        free(choices->items[index].ref);
    }
    choices->count = 0;
}
