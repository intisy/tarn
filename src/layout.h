#ifndef TARN_LAYOUT_H
#define TARN_LAYOUT_H

#include "remote.h"
#include "string_list.h"

#include <stddef.h>

typedef enum { LAYOUT_ORG, LAYOUT_SUB_ORG, LAYOUT_GROUP, LAYOUT_REPO } tarn_layout_kind;

/** Which rule of the folder convention (spec 5.4) made a folder what it is. */
typedef enum {
    LAYOUT_BY_FAMILY,
    LAYOUT_BY_DOCS_TREE,
    LAYOUT_BY_ACCOUNT_NAME,
    LAYOUT_BY_GROUP,
    LAYOUT_BY_CHECKOUT
} tarn_layout_reason;

#define LAYOUT_NO_PARENT ((size_t)-1)

typedef struct {
    tarn_layout_kind kind;
    tarn_layout_reason reason;
    /** Relative to the root with forward slashes; a repo's first location. */
    char *path;
    char *name;
    size_t parent;
    /** The nearest enclosing org or sub-org of a repo or group, LAYOUT_NO_PARENT for an org and for a root repo. */
    size_t owner;
    /**
     * A repo under a grouping folder named `vendor`: someone else's code kept beside ours, listed with its remote and
     * never indexed.
     */
    int vendored;
    tarn_remotes remotes;
    /** Every checkout of one repo, the first being path; a repo is one by its root commit and its remote. */
    string_list locations;
    /** The repo's own account when it is not its owner's, else NULL. */
    char *account_differs;
} tarn_layout_node;

typedef struct {
    char *root;
    tarn_layout_node *nodes;
    size_t count;
} tarn_layout;

/**
 * Reads the orgs, sub-orgs, groups and repos under root by the folder convention, never following a link and never
 * looking inside a checkout except a direct child of the root that holds further checkouts. Returns 0, or -1 when root
 * is not a folder.
 */
int tarn_layout_read(const char *root, tarn_layout *layout);
/**
 * Reads one direct child of the root, an org or a root checkout, by the same convention, so a new clone is placed
 * without walking every other org.
 */
int tarn_layout_read_org(const char *root, const char *org, tarn_layout *layout);
void tarn_layout_free(tarn_layout *layout);
const char *tarn_layout_kind_name(tarn_layout_kind kind);
const char *tarn_layout_reason_name(tarn_layout_reason reason);
/** One line per node, indented two spaces per level: `<kind> <path> (<reason>)`, and a repo's markers. */
void tarn_layout_describe(const tarn_layout *layout, string_list *lines);

/** Whether a folder is a checkout: it holds `.git`, a folder or a worktree's file. */
int tarn_is_checkout(const char *folder);

/**
 * The root a command works on: given (made absolute, and remembered in the state folder) when not NULL, else the
 * remembered one, else the nearest ancestor of working_directory outside every checkout with a grouping child that
 * holds checkouts. Returns 0, or -1 when none is found.
 */
int tarn_root_resolve(const char *given, const char *working_directory, const char *state_folder, char **root);
/** An absolute path with forward slashes and no `.` or `..` parts, relative ones taken against base. */
char *tarn_absolute_path(const char *base, const char *path);

#endif
