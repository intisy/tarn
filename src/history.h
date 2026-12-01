#ifndef TARN_HISTORY_H
#define TARN_HISTORY_H

#include "reading.h"

#include <stddef.h>

/** Whether text is a day (`YYYY-MM-DD`) or a commit id of 7 to 40 lower-case hex digits, the forms `since` takes. */
int history_since_is_valid(const char *since);
/**
 * Adds a `change` item at depth for each of the newest commits, at most limit, that changed path (the whole repo when
 * path is NULL) in the history of the commit the scope reads the repo at, newer than since when it is not NULL: after
 * that day, or not reachable from that commit. Each carries the commit, its author day, its author and its subject.
 * Asks git in the repo's first checkout, offline. Returns how many were added, or -1 when git could not say.
 */
long history_add_changes(read_context *context, const char *repo, const char *path, const char *since, size_t limit,
                         int depth);

#endif
