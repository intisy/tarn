#ifndef TARN_WRITTEN_H
#define TARN_WRITTEN_H

#include "store.h"

#include <stddef.h>

/** One Markdown file of one repo at one blob, its content as git holds it. */
typedef struct {
    const char *repo;
    const char *blob;
    const char *path;
    const char *content;
    size_t length;
} tarn_written_source;

#define TARN_KIND_CURRENT "current"
#define TARN_KIND_RECORD "record"
#define TARN_KIND_SUPERSEDED "superseded"
#define TARN_KIND_ARCHIVED "archived"
#define TARN_KIND_OTHER "other"

/**
 * The tarn kind of a Markdown file by its path, which ranks it: under an `archive` or `archived` folder it is archived,
 * `TASKS.md`, `DECISIONS.md`, `HANDOFF.md`, `FAQ.md` or one under `plans/`, `specs/` or `records/` a record, one under
 * `docs/` or at the repo root current, and anything else other. `RULES.md`, `TRAPS.md` and `CLAUDE.md` sit in an org
 * tree's records half but are current: a rule that stops applying is deleted. A record whose status line says it is
 * superseded is indexed as superseded, which only its content can tell.
 */
const char *tarn_written_kind(const char *path);
/** Whether the written layer reads a file: Markdown, except `CONTENT.md`, a format another project defines. */
int tarn_written_reads(const char *path);
/**
 * Indexes a file's sections into the full-text table, its links, the `explains` of a `docs/source/` README, and, by
 * the file's name, the tasks of `TASKS.md`, the decisions of `DECISIONS.md` or the entries of `FAQ.md`, whose
 * questions are never ranked as sections.
 */
void tarn_written_index(tarn_store *store, const tarn_written_source *source);
/**
 * Inserts one link row; `relation` is `links-to`, `explains`, `answers` (an FAQ entry's answer targets) or
 * `superseded-by` (the replacement a superseded record's status line names).
 */
void tarn_written_insert_link(tarn_store *store, const tarn_written_source *source, size_t line, const char *target,
                              const char *relation);
/** The first sentence of a README's first paragraph as a new string, or NULL when it has none or reads `to write`. */
char *tarn_written_purpose(const char *content, size_t length);

#endif
