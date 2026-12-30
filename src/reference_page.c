#include "reference_page.h"

#include "doc_comment.h"
#include "memory.h"
#include "path.h"
#include "reference_text.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

/** How deep parts and conditions are followed; no reader lets either nest deeper. */
#define MAXIMUM_DEPTH 64u
#define PART_INDENT 2u

typedef struct {
    const char *word;
    const char *label;
} word_label;

/** What a word is called on the page when its own name does not say it; any other word stands under its name. */
static const word_label labels[] = {
    {"implNote", "Implementation note"}, {"implSpec", "Implementation"}, {"apiNote", "Note"},
    {"see", "See also"},                 {"sa", "See also"},             {"retval", "Returns"},
    {"return", "Returns"},               {"returns", "Returns"},
};

/** A part of the overview, for the kinds whose bits are set. */
typedef struct {
    const char *title;
    unsigned int kinds;
} overview_group;

static const overview_group overview_groups[] = {
    {"Functions", 1u << REFERENCE_FUNCTION},
    {"Types", 1u << REFERENCE_RECORD | 1u << REFERENCE_ENUM | 1u << REFERENCE_TYPE},
    {"Constants and macros", 1u << REFERENCE_CONSTANT},
    {"Variables", 1u << REFERENCE_VARIABLE},
};

/** The conditions a declaration stands under, the outermost first. */
typedef struct {
    size_t items[MAXIMUM_DEPTH];
    size_t count;
} condition_path;

typedef struct {
    text_builder text;
    const reference_file *file;
    reference_place place;
} page_writer;

static void start_block(page_writer *writer, size_t indent) {
    text_builder_append_text(&writer->text, "\n\n");
    text_builder_append_repeated(&writer->text, ' ', indent);
}

static void append_slice(page_writer *writer, const source_text *text) {
    text_builder_append(&writer->text, text->start, text->length);
}

static void write_label(page_writer *writer, const source_text *word) {
    size_t index;
    for (index = 0; index < sizeof labels / sizeof labels[0]; index++) {
        if (source_text_is(word, labels[index].word)) {
            text_builder_append_text(&writer->text, labels[index].label);
            return;
        }
    }
    text_builder_append_character(&writer->text, word->start[0] >= 'a' && word->start[0] <= 'z'
                                                     ? (char)(word->start[0] - 'a' + 'A')
                                                     : word->start[0]);
    text_builder_append(&writer->text, word->start + 1, word->length - 1);
}

static int is_description(const doc_section *section) {
    return section->word.length == 0 || doc_section_is(section, "file");
}

static int is_result(const doc_section *section) {
    return doc_section_is(section, "return") || doc_section_is(section, "retval");
}

/** Writes the text that stands under no word; the first may go on in an open line. */
static void write_description(page_writer *writer, const doc_comment *comment, size_t indent, const char *lead) {
    size_t index;
    int is_line_open = lead != NULL;
    for (index = 0; index < comment->count; index++) {
        const doc_section *section = &comment->sections[index];
        if (!is_description(section) || section->text.length == 0) {
            continue;
        }
        if (is_line_open) {
            text_builder_append_text(&writer->text, lead);
        } else {
            start_block(writer, indent);
        }
        reference_write_text(&writer->text, &writer->place, &section->text, indent, is_line_open);
        is_line_open = 0;
    }
}

static void write_section(page_writer *writer, const doc_section *section, const source_text *text, size_t indent) {
    start_block(writer, indent);
    text_builder_append_text(&writer->text, "**");
    write_label(writer, &section->word);
    text_builder_append_text(&writer->text, text->length > 0 ? ":** " : "**");
    if (text->length > 0) {
        reference_write_text(&writer->text, &writer->place, text, indent, 1);
    }
}

/** Writes a result, and each line after it that opens with a label of its own as a paragraph. */
static void write_result(page_writer *writer, const doc_section *section, size_t indent) {
    const source_text *text = &section->text;
    size_t start = doc_next_labelled_line(text, 0);
    source_text result = source_text_from(text->start, start, text->line);
    write_section(writer, section, &result, indent);
    while (start < text->length) {
        size_t end = doc_next_labelled_line(text, start);
        source_text paragraph = source_text_from(text->start + start, end - start, 0);
        start_block(writer, indent);
        reference_write_text(&writer->text, &writer->place, &paragraph, indent, 0);
        start = end;
    }
}

static void write_parameter(page_writer *writer, const doc_section *section, size_t indent) {
    text_builder_append_text(&writer->text, "- ");
    reference_write_code_span(&writer->text, section->argument.start, section->argument.length);
    if (section->option.length > 0) {
        text_builder_append_text(&writer->text, " (");
        reference_write_text(&writer->text, &writer->place, &section->option, indent, 1);
        text_builder_append_character(&writer->text, ')');
    }
    if (section->text.length > 0) {
        text_builder_append_text(&writer->text, ": ");
        reference_write_text(&writer->text, &writer->place, &section->text, indent + PART_INDENT, 1);
    }
}

static void write_parameters(page_writer *writer, const doc_comment *comment, size_t indent) {
    size_t index;
    int is_first = 1;
    for (index = 0; index < comment->count; index++) {
        const doc_section *section = &comment->sections[index];
        if (!doc_section_is(section, "param") || section->argument.length == 0) {
            continue;
        }
        if (is_first) {
            start_block(writer, indent);
            text_builder_append_text(&writer->text, "**Parameters**");
            start_block(writer, indent);
        } else {
            text_builder_append_character(&writer->text, '\n');
            text_builder_append_repeated(&writer->text, ' ', indent);
        }
        write_parameter(writer, section, indent);
        is_first = 0;
    }
}

/** Writes a comment: what it says, what stands under its words, the parameters, and last the result. */
static void write_comment(page_writer *writer, const source_text *comment, size_t indent, const char *lead) {
    doc_comment parsed;
    size_t index;
    doc_comment_parse(comment, &parsed);
    write_description(writer, &parsed, indent, lead);
    for (index = 0; index < parsed.count; index++) {
        const doc_section *section = &parsed.sections[index];
        if (!is_description(section) && !is_result(section) && !doc_section_is(section, "param")) {
            write_section(writer, section, &section->text, indent);
        }
    }
    write_parameters(writer, &parsed, indent);
    for (index = 0; index < parsed.count; index++) {
        if (is_result(&parsed.sections[index])) {
            write_result(writer, &parsed.sections[index], indent);
        }
    }
    doc_comment_free(&parsed);
}

static void write_condition_line(page_writer *writer, const source_text *directive) {
    char *line = source_text_summary(directive);
    reference_write_code_span(&writer->text, line, strlen(line));
    free(line);
}

/** Names the conditions from the innermost up to `outer`, which is not named. */
static void write_conditions(page_writer *writer, size_t condition, size_t outer) {
    const char *separator = "";
    while (condition != REFERENCE_NONE && condition != outer) {
        const reference_condition *current = &writer->file->conditions[condition];
        text_builder_append_text(&writer->text, separator);
        if (current->branch.length > 0) {
            write_condition_line(writer, &current->branch);
            text_builder_append_text(&writer->text, " of ");
        }
        write_condition_line(writer, &current->opening);
        separator = ", inside ";
        condition = current->outer;
    }
}

/** Writes the anchor of a part: a global one by its name alone, any other by the names it stands inside. */
static void write_part_anchor(page_writer *writer, const reference_entry *part, const source_text *const *names) {
    size_t depth;
    text_builder_append_text(&writer->text, "<a id=\"");
    for (depth = 0; depth <= part->depth && !part->is_global; depth++) {
        append_slice(writer, names[depth]);
        text_builder_append_character(&writer->text, '.');
    }
    append_slice(writer, &part->name);
    text_builder_append_text(&writer->text, "\"></a>");
}

static void write_part(page_writer *writer, const reference_declaration *item, const reference_entry *part,
                       const source_text *const *names) {
    text_builder code = {0};
    text_builder_append_text(&writer->text, "- ");
    write_part_anchor(writer, part, names);
    writer->file->write_code(&part->declaration, 1, &code);
    reference_write_code_span(&writer->text, code.text, code.length);
    text_builder_free(&code);
    if (part->condition != item->entry.condition && part->condition != REFERENCE_NONE) {
        text_builder_append_text(&writer->text, " (under ");
        write_conditions(writer, part->condition, item->entry.condition);
        text_builder_append_character(&writer->text, ')');
    }
    if (part->comment.length > 0) {
        write_comment(writer, &part->comment, PART_INDENT, ": ");
    }
}

/** Whether a part has a line of its own: every value, and a member with a comment; the code shows the others already. */
static int is_listed(const reference_declaration *item, const reference_entry *part) {
    return item->kind == REFERENCE_ENUM || part->is_global || part->comment.length > 0;
}

static int has_listed_part(const reference_declaration *item) {
    size_t index = 0;
    while (index < item->part_count && !is_listed(item, &item->parts[index])) {
        index++;
    }
    return index < item->part_count;
}

static void write_parts(page_writer *writer, const reference_declaration *item) {
    const source_text *names[MAXIMUM_DEPTH + 1];
    size_t index;
    int is_first = 1;
    names[0] = &item->entry.name;
    for (index = 0; index < item->part_count; index++) {
        const reference_entry *part = &item->parts[index];
        if (part->depth < MAXIMUM_DEPTH) {
            names[part->depth + 1] = &part->name;
        }
        if (!is_listed(item, part)) {
            continue;
        }
        if (is_first) {
            start_block(writer, 0);
            text_builder_append_text(&writer->text,
                                     item->kind == REFERENCE_ENUM ? "**Values**\n\n" : "**Members**\n\n");
        } else {
            text_builder_append_character(&writer->text, '\n');
        }
        write_part(writer, item, part, names);
        is_first = 0;
    }
}

static int is_too_large(const text_builder *text) {
    return text->length > REFERENCE_MAXIMUM_PAGE_BYTES;
}

static void write_condition_sentence(page_writer *writer, size_t condition) {
    start_block(writer, 0);
    text_builder_append_text(&writer->text, "Under ");
    write_conditions(writer, condition, REFERENCE_NONE);
    text_builder_append_character(&writer->text, '.');
}

static void read_condition_path(const reference_file *file, size_t condition, condition_path *path) {
    size_t place = 0;
    size_t outer = condition;
    for (; outer != REFERENCE_NONE && place < MAXIMUM_DEPTH; outer = file->conditions[outer].outer) {
        place++;
    }
    path->count = place;
    for (; place > 0; condition = file->conditions[condition].outer) {
        path->items[--place] = condition;
    }
}

static void write_code_line(const reference_file *file, const source_text *line, text_builder *code) {
    if (line->length > 0) {
        file->write_code(line, 0, code);
        text_builder_append_character(code, '\n');
    }
}

/** Writes the lines that lead from the branch `after`, or from outside with REFERENCE_NONE, to another of a condition. */
static void write_branches(const reference_file *file, size_t condition, size_t after, text_builder *code) {
    size_t *branches = NULL;
    size_t count = 0;
    size_t capacity = 0;
    size_t branch = condition;
    for (; branch != REFERENCE_NONE && branch != after; branch = file->conditions[branch].previous) {
        branches = memory_make_room(branches, count, &capacity, sizeof *branches);
        branches[count++] = branch;
    }
    if (after == REFERENCE_NONE) {
        write_code_line(file, &file->conditions[condition].opening, code);
    }
    while (count > 0) {
        write_code_line(file, &file->conditions[branches[--count]].branch, code);
    }
    free(branches);
}

/** Closes and opens conditions so that the next line of the code stands under `next` instead of `open`. */
static void change_conditions(const reference_file *file, const condition_path *open, const condition_path *next,
                              text_builder *code) {
    size_t shared = 0;
    size_t level = open->count;
    size_t after = REFERENCE_NONE;
    while (shared < open->count && shared < next->count && open->items[shared] == next->items[shared]) {
        shared++;
    }
    if (shared < open->count && shared < next->count &&
        file->conditions[open->items[shared]].opening.start == file->conditions[next->items[shared]].opening.start) {
        after = open->items[shared];
    }
    while (level > shared + (after != REFERENCE_NONE)) {
        write_code_line(file, &file->conditions[open->items[--level]].closing, code);
    }
    for (level = shared; level < next->count; level++) {
        write_branches(file, next->items[level], level == shared ? after : REFERENCE_NONE, code);
    }
}

/** Writes every declaration of a name as one block, each between the lines of its conditions. */
static void write_forms(page_writer *writer, size_t index, text_builder *code) {
    const reference_file *file = writer->file;
    condition_path open = {{0}, 0};
    condition_path next = {{0}, 0};
    for (; index != REFERENCE_NONE && !is_too_large(code); index = file->declarations[index].next) {
        const reference_entry *entry = &file->declarations[index].entry;
        read_condition_path(file, entry->condition, &next);
        change_conditions(file, &open, &next, code);
        write_code_line(file, &entry->declaration, code);
        open = next;
    }
    next.count = 0;
    change_conditions(file, &open, &next, code);
}

/** Writes the comment and parts of one form of an item; `shown` is the comment written last, which is not repeated. */
static void write_details(page_writer *writer, const reference_declaration *form, int has_other_forms,
                          source_text *shown) {
    const source_text *comment = &form->entry.comment;
    int has_comment = comment->length > 0 && !source_text_equal(comment, shown);
    int is_own = has_listed_part(form) || (has_comment && shown->length > 0);
    if (has_other_forms && is_own && form->entry.condition != REFERENCE_NONE) {
        write_condition_sentence(writer, form->entry.condition);
    }
    if (has_comment) {
        write_comment(writer, comment, 0, NULL);
        *shown = *comment;
    }
    write_parts(writer, form);
}

/** Writes an item with every declaration of its name. */
static void write_item(page_writer *writer, const reference_declaration *item) {
    size_t index = (size_t)(item - writer->file->declarations);
    int has_other_forms = item->next != REFERENCE_NONE;
    source_text shown = {NULL, 0, 0};
    text_builder code = {0};
    writer->place.item = item->entry.name;
    start_block(writer, 0);
    if (!item->is_anonymous) {
        text_builder_append_text(&writer->text, "<a id=\"");
        append_slice(writer, &item->entry.name);
        text_builder_append_text(&writer->text, "\"></a>\n\n");
    }
    text_builder_append_text(&writer->text, "## ");
    reference_write_code_span(&writer->text, item->entry.name.start, item->entry.name.length);
    if (has_other_forms) {
        write_forms(writer, index, &code);
    } else {
        if (item->entry.condition != REFERENCE_NONE) {
            write_condition_sentence(writer, item->entry.condition);
        }
        write_code_line(writer->file, &item->entry.declaration, &code);
    }
    start_block(writer, 0);
    reference_write_code_block(&writer->text, writer->file->language, code.text, code.length, 0);
    text_builder_free(&code);
    for (; index != REFERENCE_NONE && !is_too_large(&writer->text); index = writer->file->declarations[index].next) {
        write_details(writer, &writer->file->declarations[index], has_other_forms, &shown);
    }
}

static void write_not_shown(page_writer *writer) {
    size_t index;
    for (index = 0; index < writer->file->not_shown_count; index++) {
        char line[48];
        char *summary = source_text_summary(&writer->file->not_shown[index]);
        text_builder_append_text(&writer->text, index == 0 ? "\n\n## Not shown\n\n" : "\n");
        snprintf(line, sizeof line, "- Line %zu: ", writer->file->not_shown[index].line);
        text_builder_append_text(&writer->text, line);
        reference_write_code_span(&writer->text, summary, strlen(summary));
        free(summary);
    }
}

/** Writes what a page is called: its path with the extension of the file it is made from. */
static void write_title(page_writer *writer, const char *page, const reference_file *file) {
    const char *extension = strrchr(file->path, '.');
    text_builder_append(&writer->text, page, strlen(page) - strlen(".md"));
    text_builder_append_text(&writer->text, extension == NULL ? "" : extension);
}

static void write_head(page_writer *writer, const char *page) {
    text_builder_append_text(&writer->text, "# ");
    write_title(writer, page, writer->file);
    if (writer->file->comment.length > 0) {
        write_comment(writer, &writer->file->comment, 0, NULL);
    }
    text_builder_append_text(&writer->text, "\n\nMade from ");
    reference_write_code_span(&writer->text, writer->file->path, strlen(writer->file->path));
    text_builder_append_text(&writer->text, " and the comments in it.");
}

/** The first sentence of the first paragraph that stands under no word. */
static source_text first_sentence(const doc_comment *comment) {
    source_text sentence = {NULL, 0, 0};
    size_t index;
    for (index = 0; index < comment->count && sentence.length == 0; index++) {
        if (is_description(&comment->sections[index])) {
            sentence = comment->sections[index].text;
        }
    }
    for (index = 1; index < sentence.length; index++) {
        if (sentence.start[index] == '\n' && sentence.start[index - 1] == '\n') {
            sentence.length = index - 1;
        }
    }
    sentence.length = sentence.length == 0 ? 0 : text_first_sentence(sentence.start, sentence.length);
    return sentence;
}

/** The text with each line end a space, so that no line of it opens a list or a block of code. */
static char *join_lines(const source_text *text) {
    char *line = memory_copy_bytes(text->start, text->length);
    size_t index;
    for (index = 0; index < text->length; index++) {
        line[index] = line[index] == '\n' ? ' ' : line[index];
    }
    return line;
}

/** Ends a line of a list with the first sentence of a comment, when it has one. */
static void write_summary(page_writer *writer, const source_text *comment) {
    doc_comment parsed;
    source_text sentence;
    if (comment->length == 0) {
        return;
    }
    doc_comment_parse(comment, &parsed);
    sentence = first_sentence(&parsed);
    if (sentence.length > 0) {
        char *line = join_lines(&sentence);
        source_text joined = source_text_from(line, sentence.length, sentence.line);
        text_builder_append_text(&writer->text, ": ");
        reference_write_text(&writer->text, &writer->place, &joined, PART_INDENT, 1);
        free(line);
    }
    doc_comment_free(&parsed);
}

/** What an item is; a macro of the same name only says how the item is found. */
static reference_kind overview_kind(const reference_file *file, const reference_declaration *item) {
    size_t index = item->next;
    reference_kind kind = item->kind;
    for (; index != REFERENCE_NONE && kind == REFERENCE_CONSTANT; index = file->declarations[index].next) {
        kind = file->declarations[index].kind;
    }
    return kind;
}

/** Lists an item under its name; one without a name leads to the first of its values. */
static void write_overview_line(page_writer *writer, const reference_declaration *item) {
    source_text comment = reference_item_comment(writer->file, item);
    const reference_entry *target = item->is_anonymous && item->part_count > 0 ? &item->parts[0] : &item->entry;
    writer->place.item = item->entry.name;
    text_builder_append_text(&writer->text, "- [");
    reference_write_code_span(&writer->text, item->entry.name.start, item->entry.name.length);
    text_builder_append_text(&writer->text, "](#");
    append_slice(writer, &target->name);
    text_builder_append_character(&writer->text, ')');
    write_summary(writer, &comment);
}

static void write_overview_group(page_writer *writer, const overview_group *group) {
    size_t index;
    int is_first = 1;
    for (index = 0; index < writer->file->declaration_count && !is_too_large(&writer->text); index++) {
        const reference_declaration *item = &writer->file->declarations[index];
        if (!item->is_first || (group->kinds & 1u << overview_kind(writer->file, item)) == 0) {
            continue;
        }
        if (is_first) {
            start_block(writer, 0);
            text_builder_append_text(&writer->text, "**");
            text_builder_append_text(&writer->text, group->title);
            text_builder_append_text(&writer->text, "**\n\n");
        } else {
            text_builder_append_character(&writer->text, '\n');
        }
        write_overview_line(writer, item);
        is_first = 0;
    }
}

static void write_overview(page_writer *writer) {
    size_t group;
    if (writer->file->declaration_count > 0) {
        text_builder_append_text(&writer->text, "\n\n## Overview");
    }
    for (group = 0; group < sizeof overview_groups / sizeof overview_groups[0]; group++) {
        write_overview_group(writer, &overview_groups[group]);
    }
}

char *reference_write_page(const reference_file *files, size_t file, const reference_names *names, report *out) {
    page_writer writer;
    size_t index;
    char *page = reference_page_path(files[file].path);
    memset(&writer, 0, sizeof writer);
    writer.file = &files[file];
    writer.place.names = names;
    writer.place.files = files;
    writer.place.page = page;
    writer.place.file = file;
    writer.place.language = files[file].language;
    write_head(&writer, page);
    write_overview(&writer);
    for (index = 0; index < writer.file->declaration_count && !is_too_large(&writer.text); index++) {
        if (writer.file->declarations[index].is_first) {
            write_item(&writer, &writer.file->declarations[index]);
        }
    }
    write_not_shown(&writer);
    text_builder_append_character(&writer.text, '\n');
    free(page);
    if (is_too_large(&writer.text)) {
        report_add(out, SEVERITY_REFUSED, files[file].path, 0, "page-too-large",
                   "its page would hold more than %u bytes", REFERENCE_MAXIMUM_PAGE_BYTES);
        text_builder_free(&writer.text);
        return NULL;
    }
    return text_builder_take(&writer.text);
}

static void write_index_line(page_writer *writer, const reference_file *file) {
    char *page = reference_page_path(file->path);
    text_builder_append_text(&writer->text, "\n- [");
    write_title(writer, page, file);
    text_builder_append_text(&writer->text, "](");
    text_builder_append_text(&writer->text, page);
    text_builder_append_character(&writer->text, ')');
    free(page);
    write_summary(writer, &file->comment);
}

char *reference_write_index(const reference_file *files, size_t file_count, const reference_names *names) {
    page_writer writer;
    size_t index;
    memset(&writer, 0, sizeof writer);
    writer.place.names = names;
    writer.place.files = files;
    writer.place.page = REFERENCE_INDEX_PAGE;
    writer.place.file = REFERENCE_NONE;
    writer.place.language = "";
    text_builder_append_text(&writer.text, "# Reference\n");
    for (index = 0; index < file_count; index++) {
        write_index_line(&writer, &files[index]);
    }
    text_builder_append_character(&writer.text, '\n');
    return text_builder_take(&writer.text);
}
