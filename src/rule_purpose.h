#ifndef TARN_RULE_PURPOSE_H
#define TARN_RULE_PURPOSE_H

#include "context.h"

/**
 * `purpose-missing`: the tree's top README (`docs/README.md` of a repo tree, the root `README.md` of an org tree)
 * opens with no purpose sentence, or with `to write`. Its first sentence is the one owned copy of the purpose, which
 * org-repos blocks and `tarn map` show, so a tree without one shows a gap there.
 */
void rule_purpose_check(const check_context *context);

#endif
