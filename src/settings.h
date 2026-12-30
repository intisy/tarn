#ifndef TARN_SETTINGS_H
#define TARN_SETTINGS_H

#include "report.h"
#include "string_list.h"

#define SETTINGS_NAME "tarn.json"
/** A repo's settings, relative to its root. */
#define SETTINGS_FILE "docs/" SETTINGS_NAME

/**
 * Reads the files `surface` names, the repo's public surface, in the order written; every other member is left unread.
 * Returns 1 when all of them can be used. Otherwise each fault is refused in the report: settings that cannot be
 * read, a missing or empty `surface`, and a path that is not relative to the root, holds a character outside
 * `A-Za-z0-9._+-/`, or has a part that ends in a dot. No link in the file system is followed.
 */
int settings_read_surface(const char *repo_root, report *out, string_list *surface);

#endif
