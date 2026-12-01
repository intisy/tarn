#include "written.h"

#include "markdown.h"
#include "memory.h"
#include "path.h"
#include "records.h"
#include "text.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static const char *const record_files[] = {"TASKS.md", "DECISIONS.md", "HANDOFF.md", "FAQ.md"};
static const char *const record_folders[] = {"plans", "specs", "records"};
static const char *const archive_folders[] = {"archive", "archived"};
static const char source_mirror[] = "docs/source/";

static int in_list(const char *name, size_t length, const char *const *names, size_t count) {
    size_t index;
    for (index = 0; index < count; index++) {
        if (strlen(names[index]) == length && strncmp(names[index], name, length) == 0) {
            return 1;
        }
    }
    return 0;
}

/** Whether any folder of path (not its file name) is one of names. */
static int has_folder_in(const char *path, const char *const *names, size_t count) {
    const char *start = path;
    const char *slash;
    while ((slash = strchr(start, '/')) != NULL) {
        if (in_list(start, (size_t)(slash - start), names, count)) {
            return 1;
        }
        start = slash + 1;
    }
    return 0;
}

const char *tarn_written_kind(const char *path) {
    const char *name = path_base_name(path);
    if (has_folder_in(path, archive_folders, sizeof archive_folders / sizeof archive_folders[0])) {
        return TARN_KIND_ARCHIVED;
    }
    if (in_list(name, strlen(name), record_files, sizeof record_files / sizeof record_files[0]) ||
        has_folder_in(path, record_folders, sizeof record_folders / sizeof record_folders[0])) {
        return TARN_KIND_RECORD;
    }
    if (text_starts_with(path, "docs/") || strchr(path, '/') == NULL) {
        return TARN_KIND_CURRENT;
    }
    return TARN_KIND_OTHER;
}

int tarn_written_reads(const char *path) {
    const char *name = path_base_name(path);
    size_t length = strlen(name);
    return length > 3 && text_equal_ignoring_case(name + length - 3, ".md") && strcmp(name, "CONTENT.md") != 0;
}

static void insert_section(tarn_store *store, const tarn_written_source *source, const markdown_section *section,
                           const char *kind) {
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(tarn_store_database(store),
                           "INSERT INTO section(title, body, repo, blob, file, line, tarn_kind) "
                           "VALUES (?, ?, ?, ?, ?, ?, ?)",
                           -1, &statement, NULL) != SQLITE_OK) {
        return;
    }
    sqlite3_bind_text(statement, 1, section->title, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 2, section->body, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 3, source->repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 4, source->blob, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 5, source->path, -1, SQLITE_STATIC);
    sqlite3_bind_int64(statement, 6, (long long)section->line);
    sqlite3_bind_text(statement, 7, kind, -1, SQLITE_STATIC);
    sqlite3_step(statement);
    sqlite3_finalize(statement);
}

void tarn_written_insert_link(tarn_store *store, const tarn_written_source *source, size_t line, const char *target,
                              const char *relation) {
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(tarn_store_database(store),
                           "INSERT INTO link(repo, blob, file, line, target, relation) VALUES (?, ?, ?, ?, ?, ?)", -1,
                           &statement, NULL) != SQLITE_OK) {
        return;
    }
    sqlite3_bind_text(statement, 1, source->repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 2, source->blob, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 3, source->path, -1, SQLITE_STATIC);
    sqlite3_bind_int64(statement, 4, (long long)line);
    sqlite3_bind_text(statement, 5, target, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 6, relation, -1, SQLITE_STATIC);
    sqlite3_step(statement);
    sqlite3_finalize(statement);
}

/** The first paragraph after a doc's first heading, as indexes into its lines: [first, end). */
static int status_paragraph(const markdown_document *document, size_t *first, size_t *end) {
    size_t index = 0;
    while (index < document->text.count &&
           (document->fenced[index] || markdown_heading_level(document->text.lines[index].text) == 0)) {
        index++;
    }
    index++;
    while (index < document->text.count && text_is_blank(document->text.lines[index].text)) {
        index++;
    }
    *first = index;
    while (index < document->text.count && !text_is_blank(document->text.lines[index].text) &&
           markdown_heading_level(document->text.lines[index].text) == 0) {
        index++;
    }
    *end = index;
    return *end > *first;
}

static int starts_ignoring_case(const char *text, const char *word) {
    size_t index;
    for (index = 0; word[index] != '\0'; index++) {
        if (tolower((unsigned char)text[index]) != word[index]) {
            return 0;
        }
    }
    return 1;
}

/** Whether a status line reads as superseded: it opens with the word, marks and `Largely` aside, or says `Status:` it. */
static int reads_superseded(const char *line) {
    const char *at = line;
    const char *status = strstr(line, "Status:");
    while (*at != '\0' && (strchr("> *_", *at) != NULL || (unsigned char)*at >= 0x80)) {
        at++;
    }
    if (starts_ignoring_case(at, "largely ")) {
        at += strlen("largely ");
    }
    if (starts_ignoring_case(at, "superseded")) {
        return 1;
    }
    if (status == NULL) {
        return 0;
    }
    status += strlen("Status:");
    while (*status == ' ' || *status == '*') {
        status++;
    }
    return starts_ignoring_case(status, "superseded");
}

/** Each `.md` a status line names in a code span, resolved against the file's folder when it holds no slash. */
static void insert_code_span_replacements(tarn_store *store, const tarn_written_source *source, const text_line *line) {
    const char *open = strchr(line->text, '`');
    while (open != NULL) {
        const char *close = strchr(open + 1, '`');
        char *name;
        if (close == NULL) {
            return;
        }
        name = memory_copy_bytes(open + 1, (size_t)(close - open - 1));
        if (text_ends_with(name, ".md") && strchr(name, ' ') == NULL) {
            char *folder = path_parent(source->path);
            char *target = strchr(name, '/') == NULL ? path_join(folder, name) : memory_copy_string(name);
            tarn_written_insert_link(store, source, line->number, target, "superseded-by");
            free(target);
            free(folder);
        }
        free(name);
        open = strchr(close + 1, '`');
    }
}

/**
 * A record whose status line, the first paragraph under its title, says it is superseded (`records.md` rule 6) is
 * kinded superseded, and each doc that line names is linked as its replacement.
 */
static const char *superseded_kind(tarn_store *store, const tarn_written_source *source,
                                   const markdown_document *document) {
    size_t first;
    size_t end;
    size_t index;
    int superseded = 0;
    if (!status_paragraph(document, &first, &end)) {
        return TARN_KIND_RECORD;
    }
    for (index = first; index < end && !superseded; index++) {
        superseded = reads_superseded(document->text.lines[index].text);
    }
    if (!superseded) {
        return TARN_KIND_RECORD;
    }
    for (index = 0; index < document->link_count; index++) {
        size_t line = document->links[index].line;
        if (line >= document->text.lines[first].number && line <= document->text.lines[end - 1].number &&
            text_ends_with(document->links[index].target, ".md")) {
            tarn_written_insert_link(store, source, line, document->links[index].target, "superseded-by");
        }
    }
    for (index = first; index < end; index++) {
        insert_code_span_replacements(store, source, &document->text.lines[index]);
    }
    return TARN_KIND_SUPERSEDED;
}

static void index_sections(tarn_store *store, const tarn_written_source *source, const markdown_document *document) {
    const char *kind = tarn_written_kind(source->path);
    size_t index;
    if (strcmp(kind, TARN_KIND_RECORD) == 0) {
        kind = superseded_kind(store, source, document);
    }
    for (index = 0; index < document->section_count; index++) {
        insert_section(store, source, &document->sections[index], kind);
    }
}

static void index_links(tarn_store *store, const tarn_written_source *source, const markdown_document *document) {
    size_t index;
    for (index = 0; index < document->link_count; index++) {
        tarn_written_insert_link(store, source, document->links[index].line, document->links[index].target,
                                 "links-to");
    }
}

/** A `docs/source/<folder>/README.md` explains `<folder>`; `docs/source/README.md` explains the repo root, `.`. */
static void index_explains(tarn_store *store, const tarn_written_source *source) {
    size_t prefix = sizeof source_mirror - 1;
    size_t length = strlen(source->path);
    char *folder;
    if (!text_starts_with(source->path, source_mirror) || strcmp(path_base_name(source->path), "README.md") != 0) {
        return;
    }
    folder = length - prefix > strlen("README.md") ? memory_copy_bytes(source->path + prefix,
                                                                       length - prefix - strlen("/README.md"))
                                                   : memory_copy_string(".");
    tarn_written_insert_link(store, source, 1, folder, "explains");
    free(folder);
}

void tarn_written_index(tarn_store *store, const tarn_written_source *source) {
    const char *name = path_base_name(source->path);
    markdown_document document;
    if (!tarn_written_reads(source->path)) {
        return;
    }
    markdown_parse(source->content, source->length, source->path, &document);
    if (strcmp(name, "FAQ.md") == 0) {
        tarn_records_index_faq(store, source, &document);
    } else {
        index_sections(store, source, &document);
        index_links(store, source, &document);
    }
    if (strcmp(name, "TASKS.md") == 0) {
        tarn_records_index_tasks(store, source, &document);
    } else if (strcmp(name, "DECISIONS.md") == 0) {
        tarn_records_index_decisions(store, source, &document);
    }
    index_explains(store, source);
    markdown_document_free(&document);
}

static int ends_sentence(const char *text, size_t index) {
    char next = text[index + 1];
    return (text[index] == '.' || text[index] == '!' || text[index] == '?') &&
           (next == '\0' || next == ' ' || next == '\n');
}

/** The first sentence of text, never ending inside inline code. */
static char *first_sentence(const char *text) {
    size_t index;
    int in_code = 0;
    for (index = 0; text[index] != '\0'; index++) {
        if (text[index] == '`') {
            in_code = !in_code;
        } else if (!in_code && ends_sentence(text, index)) {
            return memory_copy_bytes(text, index + 1);
        }
    }
    return memory_copy_string(text);
}

char *tarn_written_purpose(const char *content, size_t length) {
    markdown_document document;
    char *paragraph;
    char *sentence = NULL;
    markdown_parse(content, length, "README.md", &document);
    paragraph = markdown_first_paragraph(&document);
    if (paragraph != NULL && paragraph[0] != '\0') {
        sentence = first_sentence(paragraph);
        if (strstr(sentence, TEXT_PLACEHOLDER) != NULL) {
            free(sentence);
            sentence = NULL;
        }
    }
    free(paragraph);
    markdown_document_free(&document);
    return sentence;
}
