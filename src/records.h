#ifndef TARN_RECORDS_H
#define TARN_RECORDS_H

#include "markdown.h"
#include "store.h"
#include "written.h"

/**
 * The queue's two line forms: a `### <id> <title>` heading whose `- state: <state>` line follows, and a table row whose
 * first cell is the id, its state the `##` heading above it. A task's names are what its entry puts in backticks and
 * the targets it links.
 */
void tarn_records_index_tasks(tarn_store *store, const tarn_written_source *source, const markdown_document *document);
/** A decision is a line opening `- **<date> (rev <n>)**`, its title the bold text after. */
void tarn_records_index_decisions(tarn_store *store, const tarn_written_source *source,
                                  const markdown_document *document);
/**
 * An FAQ entry is a heading, its question, and the targets of the links below it, one per line since a target may hold
 * a space; it is never a ranked section. A link in its `Today` half is the measurement's provenance, stored as
 * `links-to` and never as a target.
 */
void tarn_records_index_faq(tarn_store *store, const tarn_written_source *source, const markdown_document *document);

#endif
