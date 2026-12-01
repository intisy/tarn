#ifndef TARN_EXTRACT_HELPERS_H
#define TARN_EXTRACT_HELPERS_H

#include "lexer.h"

#include <stddef.h>

/** The `<account>/<name>` a repository URL points at, as a new string, or NULL when the URL names no account. */
char *extract_repo_target(const char *url);
/** Whether text is a commit id: 7 to 40 lowercase hex digits. */
int extract_is_commit(const char *text);
/** A token's text as a new string. */
char *extract_token_text(const lexer_token *token);
/** Whether a file's base name equals name, or ends with suffix when name is NULL. */
int extract_path_named(const char *path, const char *name, const char *suffix);
/** The note a pin carries when its ref is not a commit: `ref <ref>, not a commit`, or `no ref` when ref is NULL. */
char *extract_ref_note(const char *ref);

#endif
