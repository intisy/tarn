#ifndef TARN_RULE_BUDGET_H
#define TARN_RULE_BUDGET_H

#include "context.h"

#define RULES_BUDGET_TOP_ORG_BYTES 6144
#define RULES_BUDGET_ORG_BYTES 8192

/**
 * `rules-over-budget`: the `RULES.md` of an org docs tree is larger than its layer's budget, 6 KiB for the top org and
 * 8 KiB for any other. `budget-layer-unread`: the listing did not say which the org is, so the tree is held to 8 KiB
 * and the note is raised when the file is over the top org's budget.
 */
void rule_budget_check(const check_context *context);

#endif
