#ifndef TARN_RULE_ON_DEMAND_H
#define TARN_RULE_ON_DEMAND_H

#include "context.h"

/**
 * `on-demand-unnamed`: an org docs tree holds a `TRAPS.md` its `RULES.md` never names, by a Markdown link or a code
 * span. The file is read only on demand, so a rule that does not point to it leaves no session knowing when to read it.
 */
void rule_on_demand_check(const check_context *context);

#endif
