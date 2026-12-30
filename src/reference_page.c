#include "reference_page.h"

#include "doc_comment.h"
#include "path.h"
#include "reference_text.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

/** The names a part stands inside, from its item down; no deeper than a reader lets brackets nest. */
#define MAXIMUM_PART_DEPTH 64u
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

typedef struct {
    text_builder text;
    const reference_file *file;
    reference_place place;
} page_writer;

static void start_block(page_writer *writer, size_t indent) {
    text_builder_append_text(&writer->text, "\n\n");
    for (; indent > 0; indent--) {
        text_builder_append_character(&writer->text, ' ');
    }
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

static void write_section(page_writer *writer, const doc_section *section, size_t indent) {
    start_block(writer, indent);
    text_builder_append_text(&writer->text, "**");
    write_label(writer, &section->word);
    text_builder_append_text(&writer->text, section->text.length > 0 ? ":** " : "**");
    if (section->text.length > 0) {
        reference_write_text(&writer->text, &writer->place, &section->text, indent, 1);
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
        size_t spaces;
        if (!doc_section_is(section, "param") || section->argument.length == 0) {
            continue;
        }
        if (is_first) {
            start_block(writer, indent);
            text_builder_append_text(&writer->text, "**Parameters**");
            start_block(writer, indent);
        } else {
            text_builder_append_character(&writer->text, '\n');
            for (spaces = 0; spaces < indent; spaces++) {
                text_builder_append_character(&writer->text, ' ');
            }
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
            write_section(writer, section, indent);
        }
    }
    write_parameters(writer, &parsed, indent);
    for (index = 0; index < parsed.count; index++) {
        if (is_result(&parsed.sections[index])) {
            write_section(writer, &parsed.sections[index], indent);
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

/** Lists every value, and each member that has a comment: the code above shows the others already. */
static void write_parts(page_writer *writer, const reference_declaration *item) {
    const source_text *names[MAXIMUM_PART_DEPTH + 1];
    size_t index;
    int is_first = 1;
    names[0] = &item->entry.name;
    for (index = 0; index < item->part_count; index++) {
        const reference_entry *part = &item->parts[index];
        if (part->depth < MAXIMUM_PART_DEPTH) {
            names[part->depth + 1] = &part->name;
        }
        if (item->kind != REFERENCE_ENUM && !part->is_global && part->comment.length == 0) {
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

static void write_declaration(page_writer *writer, const reference_declaration *item) {
    text_builder code = {0};
    if (item->entry.condition != REFERENCE_NONE) {
        start_block(writer, 0);
        text_builder_append_text(&writer->text, "Under ");
        write_conditions(writer, item->entry.condition, REFERENCE_NONE);
        text_builder_append_character(&writer->text, '.');
    }
    start_block(writer, 0);
    writer->file->write_code(&item->entry.declaration, 0, &code);
    reference_write_code_block(&writer->text, writer->file->language, code.text, code.length, 0);
    text_builder_free(&code);
    if (item->entry.comment.length > 0) {
        write_comment(writer, &item->entry.comment, 0, NULL);
    }
    write_parts(writer, item);
}

static int is_too_large(const page_writer *writer) {
    return writer->text.length > REFERENCE_MAXIMUM_PAGE_BYTES;
}

/** Writes an item with every declaration of its name. */
static void write_item(page_writer *writer, const reference_declaration *item) {
    size_t index = (size_t)(item - writer->file->declarations);
    writer->place.item = item->entry.name;
    start_block(writer, 0);
    if (!item->is_anonymous) {
        text_builder_append_text(&writer->text, "<a id=\"");
        append_slice(writer, &item->entry.name);
        text_builder_append_text(&writer->text, "\"></a>\n\n");
    }
    text_builder_append_text(&writer->text, "## ");
    reference_write_code_span(&writer->text, item->entry.name.start, item->entry.name.length);
    for (; index != REFERENCE_NONE && !is_too_large(writer); index = writer->file->declarations[index].next) {
        write_declaration(writer, &writer->file->declarations[index]);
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

static void write_head(page_writer *writer, const char *page) {
    const char *extension = strrchr(writer->file->path, '.');
    text_builder_append_text(&writer->text, "# ");
    text_builder_append(&writer->text, page, strlen(page) - strlen(".md"));
    text_builder_append_text(&writer->text, extension == NULL ? "" : extension);
    if (writer->file->comment.length > 0) {
        write_comment(writer, &writer->file->comment, 0, NULL);
    }
    text_builder_append_text(&writer->text, "\n\nMade from ");
    reference_write_code_span(&writer->text, writer->file->path, strlen(writer->file->path));
    text_builder_append_text(&writer->text, " and the comments in it.");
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
    for (index = 0; index < writer.file->declaration_count && !is_too_large(&writer); index++) {
        if (writer.file->declarations[index].is_first) {
            write_item(&writer, &writer.file->declarations[index]);
        }
    }
    write_not_shown(&writer);
    text_builder_append_character(&writer.text, '\n');
    free(page);
    if (is_too_large(&writer)) {
        report_add(out, SEVERITY_REFUSED, files[file].path, 0, "page-too-large",
                   "its page would hold more than %u bytes", REFERENCE_MAXIMUM_PAGE_BYTES);
        text_builder_free(&writer.text);
        return NULL;
    }
    return text_builder_take(&writer.text);
}

/** The first sentence of the first paragraph of what a file says of itself. */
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

static void write_index_line(page_writer *writer, const reference_file *file) {
    char *page = reference_page_path(file->path);
    const char *extension = strrchr(file->path, '.');
    doc_comment comment;
    source_text sentence;
    text_builder_append_text(&writer->text, "\n- [");
    text_builder_append(&writer->text, page, strlen(page) - strlen(".md"));
    text_builder_append_text(&writer->text, extension == NULL ? "" : extension);
    text_builder_append_text(&writer->text, "](");
    text_builder_append_text(&writer->text, page);
    text_builder_append_character(&writer->text, ')');
    free(page);
    if (file->comment.length == 0) {
        return;
    }
    doc_comment_parse(&file->comment, &comment);
    sentence = first_sentence(&comment);
    if (sentence.length > 0) {
        text_builder_append_text(&writer->text, ": ");
        reference_write_text(&writer->text, &writer->place, &sentence, PART_INDENT, 1);
    }
    doc_comment_free(&comment);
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
