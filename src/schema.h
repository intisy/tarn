#ifndef TARN_SCHEMA_H
#define TARN_SCHEMA_H

#include <stddef.h>

typedef struct {
    const char *name;
    const char *kind;
    const char *extractor;
    const char *columns;
    /** A kind of one column posted at most once per name and file, its names interned in `name`. */
    int posting;
} tarn_fact_kind;

/** Whether one extractor alone emits the kind, so its rows store no extractor and its view names it. */
int tarn_fact_kind_has_one_extractor(const tarn_fact_kind *kind);

extern const tarn_fact_kind tarn_fact_kinds[];
extern const size_t tarn_fact_kind_count;

/** The tables beside the fact tables whose rows each belong to one repo, by a `repo` column; ends with NULL. */
extern const char *const tarn_repo_tables[];
/**
 * The tables read from a file's content, each row keyed by `repo`, `file` and `blob` rather than by role, so a file
 * identical at both branches is read and stored once and each role's `file` row points at it. The fact rows are keyed
 * the same way through the `content` table's id, in `fact_<name>_data`, read through the view `fact_<name>`.
 */
extern const char *const tarn_content_tables[];

/**
 * The whole schema as one script of statements, the fact tables generated from `kinds.def`, as a new string the caller
 * frees.
 */
char *tarn_schema_script(void);
/**
 * What the readers emit from an unchanged file. A file is read again only when its blob changes, so a change to an
 * extractor or to the written layer that alters what an unchanged file yields raises this by one, or an index keeps
 * the old rows for every file that did not change.
 */
#define TARN_READERS 3

/**
 * A digest of the schema script and TARN_READERS, stored in `meta` and compared on open, so any change to a table, the
 * fact kinds included, rebuilds the index without a number to keep by hand, and a change to what the readers emit
 * rebuilds it by the one number.
 */
char *tarn_schema_digest(void);

#endif
