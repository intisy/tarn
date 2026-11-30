#ifndef TARN_FRESHEN_H
#define TARN_FRESHEN_H

#include "indexer.h"
#include "store.h"
#include "string_list.h"

/** The repos a command answers about, by their keys in the store; an empty list means every repo the store knows. */
typedef struct {
    string_list repos;
} tarn_scope;

/**
 * What every read command runs first: the refs of each repo in scope are read from its git folder, no process started,
 * and the repos whose refs moved since they were indexed are indexed again before the answer is computed. Returns 0, or
 * -1 when the store knows no root.
 */
int tarn_freshen(tarn_store *store, const tarn_scope *scope, const tarn_index_options *options,
                 tarn_index_summary *summary);

#endif
