#include "reference_check.h"

#include "doc_comment.h"

#include <stdlib.h>
#include <string.h>

/** What `%.*s` needs to print a name, cut at a length no real one has. */
#define PRINTED(text) (int)((text).length > 200 ? 200 : (text).length), (text).start

/** The file being judged, and its parameters without `@param`, which are counted and told of in one line. */
typedef struct {
    const char *path;
    report *out;
    size_t missing_count;
    source_text first_missing;
    source_text first_owner;
} reference_judge;

static int is_parameter_section(const doc_section *section) {
    return doc_section_is(section, "param");
}

static int is_rest(const source_text *name) {
    return source_text_is(name, "...");
}

static int has_parameter(const reference_entry *entry, const source_text *name) {
    size_t index;
    for (index = 0; index < entry->parameter_count; index++) {
        if (entry->parameters[index].length > 0 && source_text_equal(&entry->parameters[index], name)) {
            return 1;
        }
    }
    return is_rest(name) && entry->is_variadic;
}

/** The first `@param` of a name before the section at `end`, or `end` when there is none. */
static size_t find_parameter_section(const doc_comment *comment, const source_text *name, size_t end) {
    size_t index;
    for (index = 0; index < end; index++) {
        if (is_parameter_section(&comment->sections[index]) &&
            source_text_equal(&comment->sections[index].argument, name)) {
            return index;
        }
    }
    return end;
}

static void check_sections(reference_judge *judge, const reference_entry *entry, const doc_comment *comment) {
    size_t index;
    for (index = 0; index < comment->count; index++) {
        const doc_section *section = &comment->sections[index];
        if (!is_parameter_section(section)) {
            continue;
        }
        if (section->argument.length == 0) {
            report_add(judge->out, SEVERITY_REFUSED, judge->path, section->word.line, "param-names-nothing",
                       "a @param of %.*s has no name", PRINTED(entry->name));
        } else if (!has_parameter(entry, &section->argument)) {
            report_add(judge->out, SEVERITY_REFUSED, judge->path, section->word.line, "param-names-nothing",
                       "%.*s has no parameter %.*s", PRINTED(entry->name), PRINTED(section->argument));
        } else if (find_parameter_section(comment, &section->argument, index) < index) {
            report_add(judge->out, SEVERITY_WARNED, judge->path, section->word.line, "param-repeated",
                       "%.*s of %.*s has a second @param", PRINTED(section->argument), PRINTED(entry->name));
        }
    }
}

static void check_parameters(reference_judge *judge, const reference_entry *entry, const doc_comment *comment) {
    size_t index;
    for (index = 0; index < entry->parameter_count; index++) {
        const source_text *parameter = &entry->parameters[index];
        if (parameter->length == 0) {
            report_add(judge->out, SEVERITY_WARNED, judge->path, parameter->line, "param-unnamed",
                       "parameter %zu of %.*s has no name", index + 1, PRINTED(entry->name));
        } else if (find_parameter_section(comment, parameter, comment->count) == comment->count) {
            if (judge->missing_count++ == 0) {
                judge->first_missing = *parameter;
                judge->first_owner = entry->name;
            }
        }
    }
}

/** Holds a comment against the parameters of the entry it documents. */
static void check_entry(reference_judge *judge, const reference_entry *entry, const source_text *comment) {
    doc_comment parsed;
    doc_comment_parse(comment, &parsed);
    check_sections(judge, entry, &parsed);
    check_parameters(judge, entry, &parsed);
    doc_comment_free(&parsed);
}

/** Whether a comment has a code span that begins with the name. */
static int comment_names(const source_text *comment, const source_text *name) {
    const char *text = comment->start;
    size_t index;
    for (index = 0; index + name->length + 1 < comment->length; index++) {
        if (text[index] == '`' && memcmp(text + index + 1, name->start, name->length) == 0 &&
            !source_text_is_name_part(text[index + 1 + name->length])) {
            return 1;
        }
    }
    return 0;
}

static void check_parts(reference_judge *judge, const reference_declaration *item, const source_text *comment) {
    size_t index;
    for (index = 0; index < item->part_count; index++) {
        const reference_entry *part = &item->parts[index];
        if (part->comment.length > 0) {
            check_entry(judge, part, &part->comment);
        } else if (!comment_names(comment, &part->name)) {
            report_add(judge->out, SEVERITY_WARNED, judge->path, part->name.line, "part-without-comment",
                       "%.*s of %.*s has no comment", PRINTED(part->name), PRINTED(item->entry.name));
        }
    }
}

/** Judges every declaration of a name, each by its own comment or else by the one they share. */
static void check_item(reference_judge *judge, const reference_file *file, const reference_declaration *first) {
    source_text shared = reference_item_comment(file, first);
    size_t index = (size_t)(first - file->declarations);
    if (shared.length == 0) {
        report_add(judge->out, SEVERITY_REFUSED, judge->path, first->entry.name.line, "item-without-comment",
                   "%.*s has no comment", PRINTED(first->entry.name));
    }
    for (; index != REFERENCE_NONE; index = file->declarations[index].next) {
        const reference_declaration *item = &file->declarations[index];
        const source_text *comment = item->entry.comment.length > 0 ? &item->entry.comment : &shared;
        if (comment->length > 0) {
            check_entry(judge, &item->entry, comment);
            check_parts(judge, item, comment);
        }
    }
}

static void report_missing(const reference_judge *judge) {
    if (judge->missing_count == 1) {
        report_add(judge->out, SEVERITY_WARNED, judge->path, judge->first_missing.line, "param-missing",
                   "1 parameter has no @param, it is %.*s of %.*s", PRINTED(judge->first_missing),
                   PRINTED(judge->first_owner));
    } else if (judge->missing_count > 1) {
        report_add(judge->out, SEVERITY_WARNED, judge->path, judge->first_missing.line, "param-missing",
                   "%zu parameters have no @param, the first is %.*s of %.*s", judge->missing_count,
                   PRINTED(judge->first_missing), PRINTED(judge->first_owner));
    }
}

void reference_check(const reference_file *file, report *out) {
    reference_judge judge;
    size_t index;
    memset(&judge, 0, sizeof judge);
    judge.path = file->path;
    judge.out = out;
    for (index = 0; index < file->declaration_count; index++) {
        if (file->declarations[index].is_first) {
            check_item(&judge, file, &file->declarations[index]);
        }
    }
    report_missing(&judge);
    for (index = 0; index < file->not_shown_count; index++) {
        char *summary = source_text_summary(&file->not_shown[index]);
        report_add(out, SEVERITY_WARNED, file->path, file->not_shown[index].line, "not-shown",
                   "%s is not on the page", summary);
        free(summary);
    }
}
