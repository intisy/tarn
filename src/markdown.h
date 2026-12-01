#ifndef TARN_MARKDOWN_H
#define TARN_MARKDOWN_H

#include "text.h"

#include <stddef.h>

/** The text from one heading to the next; the text before the first heading is a section titled by the file's path. */
typedef struct {
    char *title;
    char *body;
    size_t line;
    int level;
} markdown_section;

/** A link's target, resolved against the file's folder unless it is a URL; anchors are dropped. */
typedef struct {
    size_t line;
    char *target;
} markdown_link_entry;

typedef struct {
    text_document text;
    unsigned char *fenced;
    markdown_section *sections;
    size_t section_count;
    markdown_link_entry *links;
    size_t link_count;
} markdown_document;

/** Splits Markdown into sections and links, a leading BOM and CRLF line endings read as plain LF. */
void markdown_parse(const char *content, size_t length, const char *path, markdown_document *document);
void markdown_document_free(markdown_document *document);
/** The `#` count of an ATX heading line, or 0 for any other line. */
int markdown_heading_level(const char *line);
/** The first paragraph of prose, its lines joined by spaces, as a new string; NULL when the document has none. */
char *markdown_first_paragraph(const markdown_document *document);

#endif
