#include "boundary.h"

#include "memory.h"
#include "org_facts.h"
#include "probe.h"
#include "snapshot.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static const char *const link_schemes[] = {"https://", "http://"};
static const char www_prefix[] = "www.";
static const char github_host[] = "github.com/";
static const char clone_suffix[] = ".git";

/** The private repos one line has already been refused for, so a repo named twice on a line is refused once. */
typedef struct {
    const snapshot_repo **items;
    size_t count;
} refused_repos;

typedef struct {
    const check_context *context;
    const char *path;
    size_t line;
    refused_repos refused;
} line_scan;

static int is_token_character(char character) {
    return snapshot_is_name_character(character) || character == '/';
}

/** The length of prefix when text starts with it ignoring ASCII case, or 0. */
static size_t prefix_length_ignoring_case(const char *text, const char *prefix) {
    size_t index;
    for (index = 0; prefix[index] != '\0'; index++) {
        if (tolower((unsigned char)text[index]) != tolower((unsigned char)prefix[index])) {
            return 0;
        }
    }
    return index;
}

/** The length of the `<owner>/<name>` text starts with, or 0; a sentence's final full stops are not part of it. */
static size_t repo_name_length(const char *text) {
    size_t owner = 0;
    size_t name = 0;
    while (snapshot_is_name_character(text[owner])) {
        owner++;
    }
    if (owner == 0 || text[owner] != '/') {
        return 0;
    }
    while (snapshot_is_name_character(text[owner + 1 + name])) {
        name++;
    }
    while (name > 0 && text[owner + name] == '.') {
        name--;
    }
    return name == 0 ? 0 : owner + 1 + name;
}

static int already_refused(const refused_repos *refused, const snapshot_repo *repo) {
    size_t index;
    for (index = 0; index < refused->count; index++) {
        if (refused->items[index] == repo) {
            return 1;
        }
    }
    return 0;
}

static void consider_name(line_scan *scan, const char *name, size_t length) {
    const snapshot_repo *repo = snapshot_find(scan->context->snapshot, name, length);
    if (repo == NULL || repo->visibility != VISIBILITY_PRIVATE || already_refused(&scan->refused, repo)) {
        return;
    }
    scan->refused.items = memory_resize(scan->refused.items, (scan->refused.count + 1) * sizeof *scan->refused.items);
    scan->refused.items[scan->refused.count++] = repo;
    report_add(scan->context->out, SEVERITY_REFUSED, scan->path, scan->line, "public-names-private",
               "names %s, which the snapshot marks private, in a public docs tree", repo->full_name);
}

/** The length of a pair without a clone URL's `.git`; GitHub refuses a repo name ending in `.git`, so none is lost. */
static size_t without_clone_suffix(const char *pair, size_t length) {
    size_t suffix = sizeof clone_suffix - 1;
    if (length > suffix && prefix_length_ignoring_case(pair + length - suffix, clone_suffix) == suffix) {
        return length - suffix;
    }
    return length;
}

/**
 * A path names every repo two adjacent segments of it spell, so `x/<owner>/<name>/plans` names `<owner>/<name>`, and
 * so does a clone URL, `https://github.com/<owner>/<name>.git` or `git@github.com:<owner>/<name>.git`.
 */
static void consider_segment_pairs(line_scan *scan, const char *token, size_t length) {
    const char *first = token;
    const char *end = token + length;
    const char *slash = memchr(first, '/', length);
    while (slash != NULL) {
        const char *second = slash + 1;
        const char *next_slash = memchr(second, '/', (size_t)(end - second));
        const char *pair_end = next_slash == NULL ? end : next_slash;
        size_t pair_length = without_clone_suffix(first, (size_t)(pair_end - first));
        if (snapshot_is_repo_name(first, pair_length)) {
            consider_name(scan, first, pair_length);
        }
        first = second;
        slash = next_slash;
    }
}

static void scan_tokens(line_scan *scan, const char *text) {
    size_t position = 0;
    while (text[position] != '\0') {
        size_t start = position;
        size_t end;
        if (!is_token_character(text[position])) {
            position++;
            continue;
        }
        while (is_token_character(text[position])) {
            position++;
        }
        end = position;
        while (end > start && text[end - 1] == '.') {
            end--;
        }
        consider_segment_pairs(scan, text + start, end - start);
    }
}

static void check_names(const check_context *context, const char *path, const text_line *line) {
    line_scan scan;
    scan.context = context;
    scan.path = path;
    scan.line = line->number;
    scan.refused.items = NULL;
    scan.refused.count = 0;
    scan_tokens(&scan, line->text);
    free(scan.refused.items);
}

/** The length of a `http(s)://[www.]github.com/` prefix of target, ignoring case as a browser does, or 0. */
static size_t github_prefix_length(const char *target) {
    size_t index;
    for (index = 0; index < sizeof link_schemes / sizeof link_schemes[0]; index++) {
        size_t scheme = prefix_length_ignoring_case(target, link_schemes[index]);
        if (scheme > 0) {
            size_t www = prefix_length_ignoring_case(target + scheme, www_prefix);
            size_t host = prefix_length_ignoring_case(target + scheme + www, github_host);
            return host == 0 ? 0 : scheme + www + host;
        }
    }
    return 0;
}

/** The length of the `<owner>/<name>` a GitHub link names after its prefix, or 0 for a link into none. */
static size_t linked_name_length(const char *target, size_t prefix) {
    size_t length = repo_name_length(target + prefix);
    return without_clone_suffix(target + prefix, length);
}

static int is_self(const check_context *context, const char *name, size_t length) {
    const snapshot_repo *self = context->self;
    size_t index;
    if (self == NULL || strlen(self->full_name) != length) {
        return 0;
    }
    for (index = 0; index < length; index++) {
        if (tolower((unsigned char)self->full_name[index]) != tolower((unsigned char)name[index])) {
            return 0;
        }
    }
    return 1;
}

/**
 * In a public tree, a link into a repo the org's list does not give is asked of its host anonymously: one that does
 * not answer a stranger is private or gone, which a public tree may not link to, and one that answers neither way is
 * warned, never passed as checked.
 */
static void probe_link(const check_context *context, const char *path, size_t line, const char *name) {
    int reported = 0;
    int result = org_facts_probe((check_context *)context, "github.com", name, &reported);
    if (result == PROBE_SILENT) {
        report_add(context->out, SEVERITY_REFUSED, path, line, "public-names-private",
                   "links into %s, which does not answer an anonymous git ls-remote, so it is private or gone, in a "
                   "public docs tree",
                   name);
    } else if ((result == PROBE_UNKNOWN || result == PROBE_GIT_MISSING) && !reported) {
        report_add(context->out, SEVERITY_WARNED, path, line, "link-unchecked",
                   "links into %s, which an anonymous git ls-remote could not reach (%s), so whether it is public is "
                   "unknown",
                   name, result == PROBE_GIT_MISSING ? "git is not installed" : "no answer either way");
    }
}

static void check_link(const check_context *context, const char *path, size_t line, const char *target,
                       int public_tree) {
    size_t prefix = github_prefix_length(target);
    size_t length = prefix == 0 ? 0 : linked_name_length(target, prefix);
    const snapshot_repo *repo;
    char *name;
    if (length == 0 || is_self(context, target + prefix, length)) {
        return;
    }
    repo = context->snapshot != NULL ? snapshot_find(context->snapshot, target + prefix, length) : NULL;
    if (repo != NULL && !repo->follows && repo != context->self) {
        report_add(context->out, SEVERITY_REFUSED, path, line, "link-into-nonstandard",
                   "links into %s, which the snapshot marks as not following tarn", repo->full_name);
    }
    if (repo != NULL || !public_tree) {
        return;
    }
    name = memory_copy_bytes(target + prefix, length);
    probe_link(context, path, line, name);
    free(name);
}

static void check_links(const check_context *context, const char *path, const text_line *line, int public_tree) {
    size_t position = 0;
    markdown_link link;
    while (markdown_next_link(line->text, &position, &link)) {
        char *target = memory_copy_bytes(link.target, link.length);
        check_link(context, path, line->number, target, public_tree);
        free(target);
    }
}

/**
 * @implNote Names are read in code too, since a name in a code block is published all the same; links are not. Names
 * need the org's list; a link is probed where the list does not give it.
 */
void boundary_check(const check_context *context, const char *path, const text_document *document) {
    unsigned char *fenced;
    int public_tree = context->self != NULL && context->self->visibility == VISIBILITY_PUBLIC;
    int inside_org_repos = 0;
    size_t index;
    fenced = text_fenced_lines(document);
    for (index = 0; index < document->count; index++) {
        const text_line *line = &document->lines[index];
        if (public_tree && context->snapshot != NULL) {
            check_names(context, path, line);
        }
        if (!fenced[index] && !text_is_org_repos_line(line->text, &inside_org_repos)) {
            check_links(context, path, line, public_tree);
        }
    }
    free(fenced);
}
