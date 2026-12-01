#include "upgrade.h"

#include "check.h"
#include "context.h"
#include "directory.h"
#include "generate.h"
#include "markdown.h"
#include "memory.h"
#include "path.h"
#include "text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char caller_target[] = "intisy/tarn/.github/workflows/check-docs.yml@";
static const char standard_ref_key[] = "standard-ref:";
static const char workflows_folder[] = ".github/workflows";
static const char source_root[] = "docs/source";
static const char source_child_line[] = "- [source/](source/) - ";

typedef struct {
    char *path;
    char *content;
    size_t length;
} pinned_file;

typedef struct {
    tree_kind kind;
    const char *version_path;
    long version;
    pinned_file *pins;
    size_t pin_count;
    /** The source doc folders whose README goes, in byte order, so a folder comes before its subfolders. */
    string_list removed_folders;
    string_list regenerated;
} upgrade_plan;

typedef struct {
    char *data;
    size_t length;
} byte_text;

void upgrade_outcome_init(upgrade_outcome *outcome) {
    string_list_init(&outcome->lines);
    outcome->blocking = NULL;
}

void upgrade_outcome_free(upgrade_outcome *outcome) {
    string_list_free(&outcome->lines);
    free(outcome->blocking);
    outcome->blocking = NULL;
}

static void text_append(byte_text *text, const char *bytes, size_t count) {
    text->data = memory_resize(text->data, text->length + count + 1);
    memcpy(text->data + text->length, bytes, count);
    text->length += count;
    text->data[text->length] = '\0';
}

static void add_line(upgrade_outcome *outcome, const char *first, const char *second, const char *third) {
    byte_text line = {NULL, 0};
    text_append(&line, first, strlen(first));
    if (second != NULL) {
        text_append(&line, " ", 1);
        text_append(&line, second, strlen(second));
    }
    if (third != NULL) {
        text_append(&line, " ", 1);
        text_append(&line, third, strlen(third));
    }
    string_list_push(&outcome->lines, line.data);
    free(line.data);
}

static int find_tree(const char *repo_root, upgrade_plan *plan) {
    long number = 0;
    check_version_state repo_state = check_read_version(repo_root, "docs/VERSION", &number);
    if (repo_state == CHECK_VERSION_READ) {
        plan->kind = TREE_REPO;
        plan->version_path = "docs/VERSION";
    } else if (repo_state == CHECK_VERSION_ABSENT &&
               check_read_version(repo_root, "VERSION", &number) == CHECK_VERSION_READ) {
        plan->kind = TREE_ORG;
        plan->version_path = "VERSION";
    } else {
        return UPGRADE_NOT_A_TREE;
    }
    plan->version = number;
    if (number < 1) {
        return UPGRADE_NOT_A_TREE;
    }
    return number > CHECK_VERSION ? UPGRADE_VERSION_NEWER : UPGRADE_DONE;
}

static int is_hex_commit(const char *text, size_t length) {
    size_t index;
    if (length != 40) {
        return 0;
    }
    for (index = 0; index < length; index++) {
        if (!((text[index] >= '0' && text[index] <= '9') || (text[index] >= 'a' && text[index] <= 'f'))) {
            return 0;
        }
    }
    return 1;
}

static size_t token_length(const char *text, size_t length) {
    size_t count = 0;
    while (count < length && text[count] != ' ' && text[count] != '\t' && text[count] != '\r' && text[count] != '\n' &&
           text[count] != '"' && text[count] != '\'') {
        count++;
    }
    return count;
}

/** One line with the commit after `check-docs.yml@`, and a `standard-ref:` commit standing alone, replaced by ref. */
static void repin_line(const char *line, size_t length, const char *ref, byte_text *out) {
    const char *target = NULL;
    size_t indent = 0;
    size_t index;
    for (index = 0; index + sizeof caller_target - 1 <= length && target == NULL; index++) {
        if (memcmp(line + index, caller_target, sizeof caller_target - 1) == 0) {
            target = line + index + sizeof caller_target - 1;
        }
    }
    if (target != NULL) {
        size_t before = (size_t)(target - line);
        size_t old = token_length(target, length - before);
        text_append(out, line, before);
        text_append(out, ref, strlen(ref));
        text_append(out, target + old, length - before - old);
        return;
    }
    while (indent < length && line[indent] == ' ') {
        indent++;
    }
    if (length - indent > sizeof standard_ref_key - 1 &&
        memcmp(line + indent, standard_ref_key, sizeof standard_ref_key - 1) == 0) {
        size_t value = indent + sizeof standard_ref_key - 1;
        size_t old;
        while (value < length && line[value] == ' ') {
            value++;
        }
        old = token_length(line + value, length - value);
        if (is_hex_commit(line + value, old)) {
            text_append(out, line, value);
            text_append(out, ref, strlen(ref));
            text_append(out, line + value + old, length - value - old);
            return;
        }
    }
    text_append(out, line, length);
}

static void repin(const char *content, size_t length, const char *ref, byte_text *out) {
    size_t start = 0;
    while (start < length) {
        const char *end = memchr(content + start, '\n', length - start);
        size_t line_length = end == NULL ? length - start : (size_t)(end - (content + start)) + 1;
        repin_line(content + start, line_length, ref, out);
        start += line_length;
    }
}

static int is_workflow(const directory_entry *entry) {
    return !entry->is_directory && (text_ends_with(entry->name, ".yml") || text_ends_with(entry->name, ".yaml"));
}

static void plan_pin(const char *repo_root, const char *name, const char *ref, upgrade_plan *plan) {
    char *relative = path_join(workflows_folder, name);
    char *on_disk = path_on_disk(repo_root, relative);
    char *content;
    size_t length;
    byte_text pinned = {NULL, 0};
    if (directory_read_file(on_disk, &content, &length) == 0) {
        if (strstr(content, caller_target) != NULL) {
            repin(content, length, ref, &pinned);
        }
        if (pinned.data != NULL && (pinned.length != length || memcmp(pinned.data, content, length) != 0)) {
            plan->pins = memory_resize(plan->pins, (plan->pin_count + 1) * sizeof *plan->pins);
            plan->pins[plan->pin_count].path = relative;
            plan->pins[plan->pin_count].content = pinned.data;
            plan->pins[plan->pin_count].length = pinned.length;
            plan->pin_count++;
            relative = NULL;
            pinned.data = NULL;
        }
        free(content);
    }
    free(pinned.data);
    free(relative);
    free(on_disk);
}

static void plan_pins(const char *repo_root, const char *ref, upgrade_plan *plan) {
    char *on_disk = path_on_disk(repo_root, workflows_folder);
    directory_listing listing;
    size_t index;
    if (directory_list(on_disk, &listing) == 0) {
        for (index = 0; index < listing.count; index++) {
            if (is_workflow(&listing.entries[index])) {
                plan_pin(repo_root, listing.entries[index].name, ref, plan);
            }
        }
        directory_listing_free(&listing);
    }
    free(on_disk);
}

static int is_child_line(const char *line) {
    const char *target = strstr(line, "](");
    return text_starts_with(line, "- [") && target != NULL && strstr(target, ") - ") != NULL;
}

/** A line a skeleton holds: blank, a heading, the placeholder, a marker, a child line or the size exception. */
static int is_skeleton_line(const char *line) {
    return text_is_blank(line) || markdown_heading_level(line) > 0 || strcmp(line, TEXT_PLACEHOLDER) == 0 ||
           text_is_generated_marker(line) || is_child_line(line) || text_is_size_exception(line);
}

/** How many child lines of a README carry a text a person wrote, which removing it drops. */
static size_t hand_written_texts(const char *repo_root, const char *readme) {
    char *on_disk = path_on_disk(repo_root, readme);
    text_document document;
    size_t count = 0;
    size_t index;
    if (text_document_load(on_disk, &document) == 0) {
        for (index = 0; index < document.count; index++) {
            const char *line = document.lines[index].text;
            const char *text = strstr(line, ") - ");
            count += is_child_line(line) && text != NULL && strcmp(text + 4, TEXT_PLACEHOLDER) != 0;
        }
        text_document_free(&document);
    }
    free(on_disk);
    return count;
}

static int is_skeleton(const char *repo_root, const char *readme) {
    char *on_disk = path_on_disk(repo_root, readme);
    text_document document;
    size_t index;
    int skeleton;
    if (text_document_load(on_disk, &document) != 0) {
        free(on_disk);
        return 0;
    }
    skeleton = 1;
    for (index = 0; index < document.count && skeleton; index++) {
        skeleton = is_skeleton_line(document.lines[index].text);
    }
    text_document_free(&document);
    free(on_disk);
    return skeleton;
}

/**
 * Whether the source doc folder goes as a whole: its README a skeleton, and nothing else in it but subfolders that go
 * too. Every folder that goes is added to removed.
 */
static int plan_removal(const char *repo_root, const char *folder, string_list *removed) {
    char *on_disk = path_on_disk(repo_root, folder);
    char *readme = path_join(folder, "README.md");
    directory_listing listing;
    size_t index;
    int goes = path_lookup_exact(repo_root, readme) == PATH_FILE && is_skeleton(repo_root, readme);
    if (directory_list(on_disk, &listing) == 0) {
        for (index = 0; index < listing.count; index++) {
            const directory_entry *entry = &listing.entries[index];
            if (entry->is_directory) {
                char *child = path_join(folder, entry->name);
                goes &= plan_removal(repo_root, child, removed);
                free(child);
            } else if (strcmp(entry->name, "README.md") != 0) {
                goes = 0;
            }
        }
        directory_listing_free(&listing);
    }
    if (goes) {
        string_list_push(removed, folder);
    }
    free(readme);
    free(on_disk);
    return goes;
}

static void plan_regenerated(const check_context *context, upgrade_plan *plan) {
    size_t index;
    generate_stale_files(context, &plan->regenerated);
    for (index = 0; index < plan->removed_folders.count; index++) {
        const char *folder = plan->removed_folders.items[index];
        char *parent = path_parent(folder);
        char *readme = path_join(parent, "README.md");
        if (text_starts_with(parent, source_root) && !string_list_contains(&plan->removed_folders, parent) &&
            !string_list_contains(&plan->regenerated, readme)) {
            string_list_push(&plan->regenerated, readme);
        }
        free(readme);
        free(parent);
    }
    string_list_sort(&plan->regenerated);
}

static void plan_lines(const char *repo_root, const upgrade_plan *plan, const char *ref, upgrade_outcome *outcome) {
    size_t index;
    if (plan->version < CHECK_VERSION) {
        char version[32];
        snprintf(version, sizeof version, "tarn %d", CHECK_VERSION);
        add_line(outcome, "version", plan->version_path, version);
    }
    for (index = 0; index < plan->pin_count; index++) {
        add_line(outcome, "pin", plan->pins[index].path, ref);
    }
    for (index = 0; index < plan->removed_folders.count; index++) {
        char *readme = path_join(plan->removed_folders.items[index], "README.md");
        size_t dropped = hand_written_texts(repo_root, readme);
        if (dropped > 0) {
            const char *noun = dropped == 1 ? "text" : "texts";
            int length = snprintf(NULL, 0, "%s, dropping %zu hand-written child %s", readme, dropped, noun);
            char *note = memory_allocate((size_t)length + 1);
            snprintf(note, (size_t)length + 1, "%s, dropping %zu hand-written child %s", readme, dropped, noun);
            add_line(outcome, "remove", note, NULL);
            free(note);
        } else {
            add_line(outcome, "remove", readme, NULL);
        }
        free(readme);
    }
    if (string_list_contains(&plan->removed_folders, source_root)) {
        add_line(outcome, "edit", "docs/README.md", NULL);
    }
    for (index = 0; index < plan->regenerated.count; index++) {
        add_line(outcome, "regenerate", plan->regenerated.items[index], NULL);
    }
    if (outcome->lines.count == 0) {
        add_line(outcome, "nothing to change", NULL, NULL);
    }
}

static int fail(upgrade_outcome *outcome, const char *path) {
    outcome->blocking = memory_copy_string(path);
    return UPGRADE_UNWRITABLE;
}

static int write_relative(const char *repo_root, const char *relative, const char *content, size_t length) {
    char *on_disk = path_on_disk(repo_root, relative);
    int written = directory_replace_file(on_disk, content, length) == 0;
    free(on_disk);
    return written;
}

static int write_version(const char *repo_root, const upgrade_plan *plan) {
    char *on_disk = path_on_disk(repo_root, plan->version_path);
    char *content;
    size_t length;
    char line[32];
    int crlf;
    int read = directory_read_file(on_disk, &content, &length) == 0;
    free(on_disk);
    if (!read) {
        return 0;
    }
    crlf = strstr(content, "\r\n") != NULL;
    free(content);
    snprintf(line, sizeof line, "tarn %d%s", CHECK_VERSION, crlf ? "\r\n" : "\n");
    return write_relative(repo_root, plan->version_path, line, strlen(line));
}

/** Deletes the README of every folder that goes and then the folder, deepest first, so each is empty when it goes. */
static int remove_folders(const char *repo_root, const string_list *removed) {
    size_t index = removed->count;
    while (index > 0) {
        char *readme = path_join(removed->items[--index], "README.md");
        char *readme_on_disk = path_on_disk(repo_root, readme);
        char *folder_on_disk = path_on_disk(repo_root, removed->items[index]);
        int gone = directory_remove_file(readme_on_disk) == 0 && directory_remove_folder(folder_on_disk) == 0;
        free(folder_on_disk);
        free(readme_on_disk);
        free(readme);
        if (!gone) {
            return 0;
        }
    }
    return 1;
}

/** Drops the child line naming `source/` from `docs/README.md`, keeping every other byte. */
static int drop_source_line(const char *repo_root) {
    char *on_disk = path_on_disk(repo_root, "docs/README.md");
    char *content;
    size_t length;
    size_t start = 0;
    byte_text kept = {NULL, 0};
    int written;
    if (directory_read_file(on_disk, &content, &length) != 0) {
        free(on_disk);
        return 0;
    }
    text_append(&kept, "", 0);
    while (start < length) {
        const char *end = memchr(content + start, '\n', length - start);
        size_t line_length = end == NULL ? length - start : (size_t)(end - (content + start)) + 1;
        if (strncmp(content + start, source_child_line, sizeof source_child_line - 1) != 0) {
            text_append(&kept, content + start, line_length);
        }
        start += line_length;
    }
    written = directory_replace_file(on_disk, kept.data, kept.length) == 0;
    free(kept.data);
    free(content);
    free(on_disk);
    return written;
}

static int regenerate(const char *repo_root, const upgrade_plan *plan, const upgrade_options *options,
                      upgrade_outcome *outcome) {
    check_context context;
    report scratch;
    size_t index;
    int result = UPGRADE_DONE;
    report_init(&scratch);
    check_context_open_as(repo_root, plan->kind, &scratch, &context);
    context.snapshot = options->snapshot;
    context.self = options->snapshot != NULL
                       ? snapshot_find(options->snapshot, options->repository, strlen(options->repository))
                       : NULL;
    generate_blocks(&context, 1);
    for (index = 0; index < scratch.count && result == UPGRADE_DONE; index++) {
        if (strcmp(scratch.entries[index].rule, "file-unwritable") == 0) {
            result = fail(outcome, scratch.entries[index].path);
        }
    }
    check_context_close(&context);
    report_free(&scratch);
    return result;
}

static int apply_plan(const char *repo_root, const upgrade_plan *plan, const upgrade_options *options,
                      upgrade_outcome *outcome) {
    size_t index;
    if (plan->version < CHECK_VERSION && !write_version(repo_root, plan)) {
        return fail(outcome, plan->version_path);
    }
    for (index = 0; index < plan->pin_count; index++) {
        const pinned_file *pin = &plan->pins[index];
        if (!write_relative(repo_root, pin->path, pin->content, pin->length)) {
            return fail(outcome, pin->path);
        }
    }
    if (!remove_folders(repo_root, &plan->removed_folders)) {
        return fail(outcome, source_root);
    }
    if (string_list_contains(&plan->removed_folders, source_root) && !drop_source_line(repo_root)) {
        return fail(outcome, "docs/README.md");
    }
    return plan->regenerated.count > 0 ? regenerate(repo_root, plan, options, outcome) : UPGRADE_DONE;
}

static void plan_free(upgrade_plan *plan) {
    size_t index;
    for (index = 0; index < plan->pin_count; index++) {
        free(plan->pins[index].path);
        free(plan->pins[index].content);
    }
    free(plan->pins);
    string_list_free(&plan->removed_folders);
    string_list_free(&plan->regenerated);
}

static int check_options_for(const upgrade_plan *plan, const upgrade_options *options) {
    if (plan->kind == TREE_ORG && options->snapshot == NULL) {
        return UPGRADE_SNAPSHOT_NEEDED;
    }
    if (plan->kind == TREE_REPO && options->snapshot != NULL) {
        return UPGRADE_SNAPSHOT_REFUSED;
    }
    if (options->snapshot != NULL &&
        snapshot_find(options->snapshot, options->repository, strlen(options->repository)) == NULL) {
        return UPGRADE_REPOSITORY_UNKNOWN;
    }
    return UPGRADE_DONE;
}

static void make_plan(const char *repo_root, const upgrade_options *options, upgrade_plan *plan) {
    check_context context;
    report scratch;
    plan_pins(repo_root, options->standard_ref, plan);
    if (plan->kind == TREE_REPO && path_lookup_exact(repo_root, source_root) == PATH_DIRECTORY) {
        plan_removal(repo_root, source_root, &plan->removed_folders);
        string_list_sort(&plan->removed_folders);
    }
    report_init(&scratch);
    check_context_open_as(repo_root, plan->kind, &scratch, &context);
    context.snapshot = options->snapshot;
    context.self = options->snapshot != NULL
                       ? snapshot_find(options->snapshot, options->repository, strlen(options->repository))
                       : NULL;
    plan_regenerated(&context, plan);
    check_context_close(&context);
    report_free(&scratch);
}

int upgrade_tree(const char *repo_root, const upgrade_options *options, upgrade_outcome *outcome) {
    upgrade_plan plan;
    int result;
    if (!directory_is_directory(repo_root)) {
        return UPGRADE_NOT_A_FOLDER;
    }
    memset(&plan, 0, sizeof plan);
    string_list_init(&plan.removed_folders);
    string_list_init(&plan.regenerated);
    result = find_tree(repo_root, &plan);
    if (result == UPGRADE_DONE) {
        result = check_options_for(&plan, options);
    }
    if (result == UPGRADE_DONE) {
        make_plan(repo_root, options, &plan);
        plan_lines(repo_root, &plan, options->standard_ref, outcome);
        if (options->write) {
            result = apply_plan(repo_root, &plan, options, outcome);
        }
    }
    plan_free(&plan);
    return result;
}
