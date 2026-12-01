#ifndef TARN_RULE_NAME_GONE_H
#define TARN_RULE_NAME_GONE_H

#include "context.h"

/**
 * `name-gone` (spec section 10): a name a descent doc carries in backticks, a path or an identifier, that the repo held
 * at the commit `git blame` gives for the line and no longer holds at HEAD, refused. Without a fact saying which repo
 * declares a name, any file posting it at that commit counts as holding it. An identifier is still held at HEAD while
 * any tracked file outside the docs tree carries it as a whole word. A name the repo never held is an ordinary
 * word and passes, as does a line not committed yet. Nothing is checked in a tree that is not a checkout; a shallow
 * clone, whose one commit dates every line alike, and a check without its own index are skipped with one warning.
 * @implNote Presence is read from the check's own index in temporary_folder: the tree of each commit, and the
 * identifiers of the files that hold a looked-for name as a word, read by the identifier extractor so a name in a
 * comment or string is no identifier. A link needs no such rule, since a link to a gone file is already a dead link.
 */
void rule_name_gone_check(const check_context *context, const char *temporary_folder);

#endif
