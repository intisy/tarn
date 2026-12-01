#ifndef TARN_SCHEMA_H
#define TARN_SCHEMA_H

#include "string_list.h"

#include <stddef.h>

typedef struct {
    const char *name;
    const char *kind;
    const char *extractor;
    const char *columns;
} tarn_fact_kind;

extern const tarn_fact_kind tarn_fact_kinds[];
extern const size_t tarn_fact_kind_count;

/** The tables beside the fact tables whose rows each belong to one repo, by a `repo` column; ends with NULL. */
extern const char *const tarn_repo_tables[];
/**
 * The tables read from a file's content, each row keyed by `repo`, `file` and `blob` rather than by role, so a file
 * identical at both branches is read and stored once and each role's `file` row points at it. The fact tables are
 * keyed the same way and are not listed here; tarn_content_table_names lists both.
 */
extern const char *const tarn_content_tables[];

/** Every table keyed by content, the fact tables included, as a list of new strings the caller frees. */
void tarn_content_table_names(string_list *names);

/**
 * The whole schema as one script of statements, the fact tables generated from `kinds.def`, as a new string the caller
 * frees.
 */
char *tarn_schema_script(void);
/**
 * A digest of the schema script, stored in `meta` and compared on open, so any change to a table, the fact kinds
 * included, rebuilds the index without a version number to keep by hand.
 */
char *tarn_schema_digest(void);

#endif
