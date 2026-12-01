#ifndef TARN_WALK_H
#define TARN_WALK_H

#include "context.h"

/** Fills context->code_folders with every source folder that holds code, the repo root as "". */
void walk_find_code_folders(check_context *context);
/** The source folder a docs folder mirrors, "" for docs/source itself, or NULL when it is not under docs/source. */
const char *walk_mirrored_folder(const check_context *context, const char *folder);
void walk_descent_tree(check_context *context);
/** Every README and prose file of the descent tree, records and refused kinds left out, depth first by byte order. */
void walk_descent_docs(const check_context *context, string_list *paths);
/** Refuses every code-holding source folder that has no doc folder under docs/source/. */
void walk_check_mirror_complete(check_context *context);

#endif
