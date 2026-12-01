#ifndef TARN_TARGET_H
#define TARN_TARGET_H

#include "reading.h"

typedef enum { TARGET_ORG, TARGET_REPO, TARGET_FOLDER, TARGET_FILE, TARGET_SECTION } tarn_target_kind;

/** What a name given to `show` or `open` stands for. */
typedef struct {
    tarn_target_kind kind;
    /** The org's or the repo's key. */
    char *key;
    /** Inside the repo, for a folder, a file or a section. */
    char *path;
    /** The section's first line and title. */
    long long line;
    char *title;
} tarn_target;

/**
 * Resolves a name: an org or repo key (or the only key ending in `/<name>`), a repo key followed by a folder or file
 * path, and a file followed by `#<heading>` or `:<line>` for one section. Returns 0, or the exit code after printing
 * why the name stands for nothing.
 */
int tarn_target_resolve(read_context *context, const char *name, tarn_target *target);
/** Like tarn_target_resolve, printing nothing when the name stands for nothing. */
int tarn_target_find(read_context *context, const char *name, tarn_target *target);
void tarn_target_free(tarn_target *target);
/** The role the scope reads a repo at, as a new string, or NULL when the repo is not in scope. */
char *tarn_target_role(read_context *context, const char *repo);
/** The repo's first location relative to the root, as a new string, or NULL. */
char *tarn_target_location(read_context *context, const char *repo);

#endif
