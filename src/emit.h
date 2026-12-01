#ifndef TARN_EMIT_H
#define TARN_EMIT_H

#include "extractor.h"
#include "store.h"

#include <stddef.h>

/** Opens an emitter writing facts into the store's fact tables, one statement per kind prepared when first used. */
tarn_emit *tarn_emit_open(tarn_store *store);
void tarn_emit_close(tarn_emit *emit);

/**
 * Points the emitter at one file's content and the extractor reading it: every fact emitted until the next call
 * carries them, and the count of constructs the extractor could not read starts again at zero.
 */
void tarn_emit_begin(tarn_emit *emit, const char *repo, const char *file, const char *blob, const char *extractor);

/**
 * One fact of kind at line, values holding the kind's own columns in the order `kinds.def` names them, NULL for one
 * without a value. Returns 0, or -1 for a kind that does not exist, a kind whose `kinds.def` line does not name the
 * extractor emitting it, or a write the store refused.
 */
int tarn_emit_fact(tarn_emit *emit, const char *kind, size_t line, const char *const *values);

/** Counts one construct the extractor met and could not read, so the summary can say what was left out. */
void tarn_emit_unread(tarn_emit *emit);
size_t tarn_emit_unread_count(const tarn_emit *emit);

#endif
