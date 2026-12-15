#include "rule_on_demand.h"

#include "path.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

#define ON_DEMAND_FILE "TRAPS.md"
#define RULES_FILE "RULES.md"

static int names_on_demand_file(const char *target, size_t length) {
    size_t file_length = strlen(ON_DEMAND_FILE);
    if (length < file_length || strncmp(target + length - file_length, ON_DEMAND_FILE, file_length) != 0) {
        return 0;
    }
    return length == file_length || target[length - file_length - 1] == '/';
}

static int span_names_file(const char *span, size_t length) {
    size_t file_length = strlen(ON_DEMAND_FILE);
    size_t start;
    for (start = 0; start + file_length <= length; start++) {
        if (strncmp(span + start, ON_DEMAND_FILE, file_length) == 0) {
            return 1;
        }
    }
    return 0;
}

static int line_links_file(const char *line) {
    size_t position = 0;
    markdown_link link;
    while (markdown_next_link(line, &position, &link)) {
        if (names_on_demand_file(link.target, link.length)) {
            return 1;
        }
    }
    return 0;
}

static int line_has_code_span_naming_file(const char *line) {
    const char *opening = strchr(line, '`');
    while (opening != NULL) {
        const char *closing = strchr(opening + 1, '`');
        if (closing == NULL) {
            return 0;
        }
        if (span_names_file(opening + 1, (size_t)(closing - opening - 1))) {
            return 1;
        }
        opening = strchr(closing + 1, '`');
    }
    return 0;
}

static int rules_name_on_demand_file(const text_document *rules) {
    unsigned char *fenced = text_fenced_lines(rules);
    size_t index;
    int named = 0;
    for (index = 0; index < rules->count && !named; index++) {
        const char *line = rules->lines[index].text;
        if (fenced == NULL || !fenced[index]) {
            named = line_links_file(line) || line_has_code_span_naming_file(line);
        }
    }
    free(fenced);
    return named;
}

void rule_on_demand_check(const check_context *context) {
    path_state on_demand = path_lookup_exact(context->repo_root, ON_DEMAND_FILE);
    char *rules_path;
    text_document rules;
    int named = 0;
    if (context->kind != TREE_ORG || on_demand != PATH_FILE) {
        return;
    }
    rules_path = path_on_disk(context->repo_root, RULES_FILE);
    if (text_document_load(rules_path, &rules) == 0) {
        named = rules_name_on_demand_file(&rules);
        text_document_free(&rules);
    }
    free(rules_path);
    if (!named) {
        report_add(context->out, SEVERITY_WARNED, ON_DEMAND_FILE, 0, "on-demand-unnamed",
                   "%s names %s by neither a link nor a code span, so no session knows when to read it", RULES_FILE,
                   ON_DEMAND_FILE);
    }
}
