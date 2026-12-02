#ifndef TARN_SHAPES_H
#define TARN_SHAPES_H

#include "reading.h"
#include "target.h"

/**
 * Adds one fact of a kind as a `fact` item at depth 1 from a row of tarn_pattern_sql, whose kind columns, named by
 * columns, start at the seventh.
 */
answer_item *shape_add_fact_item(read_context *context, const char *kind, const char *columns, sqlite3_stmt *row);
/**
 * Every fact of a kind in scope whose subject and object match the pattern words (`?` for any), after a `shape` item
 * named name with the count and note appended to it. Returns 1 when a fact answered.
 */
int shape_facts(read_context *context, const char *name, const char *kind, const char *subject, const char *object,
                const char *note);
/**
 * `pinned-by <repo>`: every pin in scope naming the repo, by its `<account>/<name>` or, for a pin of a sibling folder,
 * which names no account, by the folder's name, which is said, since any repo of that name would match. A computed
 * pin names no repo and is counted. Returns 1 when a pin answered.
 */
int shape_pinned_by(read_context *context, const char *repo);
/**
 * `explains <entity>`: the sections whose links lead to a repo, folder or file: a source doc that explains its folder,
 * and each section holding a link to it, from the repo's own docs or another's by its GitHub URL. Returns 1 when a
 * section answered.
 */
int shape_explains(read_context *context, const tarn_target *target);
/**
 * `changed <entity> [since <day|commit>]`: the newest commits, at most limit, that changed a repo, folder or file at
 * the commit the scope reads it at. Returns 1 when a commit answered, -1 when git could not read the history.
 */
int shape_changed(read_context *context, const tarn_target *target, const char *since, size_t limit);

/**
 * A queue question: the queues holding the tasks of each repo named (its own, else its folder's, else its org's docs
 * tree's) and of each org named, each a `queue` item with its counts and every open, active and blocked task, as
 * `show` lists them. Returns 1 when a queue answered.
 */
int shape_queue(read_context *context, const string_list *repos, const string_list *orgs);
/**
 * `reads-env [<variable>]`: every `reads-env` fact in scope naming the variable (`?` for any), each joined to the
 * reusable workflow or action its job or step `uses:`, as `<repo> passes <variable> to <uses>`. Returns 1 when a fact
 * answered.
 */
int shape_reads_env(read_context *context, const char *variable);

#endif
