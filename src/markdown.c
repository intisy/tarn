#include "markdown.h"

#include "memory.h"
#include "path.h"

#include <stdlib.h>
#include <string.h>

int markdown_heading_level(const char *line) {
    int level = 0;
    while (line[level] == '#') {
        level++;
    }
    return level >= 1 && level <= 6 && (line[level] == ' ' || line[level] == '\0') ? level : 0;
}

static char *heading_title(const char *line, int level) {
    const char *start = line + level;
    size_t length;
    while (*start == ' ') {
        start++;
    }
    length = strlen(start);
    while (length > 0 && (start[length - 1] == ' ' || start[length - 1] == '#')) {
        length--;
    }
    return memory_copy_bytes(start, length);
}

static void append_line(char **body, size_t *length, const char *line) {
    size_t added = strlen(line);
    *body = memory_resize(*body, *length + added + 2);
    if (*length > 0) {
        (*body)[(*length)++] = '\n';
    }
    memcpy(*body + *length, line, added + 1);
    *length += added;
}

static void push_section(markdown_document *document, char *title, char *body, size_t line, int level) {
    markdown_section *section;
    if (level == 0 && text_is_blank(body)) {
        free(title);
        free(body);
        return;
    }
    document->sections =
        memory_resize(document->sections, (document->section_count + 1) * sizeof *document->sections);
    section = &document->sections[document->section_count++];
    section->title = title;
    section->body = body;
    section->line = line;
    section->level = level;
}

static void split_sections(markdown_document *document, const char *path) {
    char *title = memory_copy_string(path);
    char *body = memory_copy_string("");
    size_t body_length = 0;
    size_t line = 1;
    int level = 0;
    size_t index;
    for (index = 0; index < document->text.count; index++) {
        const char *text = document->text.lines[index].text;
        int heading = document->fenced[index] ? 0 : markdown_heading_level(text);
        if (heading > 0) {
            push_section(document, title, body, line, level);
            title = heading_title(text, heading);
            body = memory_copy_string("");
            body_length = 0;
            line = document->text.lines[index].number;
            level = heading;
        } else {
            append_line(&body, &body_length, text);
        }
    }
    push_section(document, title, body, line, level);
}

static int is_url(const char *target, size_t length) {
    size_t index;
    for (index = 0; index + 2 < length; index++) {
        if (target[index] == ':' && target[index + 1] == '/' && target[index + 2] == '/') {
            return 1;
        }
    }
    return length >= 7 && strncmp(target, "mailto:", 7) == 0;
}

/** The link target resolved against the file's folder, or kept as written when it is a URL or climbs out of the repo. */
static char *resolve_target(const char *path, const char *target, size_t length) {
    size_t without_anchor = 0;
    char *raw;
    char *folder;
    char *joined;
    char *normalized;
    while (without_anchor < length && target[without_anchor] != '#') {
        without_anchor++;
    }
    if (without_anchor == 0) {
        return NULL;
    }
    raw = memory_copy_bytes(target, without_anchor);
    if (is_url(raw, without_anchor)) {
        return raw;
    }
    folder = path_parent(path);
    joined = path_join(folder, raw);
    normalized = path_normalize(joined);
    free(folder);
    free(joined);
    if (normalized == NULL) {
        return raw;
    }
    free(raw);
    return normalized;
}

static void collect_links(markdown_document *document, const char *path) {
    size_t index;
    for (index = 0; index < document->text.count; index++) {
        size_t position = 0;
        markdown_link link;
        if (document->fenced[index]) {
            continue;
        }
        while (markdown_next_link(document->text.lines[index].text, &position, &link)) {
            char *target = resolve_target(path, link.target, link.length);
            if (target == NULL) {
                continue;
            }
            document->links = memory_resize(document->links, (document->link_count + 1) * sizeof *document->links);
            document->links[document->link_count].line = document->text.lines[index].number;
            document->links[document->link_count].target = target;
            document->link_count++;
        }
    }
}

void markdown_parse(const char *content, size_t length, const char *path, markdown_document *document) {
    char *copy = memory_copy_bytes(content, length);
    memset(document, 0, sizeof *document);
    text_document_from_bytes(copy, length, &document->text);
    document->fenced = text_fenced_lines(&document->text);
    split_sections(document, path);
    collect_links(document, path);
}

void markdown_document_free(markdown_document *document) {
    size_t index;
    for (index = 0; index < document->section_count; index++) {
        free(document->sections[index].title);
        free(document->sections[index].body);
    }
    for (index = 0; index < document->link_count; index++) {
        free(document->links[index].target);
    }
    free(document->sections);
    free(document->links);
    free(document->fenced);
    text_document_free(&document->text);
}

/** A line that opens something other than prose: a list, a table, a quote, an image, HTML or a marker comment. */
static int opens_non_prose(const char *line) {
    return line[0] == '-' || line[0] == '*' || line[0] == '|' || line[0] == '>' || line[0] == '<' ||
           line[0] == '!' || (line[0] >= '0' && line[0] <= '9' && strchr(line, '.') == line + 1);
}

char *markdown_first_paragraph(const markdown_document *document) {
    char *paragraph = NULL;
    size_t length = 0;
    size_t index;
    for (index = 0; index < document->text.count; index++) {
        const char *line = document->text.lines[index].text;
        int skipped = document->fenced[index] || markdown_heading_level(line) > 0 || text_is_generated_marker(line) ||
                      (text_starts_with(line, "<!--") && text_ends_with(line, "-->"));
        if (paragraph != NULL && (text_is_blank(line) || skipped)) {
            break;
        }
        if (paragraph == NULL && (text_is_blank(line) || skipped)) {
            continue;
        }
        if (paragraph == NULL && opens_non_prose(line)) {
            return NULL;
        }
        if (paragraph == NULL) {
            paragraph = memory_copy_string(line);
            length = strlen(line);
        } else {
            paragraph = memory_resize(paragraph, length + strlen(line) + 2);
            paragraph[length++] = ' ';
            strcpy(paragraph + length, line);
            length += strlen(line);
        }
    }
    return paragraph;
}
