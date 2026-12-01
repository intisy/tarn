#include "records.h"

#include "memory.h"
#include "string_list.h"
#include "text.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TASK_NAMES 40

/** The length of a task id such as `S-96`, `ORG-2` or `F-12b` at the start of text, or 0 when there is none. */
static size_t task_id_length(const char *text) {
    size_t index = 0;
    while (isupper((unsigned char)text[index]) || (index > 0 && isdigit((unsigned char)text[index]))) {
        index++;
    }
    if (index == 0 || text[index] != '-' || !isdigit((unsigned char)text[index + 1])) {
        return 0;
    }
    index++;
    while (isdigit((unsigned char)text[index])) {
        index++;
    }
    if (islower((unsigned char)text[index])) {
        index++;
    }
    return text[index] == '\0' || text[index] == ' ' || text[index] == '|' ? index : 0;
}

static void collect_backticked(const char *text, string_list *names) {
    const char *open = strchr(text, '`');
    while (open != NULL && names->count < MAX_TASK_NAMES) {
        const char *close = strchr(open + 1, '`');
        if (close == NULL) {
            return;
        }
        if (close > open + 1) {
            char *name = memory_copy_bytes(open + 1, (size_t)(close - open - 1));
            if (!string_list_contains(names, name)) {
                string_list_push(names, name);
            }
            free(name);
        }
        open = strchr(close + 1, '`');
    }
}

static char *joined_with(const string_list *names, char separator) {
    size_t total = 1;
    size_t index;
    char *joined;
    for (index = 0; index < names->count; index++) {
        total += strlen(names->items[index]) + 1;
    }
    joined = memory_allocate(total);
    joined[0] = '\0';
    for (index = 0; index < names->count; index++) {
        if (index > 0) {
            size_t length = strlen(joined);
            joined[length] = separator;
            joined[length + 1] = '\0';
        }
        strcat(joined, names->items[index]);
    }
    return joined;
}

typedef struct {
    const char *identifier;
    size_t identifier_length;
    const char *title;
    const char *state;
    size_t line;
    const char *text_with_names;
} task_row;

static void insert_task(tarn_store *store, const tarn_written_source *source, const task_row *task) {
    sqlite3_stmt *statement = NULL;
    string_list names;
    char *joined;
    string_list_init(&names);
    collect_backticked(task->text_with_names, &names);
    joined = joined_with(&names, ' ');
    if (sqlite3_prepare_v2(tarn_store_database(store),
                           "INSERT INTO task(repo, blob, file, line, identifier, title, state, names) "
                           "VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
                           -1, &statement, NULL) == SQLITE_OK) {
        sqlite3_bind_text(statement, 1, source->repo, -1, SQLITE_STATIC);
        sqlite3_bind_text(statement, 2, source->blob, -1, SQLITE_STATIC);
        sqlite3_bind_text(statement, 3, source->path, -1, SQLITE_STATIC);
        sqlite3_bind_int64(statement, 4, (long long)task->line);
        sqlite3_bind_text(statement, 5, task->identifier, (int)task->identifier_length, SQLITE_STATIC);
        sqlite3_bind_text(statement, 6, task->title, -1, SQLITE_STATIC);
        sqlite3_bind_text(statement, 7, task->state, -1, SQLITE_STATIC);
        sqlite3_bind_text(statement, 8, joined, -1, SQLITE_STATIC);
        sqlite3_step(statement);
    }
    sqlite3_finalize(statement);
    free(joined);
    string_list_free(&names);
}

/** The value of the entry's `- state: <state>` line as a new string, or "unknown". */
static char *state_line(const char *body) {
    const char *found = strstr(body, "- state: ");
    size_t length;
    if (found == NULL || (found != body && found[-1] != '\n')) {
        return memory_copy_string("unknown");
    }
    found += strlen("- state: ");
    length = strcspn(found, " \n");
    return memory_copy_bytes(found, length);
}

static void index_heading_tasks(tarn_store *store, const tarn_written_source *source,
                                const markdown_document *document) {
    size_t index;
    for (index = 0; index < document->section_count; index++) {
        const markdown_section *section = &document->sections[index];
        size_t length = section->level == 3 ? task_id_length(section->title) : 0;
        task_row task;
        char *state;
        if (length == 0) {
            continue;
        }
        state = state_line(section->body);
        task.identifier = section->title;
        task.identifier_length = length;
        task.title = section->title[length] == ' ' ? section->title + length + 1 : "";
        task.state = state;
        task.line = section->line;
        task.text_with_names = section->body;
        insert_task(store, source, &task);
        free(state);
    }
}

static char *trimmed_cell(const char *start, size_t length) {
    while (length > 0 && (*start == ' ' || *start == '*')) {
        start++;
        length--;
    }
    while (length > 0 && (start[length - 1] == ' ' || start[length - 1] == '*')) {
        length--;
    }
    return memory_copy_bytes(start, length);
}

static void index_table_task(tarn_store *store, const tarn_written_source *source, const text_line *line,
                             const char *state) {
    const char *first = line->text + 1;
    const char *second;
    const char *third;
    size_t length;
    task_row task;
    char *title;
    while (*first == ' ') {
        first++;
    }
    length = task_id_length(first);
    second = strchr(first, '|');
    if (length == 0 || second == NULL) {
        return;
    }
    third = strchr(second + 1, '|');
    title = trimmed_cell(second + 1, third != NULL ? (size_t)(third - second - 1) : strlen(second + 1));
    task.identifier = first;
    task.identifier_length = length;
    task.title = title;
    task.state = state;
    task.line = line->number;
    task.text_with_names = line->text;
    insert_task(store, source, &task);
    free(title);
}

static void index_table_tasks(tarn_store *store, const tarn_written_source *source,
                              const markdown_document *document) {
    char *state = memory_copy_string("unknown");
    size_t index;
    for (index = 0; index < document->text.count; index++) {
        const text_line *line = &document->text.lines[index];
        if (document->fenced[index]) {
            continue;
        }
        if (markdown_heading_level(line->text) == 2) {
            char *character;
            free(state);
            state = memory_copy_string(line->text + 3);
            for (character = state; *character != '\0'; character++) {
                *character = (char)tolower((unsigned char)*character);
            }
        } else if (line->text[0] == '|') {
            index_table_task(store, source, line, state);
        }
    }
    free(state);
}

void tarn_records_index_tasks(tarn_store *store, const tarn_written_source *source, const markdown_document *document) {
    index_heading_tasks(store, source, document);
    index_table_tasks(store, source, document);
}

static void insert_decision(tarn_store *store, const tarn_written_source *source, size_t line, const char *identifier,
                            const char *title) {
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(tarn_store_database(store),
                           "INSERT INTO decision(repo, blob, file, line, identifier, title) VALUES (?, ?, ?, ?, ?, ?)",
                           -1, &statement, NULL) != SQLITE_OK) {
        return;
    }
    sqlite3_bind_text(statement, 1, source->repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 2, source->blob, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 3, source->path, -1, SQLITE_STATIC);
    sqlite3_bind_int64(statement, 4, (long long)line);
    sqlite3_bind_text(statement, 5, identifier, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 6, title, -1, SQLITE_STATIC);
    sqlite3_step(statement);
    sqlite3_finalize(statement);
}

static void index_decision_line(tarn_store *store, const tarn_written_source *source, const text_line *line) {
    const char *revision = strstr(line->text, "(rev ");
    const char *header_end = revision != NULL ? strstr(revision, ")**") : NULL;
    const char *title_start = header_end != NULL ? strstr(header_end + 3, "**") : NULL;
    const char *title_end = title_start != NULL ? strstr(title_start + 2, "**") : NULL;
    char *identifier;
    char *title;
    if (header_end == NULL) {
        return;
    }
    identifier = memory_copy_bytes(revision + 1, (size_t)(header_end - revision - 1));
    title = title_end != NULL ? memory_copy_bytes(title_start + 2, (size_t)(title_end - title_start - 2))
                              : memory_copy_string("");
    insert_decision(store, source, line->number, identifier, title);
    free(identifier);
    free(title);
}

void tarn_records_index_decisions(tarn_store *store, const tarn_written_source *source,
                                  const markdown_document *document) {
    size_t index;
    for (index = 0; index < document->text.count; index++) {
        if (!document->fenced[index] && text_starts_with(document->text.lines[index].text, "- **")) {
            index_decision_line(store, source, &document->text.lines[index]);
        }
    }
}

static const char *without_entry_number(const char *title) {
    const char *after = title;
    while (isdigit((unsigned char)*after)) {
        after++;
    }
    return after != title && after[0] == '.' && after[1] == ' ' ? after + 2 : title;
}

static void insert_faq(tarn_store *store, const tarn_written_source *source, const markdown_section *section,
                       const char *targets) {
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(tarn_store_database(store),
                           "INSERT INTO faq(repo, blob, file, line, question, targets) VALUES (?, ?, ?, ?, ?, ?)", -1,
                           &statement, NULL) != SQLITE_OK) {
        return;
    }
    sqlite3_bind_text(statement, 1, source->repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 2, source->blob, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 3, source->path, -1, SQLITE_STATIC);
    sqlite3_bind_int64(statement, 4, (long long)section->line);
    sqlite3_bind_text(statement, 5, without_entry_number(section->title), -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 6, targets, -1, SQLITE_STATIC);
    sqlite3_step(statement);
    sqlite3_finalize(statement);
}

/** The words a paragraph opens with once emphasis marks and a list dash are set aside, in lower case. */
static int paragraph_opens_with(const char *line, const char *word) {
    size_t index;
    while (*line == ' ' || *line == '*' || *line == '_' || *line == '-' || *line == '>') {
        line++;
    }
    for (index = 0; word[index] != '\0'; index++) {
        if (tolower((unsigned char)line[index]) != word[index]) {
            return 0;
        }
    }
    return !isalnum((unsigned char)line[index]);
}

/**
 * Marks the lines of an entry's `Today` half, from a paragraph opening with `Today` up to one opening with `Intended`
 * or the entry's end: its links are the measurement's provenance, not the answer.
 */
static void mark_today_lines(const markdown_document *document, size_t first_line, size_t end_line,
                             unsigned char *today) {
    size_t index;
    int inside = 0;
    int paragraph_start = 1;
    for (index = 0; index < document->text.count; index++) {
        const text_line *line = &document->text.lines[index];
        today[index] = 0;
        if (line->number <= first_line || line->number >= end_line) {
            continue;
        }
        if (text_is_blank(line->text)) {
            paragraph_start = 1;
            continue;
        }
        if (paragraph_start && paragraph_opens_with(line->text, "today")) {
            inside = 1;
        } else if (paragraph_start && paragraph_opens_with(line->text, "intended")) {
            inside = 0;
        }
        paragraph_start = 0;
        today[index] = (unsigned char)inside;
    }
}

static int on_today_line(const markdown_document *document, const unsigned char *today, size_t line) {
    size_t index;
    for (index = 0; index < document->text.count; index++) {
        if (document->text.lines[index].number == line) {
            return today[index];
        }
    }
    return 0;
}

void tarn_records_index_faq(tarn_store *store, const tarn_written_source *source, const markdown_document *document) {
    unsigned char *today = memory_allocate(document->text.count + 1);
    size_t index;
    for (index = 0; index < document->section_count; index++) {
        const markdown_section *section = &document->sections[index];
        size_t end = index + 1 < document->section_count ? document->sections[index + 1].line : (size_t)-1;
        string_list targets;
        size_t link;
        char *joined;
        if (section->level < 2) {
            continue;
        }
        mark_today_lines(document, section->line, end, today);
        string_list_init(&targets);
        for (link = 0; link < document->link_count; link++) {
            const markdown_link_entry *entry = &document->links[link];
            if (entry->line <= section->line || entry->line >= end) {
                continue;
            }
            if (on_today_line(document, today, entry->line)) {
                tarn_written_insert_link(store, source, entry->line, entry->target, "links-to");
            } else if (!string_list_contains(&targets, entry->target)) {
                string_list_push(&targets, entry->target);
                tarn_written_insert_link(store, source, entry->line, entry->target, "answers");
            }
        }
        joined = joined_with(&targets, '\n');
        insert_faq(store, source, section, joined);
        free(joined);
        string_list_free(&targets);
    }
    free(today);
}
