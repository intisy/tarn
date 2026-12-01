#include "org_repos.h"

#include "hosts.h"
#include "memory.h"
#include "snapshot.h"
#include "text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char github_url[] = "https://github.com/";
static const char not_following[] = " (does not follow tarn yet)";
static const char no_purpose[] = "(no purpose sentence)";

typedef struct {
    const char *name;
    size_t name_length;
    const char *text;
} org_line;

static int parse_org_line(const char *line, org_line *out) {
    const char *name_end;
    const char *target;
    if (strncmp(line, "- [", 3) != 0) {
        return 0;
    }
    out->name = line + 3;
    name_end = strstr(out->name, "](");
    if (name_end == NULL) {
        return 0;
    }
    out->name_length = (size_t)(name_end - out->name);
    target = name_end + 2;
    if (strncmp(target, github_url, sizeof github_url - 1) != 0) {
        return 0;
    }
    target += sizeof github_url - 1;
    if (strncmp(target, out->name, out->name_length) != 0 || strncmp(target + out->name_length, ") - ", 4) != 0) {
        return 0;
    }
    out->text = target + out->name_length + 4;
    return snapshot_is_repo_name(out->name, out->name_length) && out->text[0] != '\0' && out->text[0] != ' ';
}

int org_repos_is_line(const char *line) {
    org_line parsed;
    return parse_org_line(line, &parsed);
}

char *org_repos_line_name(const char *line) {
    org_line parsed;
    if (!parse_org_line(line, &parsed)) {
        return NULL;
    }
    return memory_copy_bytes(parsed.name, parsed.name_length);
}

int org_repos_is_listed(const check_context *context, const snapshot_repo *repo) {
    const snapshot_repo *self = context->self;
    return !repo->archived && repo != self && snapshot_same_owner(repo, self) &&
           (self->visibility == VISIBILITY_PRIVATE || repo->visibility == VISIBILITY_PUBLIC);
}

static int compare_repos(const void *left, const void *right) {
    return strcmp((*(const snapshot_repo *const *)left)->full_name, (*(const snapshot_repo *const *)right)->full_name);
}

/**
 * The purpose as plain text in a Markdown line: no control character, and `<`, `[` and `]` escaped, so a sentence
 * another repo wrote cannot open a tag or a link in this one.
 */
static char *plain_purpose(const char *purpose) {
    char *stripped = memory_copy_string(purpose);
    char *plain = memory_allocate(strlen(purpose) * 2 + 1);
    size_t length = 0;
    const char *scan;
    hosts_strip_controls(stripped);
    for (scan = stripped; *scan != '\0'; scan++) {
        if (*scan == '<' || *scan == '[' || *scan == ']') {
            plain[length++] = '\\';
        }
        plain[length++] = *scan;
    }
    plain[length] = '\0';
    free(stripped);
    return plain;
}

static char *format_line(const snapshot_repo *repo) {
    const char *marker = repo->follows ? "" : not_following;
    char *text = repo->purpose != NULL ? plain_purpose(repo->purpose) : memory_copy_string(no_purpose);
    if (text[0] == '\0') {
        free(text);
        text = memory_copy_string(no_purpose);
    }
    int length = snprintf(NULL, 0, "- [%s](%s%s) - %s%s", repo->full_name, github_url, repo->full_name, text, marker);
    char *line;
    if (length < 0) {
        abort();
    }
    line = memory_allocate((size_t)length + 1);
    if (snprintf(line, (size_t)length + 1, "- [%s](%s%s) - %s%s", repo->full_name, github_url, repo->full_name, text,
                 marker) != length) {
        abort();
    }
    free(text);
    return line;
}

void org_repos_lines(const check_context *context, string_list *out) {
    const repos_snapshot *snapshot = context->snapshot;
    const snapshot_repo **listed = memory_allocate((snapshot->count + 1) * sizeof *listed);
    size_t count = 0;
    size_t index;
    for (index = 0; index < snapshot->count; index++) {
        if (org_repos_is_listed(context, &snapshot->repos[index])) {
            listed[count++] = &snapshot->repos[index];
        }
    }
    if (count > 1) {
        qsort(listed, count, sizeof *listed, compare_repos);
    }
    for (index = 0; index < count; index++) {
        char *line = format_line(listed[index]);
        string_list_push(out, line);
        free(line);
    }
    free(listed);
}
