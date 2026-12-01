#ifndef TARN_RULE_NAME_GONE_H
#define TARN_RULE_NAME_GONE_H

#include "context.h"

/**
 * `name-gone` (spec section 10): a name a descent doc carries in backticks, a path or an identifier, that the repo held
 * at the commit `git blame` gives for the line and no longer holds at HEAD. A path, or an identifier a header declared,
 * is the repo's own and refused; an identifier the repo only referenced is another repo's and warned. A name the repo
 * never held is an ordinary word and passes, as does a line not committed yet. Nothing is checked in a tree that is
 * not a checkout, and a shallow clone is skipped with one warning, since its one commit dates every line alike.
 * @implNote Presence is read from the check's own index in temporary_folder: the tree of each commit, and the
 * identifiers of the files that hold a looked-for name as a word, read by the identifier extractor so a name in a
 * comment or string is no identifier. A link needs no such rule, since a link to a gone file is already a dead link.
 */
void rule_name_gone_check(const check_context *context, const char *temporary_folder);

#endif
