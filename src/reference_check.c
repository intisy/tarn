#include "reference_check.h"

#include "doc_comment.h"
#include "memory.h"

#include <stdlib.h>
#include <string.h>

/** What `%.*s` needs to print a name, cut at a length no real one has. */
#define PRINTED(text) (int)((text).length > 200 ? 200 : (text).length), (text).start

/** What one `@param` costs beside its text, for the line it may add to the report. */
#define STEPS_FOR_EACH_SECTION 1024u

/** The file being judged, and its parameters without `@param`, which are counted and told of in one line. */
typedef struct {
    const reference_file *file;
    report *out;
    reference_work work;
    /** 1 once the file was refused for its steps. */
    int is_refused;
    doc_comment_memo comment;
    size_t missing_count;
    source_text first_missing;
    source_text first_owner;
} reference_judge;

/** The entries one comment documents, and the names of all their parameters, sorted; `documented` runs beside them. */
typedef struct {
    const reference_entry **entries;
    size_t entry_count;
    source_text *names;
    char *documented;
    size_t name_count;
    int is_variadic;
    char is_rest_documented;
} documented_entries;

/** Takes the steps of one comment; the first time none are left the file is refused at the comment. */
static int may_judge(reference_judge *judge, size_t line, size_t steps) {
    int has_steps = reference_work_take(&judge->work, steps);
    if (!has_steps && !judge->is_refused) {
        judge->is_refused = 1;
        report_add(judge->out, SEVERITY_REFUSED, judge->file->path, line, "too-many-steps",
                   "judging it takes more than %zu steps, too much is read again for each name here",
                   judge->work.limit);
    }
    return has_steps;
}

static void collect_names(documented_entries *documented) {
    size_t capacity = 0;
    size_t entry;
    size_t index;
    for (entry = 0; entry < documented->entry_count; entry++) {
        const reference_entry *current = documented->entries[entry];
        documented->is_variadic = documented->is_variadic || current->is_variadic;
        for (index = 0; index < current->parameter_count; index++) {
            documented->names = memory_make_room(documented->names, documented->name_count, &capacity,
                                                 sizeof *documented->names);
            documented->names[documented->name_count] = current->parameters[index];
            documented->name_count += current->parameters[index].length > 0;
        }
    }
    source_text_sort(documented->names, documented->name_count);
    documented->documented = memory_allocate(documented->name_count + 1);
    memset(documented->documented, 0, documented->name_count + 1);
}

/** The mark that says a parameter has its `@param`, or NULL when no entry has a parameter of that name. */
static char *find_mark(documented_entries *documented, const source_text *name) {
    size_t place = source_text_find(documented->names, documented->name_count, name);
    return place == REFERENCE_NONE ? NULL : &documented->documented[place];
}

static void check_section(reference_judge *judge, documented_entries *documented, const doc_section *section) {
    source_text owner = documented->entries[0]->name;
    int is_rest = documented->is_variadic && source_text_is(&section->argument, "...");
    char *mark = is_rest ? &documented->is_rest_documented : find_mark(documented, &section->argument);
    if (section->argument.length == 0) {
        report_add(judge->out, SEVERITY_REFUSED, judge->file->path, section->word.line, "param-names-nothing",
                   "a @param of %.*s has no name", PRINTED(owner));
    } else if (mark == NULL) {
        report_add(judge->out, SEVERITY_REFUSED, judge->file->path, section->word.line, "param-names-nothing",
                   "%.*s has no parameter %.*s", PRINTED(owner), PRINTED(section->argument));
    } else if (*mark) {
        report_add(judge->out, SEVERITY_WARNED, judge->file->path, section->word.line, "param-repeated",
                   "%.*s of %.*s has a second @param", PRINTED(section->argument), PRINTED(owner));
    } else {
        *mark = 1;
    }
}

static void check_parameters(reference_judge *judge, documented_entries *documented, const reference_entry *entry) {
    size_t index;
    for (index = 0; index < entry->parameter_count; index++) {
        const source_text *parameter = &entry->parameters[index];
        if (parameter->length == 0) {
            report_add(judge->out, SEVERITY_WARNED, judge->file->path, parameter->line, "param-unnamed",
                       "parameter %zu of %.*s has no name", index + 1, PRINTED(entry->name));
        } else if (!*find_mark(documented, parameter) && judge->missing_count++ == 0) {
            judge->first_missing = *parameter;
            judge->first_owner = entry->name;
        }
    }
}

/** Holds a comment against the parameters of all the entries it documents: one of them having a parameter is enough. */
static void check_comment(reference_judge *judge, const source_text *comment, const reference_entry **entries,
                          size_t count) {
    documented_entries documented;
    const doc_comment *parsed;
    size_t index;
    memset(&documented, 0, sizeof documented);
    documented.entries = entries;
    documented.entry_count = count;
    if (!may_judge(judge, entries[0]->name.line, 0)) {
        return;
    }
    parsed = doc_comment_recall(&judge->comment, comment, &judge->work);
    collect_names(&documented);
    for (index = 0; index < parsed->count; index++) {
        if (doc_section_is(&parsed->sections[index], "param") &&
            may_judge(judge, entries[0]->name.line, STEPS_FOR_EACH_SECTION)) {
            check_section(judge, &documented, &parsed->sections[index]);
        }
    }
    for (index = 0; index < count; index++) {
        check_parameters(judge, &documented, entries[index]);
    }
    free(documented.names);
    free(documented.documented);
}

/** The names a comment's code spans begin with, sorted; the caller frees them. */
static source_text *collect_spans(const source_text *comment, size_t *count) {
    source_text *spans = NULL;
    size_t capacity = 0;
    size_t index;
    *count = 0;
    for (index = 0; index < comment->length; index++) {
        size_t end = index + 1;
        while (comment->start[index] == '`' && end < comment->length && source_text_is_name_part(comment->start[end])) {
            end++;
        }
        if (end > index + 1) {
            spans = memory_make_room(spans, *count, &capacity, sizeof *spans);
            spans[(*count)++] = source_text_from(comment->start + index + 1, end - index - 1, 0);
            index = end - 1;
        }
    }
    source_text_sort(spans, *count);
    return spans;
}

static void check_parts(reference_judge *judge, const reference_declaration *item, const source_text *comment) {
    size_t span_count = 0;
    source_text *spans;
    size_t index;
    if (item->part_count == 0 || !may_judge(judge, item->entry.name.line, comment->length)) {
        return;
    }
    spans = collect_spans(comment, &span_count);
    for (index = 0; index < item->part_count; index++) {
        const reference_entry *part = &item->parts[index];
        if (part->comment.length > 0) {
            check_comment(judge, &part->comment, &part, 1);
        } else if (source_text_find(spans, span_count, &part->name) == REFERENCE_NONE) {
            report_add(judge->out, SEVERITY_WARNED, judge->file->path, part->name.line, "part-without-comment",
                       "%.*s of %.*s has no comment", PRINTED(part->name), PRINTED(item->entry.name));
        }
    }
    free(spans);
}

static const source_text *comment_of(const reference_declaration *form, const source_text *shared) {
    return form->entry.comment.length > 0 ? &form->entry.comment : shared;
}

/** Judges each comment among the declarations of a name; the shared one serves those without their own. */
static void check_item(reference_judge *judge, const reference_file *file, const reference_declaration *first) {
    source_text shared = reference_item_comment(file, first);
    const reference_entry **served = NULL;
    size_t served_count = 0;
    size_t capacity = 0;
    size_t index = (size_t)(first - file->declarations);
    if (shared.length == 0) {
        report_add(judge->out, SEVERITY_REFUSED, file->path, first->entry.name.line, "item-without-comment",
                   "%.*s has no comment", PRINTED(first->entry.name));
        return;
    }
    for (; index != REFERENCE_NONE; index = file->declarations[index].next) {
        const reference_declaration *form = &file->declarations[index];
        const reference_entry *entry = &form->entry;
        if (comment_of(form, &shared)->start == shared.start) {
            served = memory_make_room(served, served_count, &capacity, sizeof *served);
            served[served_count++] = entry;
        } else {
            check_comment(judge, &entry->comment, &entry, 1);
        }
        check_parts(judge, form, comment_of(form, &shared));
    }
    check_comment(judge, &shared, served, served_count);
    free(served);
}

static void report_missing(const reference_judge *judge) {
    if (judge->missing_count == 1) {
        report_add(judge->out, SEVERITY_WARNED, judge->file->path, judge->first_missing.line, "param-missing",
                   "1 parameter has no @param, it is %.*s of %.*s", PRINTED(judge->first_missing),
                   PRINTED(judge->first_owner));
    } else if (judge->missing_count > 1) {
        report_add(judge->out, SEVERITY_WARNED, judge->file->path, judge->first_missing.line, "param-missing",
                   "%zu parameters have no @param, the first is %.*s of %.*s", judge->missing_count,
                   PRINTED(judge->first_missing), PRINTED(judge->first_owner));
    }
}

void reference_check(const reference_file *file, report *out) {
    reference_judge judge;
    size_t index;
    memset(&judge, 0, sizeof judge);
    judge.file = file;
    judge.out = out;
    judge.work = reference_work_for(file);
    for (index = 0; index < file->declaration_count; index++) {
        if (file->declarations[index].is_first) {
            check_item(&judge, file, &file->declarations[index]);
        }
    }
    report_missing(&judge);
    doc_comment_memo_free(&judge.comment);
    for (index = 0; index < file->not_shown_count; index++) {
        char *summary = source_text_summary(&file->not_shown[index]);
        report_add(out, SEVERITY_WARNED, file->path, file->not_shown[index].line, "not-shown",
                   "%s is not on the page", summary);
        free(summary);
    }
}
