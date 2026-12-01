#include "rule_name_gone.h"

#include "check_index.h"
#include "directory.h"
#include "git_refs.h"
#include "memory.h"
#include "path.h"
#include "process.h"
#include "text.h"
#include "walk.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef enum { CANDIDATE_IDENTIFIER, CANDIDATE_PATH } candidate_kind;

/** A name one doc line carries in backticks. */
typedef struct {
    const char *doc;
    size_t line;
    char *name;
    candidate_kind kind;
    /** Whether HEAD no longer holds the name, so blame dates its line into commit. */
    int gone;
    char commit[GIT_COMMIT_LENGTH + 1];
} candidate;

typedef struct {
    candidate *items;
    size_t count;
} candidates;

static const char uncommitted[] = "0000000000000000000000000000000000000000";

static void add_candidate(candidates *found, const char *doc, size_t line, char *name, candidate_kind kind) {
    candidate *added;
    found->items = memory_resize(found->items, (found->count + 1) * sizeof *found->items);
    added = &found->items[found->count++];
    added->doc = doc;
    added->line = line;
    added->name = name;
    added->kind = kind;
    added->gone = 0;
    added->commit[0] = '\0';
}

static int is_identifier_start(char character) {
    return isalpha((unsigned char)character) || character == '_';
}

static int is_identifier_part(char character) {
    return isalnum((unsigned char)character) || character == '_';
}

static int is_path_character(char character) {
    return is_identifier_part(character) || character == '.' || character == '-' || character == '/';
}

static int is_identifier(const char *text, size_t length) {
    size_t index;
    if (length == 0 || !is_identifier_start(text[0])) {
        return 0;
    }
    for (index = 1; index < length; index++) {
        if (!is_identifier_part(text[index])) {
            return 0;
        }
    }
    return 1;
}

/** A path has a `/`, or ends in an extension after something: `src/a.c`, `docs/`, `merge.yml`. */
static int is_path(const char *text, size_t length) {
    const char *dot;
    size_t index;
    if (length < 2 || text[0] == '-') {
        return 0;
    }
    for (index = 0; index < length; index++) {
        if (!is_path_character(text[index])) {
            return 0;
        }
    }
    if (memchr(text, '/', length) != NULL) {
        return 1;
    }
    dot = NULL;
    for (index = 1; index < length; index++) {
        if (text[index] == '.') {
            dot = text + index;
        }
    }
    return dot != NULL && dot + 1 < text + length && isalpha((unsigned char)dot[1]);
}

static void classify_span(const char *doc, size_t line, const char *text, size_t length, candidates *found) {
    if (length > 2 && text[length - 2] == '(' && text[length - 1] == ')' && is_identifier(text, length - 2)) {
        add_candidate(found, doc, line, memory_copy_bytes(text, length - 2), CANDIDATE_IDENTIFIER);
    } else if (is_identifier(text, length)) {
        add_candidate(found, doc, line, memory_copy_bytes(text, length), CANDIDATE_IDENTIFIER);
    } else if (is_path(text, length)) {
        add_candidate(found, doc, line, memory_copy_bytes(text, length), CANDIDATE_PATH);
    }
}

/** Each inline code span of the line: a run of backticks up to the next run of the same length. */
static void scan_line(const char *doc, const text_line *line, candidates *found) {
    const char *scan = line->text;
    while ((scan = strchr(scan, '`')) != NULL) {
        size_t ticks = strspn(scan, "`");
        const char *content = scan + ticks;
        const char *close = content;
        while ((close = strchr(close, '`')) != NULL && strspn(close, "`") != ticks) {
            close += strspn(close, "`");
        }
        if (close == NULL) {
            return;
        }
        classify_span(doc, line->number, content, (size_t)(close - content), found);
        scan = close + ticks;
    }
}

/** Generated lines carry what other repos own, such as an org-repos purpose, so only hand-written lines count. */
static void scan_doc(const check_context *context, const char *doc, candidates *found) {
    char *on_disk = path_on_disk(context->repo_root, doc);
    text_document document;
    unsigned char *fenced;
    int in_generated = 0;
    size_t index;
    int loaded = text_document_load(on_disk, &document) == 0;
    free(on_disk);
    if (!loaded) {
        return;
    }
    fenced = text_fenced_lines(&document);
    for (index = 0; index < document.count; index++) {
        const char *text = document.lines[index].text;
        if (fenced[index]) {
            continue;
        }
        if (text_is_generated_marker(text)) {
            in_generated = !text_is_generated_end(text);
        } else if (!in_generated) {
            scan_line(doc, &document.lines[index], found);
        }
    }
    free(fenced);
    text_document_free(&document);
}

static void free_candidates(candidates *found) {
    size_t index;
    for (index = 0; index < found->count; index++) {
        free(found->items[index].name);
    }
    free(found->items);
}

static int is_shallow(const git_folders *folders) {
    char *shallow = path_join(folders->common, "shallow");
    int found = directory_is_file(shallow);
    free(shallow);
    return found;
}

static void identifiers_of(const candidates *found, int only_gone, const char *commit, string_list *names) {
    size_t index;
    string_list_init(names);
    for (index = 0; index < found->count; index++) {
        const candidate *item = &found->items[index];
        if (item->kind == CANDIDATE_IDENTIFIER && (!only_gone || strcmp(item->commit, commit) == 0) &&
            !string_list_contains(names, item->name)) {
            string_list_push(names, item->name);
        }
    }
}

static int is_held(check_index *index, const char *commit, const candidate *item) {
    if (item->kind == CANDIDATE_PATH) {
        return check_index_has_path(index, commit, item->name);
    }
    return check_index_holds_name(index, commit, item->name);
}

static int is_commit_header(const char *line, size_t length) {
    size_t index;
    if (length < GIT_COMMIT_LENGTH + 4 || line[GIT_COMMIT_LENGTH] != ' ') {
        return 0;
    }
    for (index = 0; index < GIT_COMMIT_LENGTH; index++) {
        if (!isxdigit((unsigned char)line[index])) {
            return 0;
        }
    }
    return 1;
}

/** Reads `<commit> <original line> <final line>` headers of `git blame --porcelain` into the commit of each line. */
static void parse_blame(const process_output *output, const char *doc, candidates *found) {
    size_t at = 0;
    while (at < output->length) {
        const char *line = output->data + at;
        size_t length = strcspn(line, "\n");
        if (line[0] != '\t' && is_commit_header(line, length)) {
            const char *numbers = line + GIT_COMMIT_LENGTH + 1;
            size_t final_line;
            size_t index;
            numbers += strcspn(numbers, " ");
            final_line = (size_t)strtoul(numbers, NULL, 10);
            for (index = 0; index < found->count; index++) {
                candidate *item = &found->items[index];
                if (item->gone && item->doc == doc && item->line == final_line) {
                    memcpy(item->commit, line, GIT_COMMIT_LENGTH);
                    item->commit[GIT_COMMIT_LENGTH] = '\0';
                }
            }
        }
        at += length + 1;
    }
}

/** Dates the lines of the gone names in one doc by `git blame` of its working tree, which marks a new line as 0. */
static void blame_doc(const check_context *context, const char *doc, candidates *found) {
    const char *arguments[] = {"git", "-C", context->repo_root, "blame", "--porcelain", "--", doc, NULL};
    process_output output;
    if (process_run(arguments, NULL, &output) == 0) {
        parse_blame(&output, doc, found);
    }
    process_output_free(&output);
}


/** Pattern characters per `git grep`, which keeps its command line under the 32767 characters Windows allows. */
#define GREP_PATTERN_BUDGET 16000

static void push_grep_matches(const process_output *output, string_list *present) {
    size_t at = 0;
    while (at < output->length) {
        const char *line = output->data + at;
        size_t length = strcspn(line, "\r\n");
        if (length > 0) {
            char *name = memory_copy_bytes(line, length);
            if (!string_list_contains(present, name)) {
                string_list_push(present, name);
            }
            free(name);
        }
        at += length + 1;
    }
}

/**
 * `(a|b|c)` of the names from names->items[first] on, as many as fit the budget; *next is the first name left out.
 * @implNote One extended alternation, never one `-e` per name: git 2.54 took half an hour over the vendored sqlite with
 * two dozen fixed strings, and a second with their alternation. An identifier holds no regex metacharacter.
 */
static char *alternation_of(const string_list *names, size_t first, size_t *next) {
    char *pattern = memory_copy_string("(");
    size_t length = 1;
    size_t index = first;
    while (index < names->count && (index == first || length + strlen(names->items[index]) < GREP_PATTERN_BUDGET)) {
        size_t added = strlen(names->items[index]);
        pattern = memory_resize(pattern, length + added + 3);
        if (index > first) {
            pattern[length++] = '|';
        }
        memcpy(pattern + length, names->items[index], added);
        length += added;
        index++;
    }
    pattern[length++] = ')';
    pattern[length] = '\0';
    *next = index;
    return pattern;
}

/** Adds to present each name of pattern that a tracked file outside the docs tree holds at commit as a whole word. */
static void grep_tracked_files(const check_context *context, const char *commit, const char *pattern,
                               string_list *present) {
    char *exclusion = memory_allocate(strlen(context->descent_root) + 12);
    const char *arguments[] = {"git", "-C", context->repo_root, "grep", "-I", "-o", "-h", "-w", "-E", "-e",
                               pattern, commit, "--", ".", exclusion, NULL};
    process_output output;
    sprintf(exclusion, ":(exclude)%s", context->descent_root);
    if (process_run(arguments, NULL, &output) == 0) {
        push_grep_matches(&output, present);
    }
    process_output_free(&output);
    free(exclusion);
}

/**
 * Clears gone from each identifier a tracked file outside the docs tree still holds at head as a word, and returns how
 * many it cleared.
 * @implNote The identifier extractor reads only code, so a name living on in a definition, data or build file, such as
 * a fact kind in `kinds.def`, is absent from the index and would read as gone. An org tree's docs tree is the whole
 * repo, so there is nothing outside it to read.
 */
static size_t clear_names_still_tracked(const check_context *context, const char *head, candidates *found) {
    string_list names;
    string_list present;
    size_t cleared = 0;
    size_t index;
    if (context->descent_root[0] == '\0') {
        return 0;
    }
    string_list_init(&names);
    string_list_init(&present);
    for (index = 0; index < found->count; index++) {
        const candidate *item = &found->items[index];
        if (item->gone && item->kind == CANDIDATE_IDENTIFIER && !string_list_contains(&names, item->name)) {
            string_list_push(&names, item->name);
        }
    }
    index = 0;
    while (index < names.count) {
        char *pattern = alternation_of(&names, index, &index);
        grep_tracked_files(context, head, pattern, &present);
        free(pattern);
    }
    for (index = 0; index < found->count; index++) {
        candidate *item = &found->items[index];
        if (item->gone && item->kind == CANDIDATE_IDENTIFIER && string_list_contains(&present, item->name)) {
            item->gone = 0;
            cleared++;
        }
    }
    string_list_free(&present);
    string_list_free(&names);
    return cleared;
}

static size_t mark_gone(const check_context *context, check_index *index, const char *head, candidates *found) {
    size_t gone = 0;
    size_t item;
    for (item = 0; item < found->count; item++) {
        found->items[item].gone = !is_held(index, head, &found->items[item]);
        gone += (size_t)found->items[item].gone;
    }
    return gone > 0 ? gone - clear_names_still_tracked(context, head, found) : 0;
}

static void blame_gone(const check_context *context, candidates *found) {
    string_list blamed;
    size_t item;
    string_list_init(&blamed);
    for (item = 0; item < found->count; item++) {
        const char *doc = found->items[item].doc;
        if (found->items[item].gone && !string_list_contains(&blamed, doc)) {
            string_list_push(&blamed, doc);
            blame_doc(context, doc, found);
        }
    }
    string_list_free(&blamed);
}

static void report_gone(const check_context *context, const candidate *item) {
    report_add(context->out, SEVERITY_REFUSED, item->doc, item->line, "name-gone",
               "`%s` was in this repo at %.7s, which last changed this line, and is gone now", item->name,
               item->commit);
}

/** Judges every gone name at the commit that last changed its line, reading each such commit once. */
static void judge_at_blamed_commits(const check_context *context, check_index *index, const candidates *found) {
    size_t item;
    for (item = 0; item < found->count; item++) {
        const candidate *gone = &found->items[item];
        string_list names;
        if (!gone->gone || strlen(gone->commit) != GIT_COMMIT_LENGTH || strcmp(gone->commit, uncommitted) == 0 ||
            check_index_read_tree(index, gone->commit) != 0) {
            continue;
        }
        identifiers_of(found, 1, gone->commit, &names);
        check_index_read_names(index, gone->commit, &names);
        string_list_free(&names);
        if (is_held(index, gone->commit, gone)) {
            report_gone(context, gone);
        }
    }
}

static void warn_skipped(const check_context *context, const char *reason) {
    report_add(context->out, SEVERITY_WARNED, "", 0, "name-gone-skipped", "%s, so name-gone was skipped", reason);
}

static void check_candidates(const check_context *context, const char *temporary_folder, const char *head,
                             candidates *found) {
    check_index *index = check_index_open(temporary_folder, context->repo_root);
    string_list names;
    if (index == NULL) {
        report_add(context->out, SEVERITY_WARNED, "", 0, "name-gone-skipped",
                   "the check's own index could not be made under %s, so name-gone was skipped", temporary_folder);
        return;
    }
    identifiers_of(found, 0, NULL, &names);
    if (check_index_read_tree(index, head) == 0 && check_index_read_names(index, head, &names) == 0 &&
        mark_gone(context, index, head, found) > 0) {
        blame_gone(context, found);
        judge_at_blamed_commits(context, index, found);
    }
    string_list_free(&names);
    check_index_close(index);
}

static void collect_candidates(const check_context *context, const string_list *docs, candidates *found) {
    size_t index;
    for (index = 0; index < docs->count; index++) {
        scan_doc(context, docs->items[index], found);
    }
}

void rule_name_gone_check(const check_context *context, const char *temporary_folder) {
    git_folders folders;
    char head[GIT_COMMIT_LENGTH + 1];
    string_list docs;
    candidates found = {NULL, 0};
    if (git_folders_find(context->repo_root, &folders) != 0) {
        return;
    }
    if (git_ref_resolve(&folders, "HEAD", head) == 0) {
        if (is_shallow(&folders)) {
            warn_skipped(context, "the clone is shallow, so git blame cannot tell when a doc line was written");
        } else if (temporary_folder == NULL) {
            warn_skipped(context, "no temporary folder is set (TEMP or TMP on Windows), so the check has no index");
        } else {
            walk_descent_docs(context, &docs);
            collect_candidates(context, &docs, &found);
            if (found.count > 0) {
                check_candidates(context, temporary_folder, head, &found);
            }
            free_candidates(&found);
            string_list_free(&docs);
        }
    }
    git_folders_free(&folders);
}
