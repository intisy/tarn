#ifndef TARN_CONTEXT_H
#define TARN_CONTEXT_H

#include "ignore.h"
#include "org_layer.h"
#include "report.h"
#include "snapshot.h"
#include "string_list.h"

typedef enum { TREE_REPO, TREE_ORG } tree_kind;

/** The anonymous probes of one check, each repo asked once. */
typedef struct probe_cache probe_cache;

/** What every rule module needs to know about the tree being checked. */
typedef struct {
    const char *repo_root;
    tree_kind kind;
    const char *descent_root;
    ignore_rules ignore;
    string_list code_folders;
    /**
     * The org's repos, from a snapshot file or from naula, NULL when neither gave them; self is the checked repo's
     * line, or a line of its own visibility as an anonymous probe found it, NULL when that is unknown.
     */
    const repos_snapshot *snapshot;
    const snapshot_repo *self;
    /** A folder inside no repo that probes run git from, NULL when this check probes nothing. */
    const char *quiet_folder;
    probe_cache *probes;
    org_layer layer;
    report *out;
} check_context;

#endif
