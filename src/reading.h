#ifndef TARN_READING_H
#define TARN_READING_H

#include "answer.h"
#include "store.h"
#include "string_list.h"

#include <stdio.h>

typedef enum { READ_BRANCH_DEVELOPMENT, READ_BRANCH_DEFAULT } read_branch;

/** The options every read command takes, and the words that are not options, in order. */
typedef struct {
    int json;
    int all;
    /** `ask` only: a file shape counts the facts read from test files too. */
    int tests;
    size_t limit;
    const char *org;
    const char *repo;
    read_branch branch;
    /** Set by `show` and `open`: without a scope option, the scope is the org or repo this name starts with. */
    const char *target_name;
    const char **words;
    int word_count;
} read_options;

/**
 * An open read: the index, the root it was built from, and the scope, which is the temporary table `scope_read(repo,
 * role, org_tree, dirty)` naming each repo in scope with the role it is read at (NULL for a vendored or empty repo),
 * `org_tree` set for an org docs tree, and `scope_file(repo, file, blob, org_tree, dirty)`, the files those roles
 * hold, which content rows are joined through.
 */
typedef struct {
    tarn_store *store;
    char *cache;
    char *root;
    read_options options;
    tarn_answer answer;
} read_context;

/**
 * Parses argv after the command's name into options; `accepts_ask_options` admits `--limit <n>` and `--tests`, which
 * only `ask` takes. Returns 1, or 0 after printing usage to standard error.
 */
int read_parse_options(int argument_count, char **arguments, const char *usage, int accepts_ask_options,
                       read_options *options);
/**
 * Opens the index in the cache place, resolves the scope (the options', else the org or sub-org of the working
 * directory and its sub-orgs, else every org), re-indexes the repos in scope whose refs moved, and fills the answer's
 * scope. Returns 0, or the exit code after printing why it cannot answer.
 */
int read_open(read_context *context, const char *command, const read_options *options);
/** Writes the answer as text or JSON to out and closes everything read_open opened. */
void read_finish(read_context *context, FILE *out);
/** Closes everything read_open opened without writing. */
void read_close(read_context *context);

/** A day in UTC as `YYYY-MM-DD`, written to day, which holds 11 bytes. */
void read_format_day(long long seconds, char day[11]);
/**
 * The one key of `table` (`repo` or `org`) that name names: the key itself, else the only key ending in `/<name>`.
 * Returns it as a new string, or NULL with every candidate in candidates, which the caller frees either way.
 */
char *read_find_key(read_context *context, const char *table, const char *name, string_list *candidates);
/** The names a task may use for a repo: its key, and `<account>/<name>` from its remote when it has one. */
void read_repo_aliases(read_context *context, const char *key, string_list *aliases);
/**
 * The tasks of the queue the repo holds and those whose names carry one of the repo's aliases, open ones first, as
 * rows of identifier, state, title, repo, file and line, each queue read at its development branch else its default:
 * the queue naming a repo is often outside the scope, and spec 8.1 searches the queue for every task question. The
 * caller finalizes the statement.
 */
sqlite3_stmt *read_tasks_naming(read_context *context, const char *key, int open_only);
/** Prepares a statement on the index, NULL when SQLite refuses it. */
sqlite3_stmt *read_prepare(read_context *context, const char *sql);
/**
 * The tarn kind a reader sees for a row of `section` or `file`, aliased table, joined to `scope_read` or `scope_file`,
 * aliased scope:
 * an org docs tree's own files are current, and every file of a repo under an `archive` folder is archived.
 */
#define READ_EFFECTIVE_KIND(table, scope)                                                                              \
    "CASE WHEN '/' || " table ".repo || '/' GLOB '*/archive/*' OR '/' || " table ".repo || '/' GLOB '*/archived/*' "   \
    "THEN 'archived' WHEN " table ".tarn_kind = 'other' AND " scope ".org_tree THEN 'current' ELSE " table             \
    ".tarn_kind END"
/** Joins the content rows of a `section` aliased s to the files in scope, which scope_file aliased r holds. */
#define READ_SCOPED_SECTION " JOIN scope_file r ON r.repo = s.repo AND r.file = s.file AND r.blob = s.blob "
/**
 * Adds a fact's object: shown as itself, or, for a computed fact, as `computed at <where>` and its expression text,
 * with the JSON fields `computed_at` and `expression` beside `object` (spec 6.4 step 5).
 */
void read_add_fact_object(answer_item *item, const char *object, const char *resolution, const char *where);
/** The value of the column named name in a row whose kind columns, named by columns, start at first; NULL if none. */
const char *read_column_value(const char *columns, const char *name, sqlite3_stmt *row, int first);
/** Adds a repo's purpose sentence, or, when it has none, `purpose_missing` shown as `(no purpose sentence)`. */
void read_add_purpose(answer_item *item, const char *name, const char *purpose);
/** Whether a repo in scope has uncommitted changes. */
int read_repo_dirty(read_context *context, const char *repo);

#endif
