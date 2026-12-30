#ifndef TARN_REFERENCE_TEXT_H
#define TARN_REFERENCE_TEXT_H

#include "reference.h"
#include "text_builder.h"

/** Where a text is written: the names it may link, and the page, file and item it stands on. */
typedef struct {
    const reference_names *names;
    const reference_file *files;
    const char *page;
    /** The place of the page's file, or REFERENCE_NONE for a page of no one file. */
    size_t file;
    /** The language of a code block that names none. */
    const char *language;
    source_text item;
} reference_place;

/**
 * Writes a comment's text as Markdown that ends without a line end. Its paragraphs, lists, code spans and code blocks
 * are kept; everything else is shown as it is written, so no text can open HTML, a heading or a link of its own, or run
 * on past its end. A bare `https:` address becomes a link, and so does a name of the public surface: anywhere in a code
 * span of its own or before `(`, and in prose when it does not look like an ordinary word.
 *
 * @param indent the column the text stands in, for one inside a list.
 * @param continues_line 1 when something stands before it on the line.
 */
void reference_write_text(text_builder *out, const reference_place *place, const source_text *text, size_t indent,
                          int continues_line);
/** Writes text as one code span, line ends as spaces, whatever backticks it holds. */
void reference_write_code_span(text_builder *out, const char *text, size_t length);
/** Writes lines as one code block at a column, fenced by more backticks than the text holds in a row. */
void reference_write_code_block(text_builder *out, const char *language, const char *text, size_t length, size_t indent);

/** The page of a public file below the folder of the reference: `include/` and the extension fall away. */
char *reference_page_path(const char *path);
/** The relative address that leads from one page to another; empty from a page to itself. */
char *reference_page_address(const char *from, const char *to);

#endif
