#ifndef TARN_UPGRADE_H
#define TARN_UPGRADE_H

#include "snapshot.h"
#include "string_list.h"

typedef struct {
    /** The intisy/tarn commit the workflow callers are pinned to afterwards, 40 hexadecimal characters. */
    const char *standard_ref;
    int write;
    /** Required for an org tree, whose org-repos block renders each repo's purpose from the snapshot. */
    const repos_snapshot *snapshot;
    const char *repository;
} upgrade_options;

/**
 * One line per change, in the order they are applied: `version <path> tarn <n>`, `pin <workflow> <commit>`,
 * `remove <source README>`, `edit docs/README.md`, `regenerate <path>`; `nothing to change` when the tree has moved
 * already. blocking names the path a failed write is about.
 */
typedef struct {
    string_list lines;
    char *blocking;
} upgrade_outcome;

enum {
    UPGRADE_DONE = 0,
    UPGRADE_NOT_A_FOLDER = -1,
    UPGRADE_NOT_A_TREE = -2,
    UPGRADE_VERSION_NEWER = -3,
    UPGRADE_SNAPSHOT_NEEDED = -4,
    UPGRADE_SNAPSHOT_REFUSED = -5,
    UPGRADE_REPOSITORY_UNKNOWN = -6,
    UPGRADE_UNWRITABLE = -7
};

void upgrade_outcome_init(upgrade_outcome *outcome);
void upgrade_outcome_free(upgrade_outcome *outcome);

/**
 * Plans the move of the docs tree at repo_root from version 1 to the version this checker reads (spec section 12),
 * and with options->write applies it: the version line, the pin of every `check-docs.yml` caller under
 * `.github/workflows`, the removal of every source README that holds only a skeleton or only child lines and has no
 * kept doc below it, the `source/` line of `docs/README.md` when the whole mirror goes, and every generated block
 * regenerated, so an org-repos block renders the purposes and keeps no text. Applied twice it changes nothing.
 */
int upgrade_tree(const char *repo_root, const upgrade_options *options, upgrade_outcome *outcome);

#endif
