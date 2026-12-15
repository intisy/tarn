#include "rule_budget.h"

#include "directory.h"
#include "path.h"
#include "rules_file.h"

#include <stdlib.h>

static size_t budget_of(org_layer layer) {
    return layer == ORG_LAYER_TOP ? RULES_BUDGET_TOP_ORG_BYTES : RULES_BUDGET_ORG_BYTES;
}

static size_t count_without_carriage_returns(const char *content, size_t length) {
    size_t counted = 0;
    size_t index;
    for (index = 0; index < length; index++) {
        counted += content[index] != '\r';
    }
    return counted;
}

static int read_size(const check_context *context, size_t *size) {
    char *path = path_on_disk(context->repo_root, RULES_FILE);
    char *content;
    size_t length;
    int failed = directory_read_file(path, &content, &length);
    free(path);
    if (failed == 0) {
        *size = count_without_carriage_returns(content, length);
        free(content);
    }
    return failed;
}

void rule_budget_check(const check_context *context) {
    size_t size;
    size_t budget = budget_of(context->layer);
    if (context->kind != TREE_ORG || path_lookup_exact(context->repo_root, RULES_FILE) != PATH_FILE ||
        read_size(context, &size) != 0) {
        return;
    }
    if (size > budget) {
        report_add(context->out, SEVERITY_REFUSED, RULES_FILE, 0, "rules-over-budget",
                   "%zu bytes, over the budget of %zu", size, budget);
    }
    if (context->layer == ORG_LAYER_UNREAD && size > RULES_BUDGET_TOP_ORG_BYTES) {
        report_add(context->out, SEVERITY_WARNED, RULES_FILE, 0, "budget-layer-unread",
                   "the listing of the org does not say whether it has a parent, so the tree is held to the org "
                   "budget of %d bytes and not the top org's %d",
                   RULES_BUDGET_ORG_BYTES, RULES_BUDGET_TOP_ORG_BYTES);
    }
}
