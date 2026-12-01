#ifndef TARN_GIT_LOG_H
#define TARN_GIT_LOG_H

/** The checkout's root commit (the least id when its history has several), as a new string, or NULL. */
char *git_root_commit(const char *checkout);
/** How many commits `ahead` has that `behind` lacks, or -1 when git cannot say. */
long git_commits_ahead(const char *checkout, const char *ahead, const char *behind);
/** Runs `git fetch --quiet` for every remote of the checkout; returns 0 when git succeeded. */
int git_fetch(const char *checkout);
/** Whether the working tree has uncommitted changes to tracked files; -1 when git cannot say. */
int git_is_dirty(const char *checkout);

#endif
