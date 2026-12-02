#ifndef TARN_RANK_H
#define TARN_RANK_H

#include "reading.h"
#include "string_list.h"

#include <stddef.h>

/** At most this many sections of one doc in a ranked answer, each cited at its own heading. */
#define RANK_SECTIONS_PER_DOC 2

/** One section in a ranked answer. */
typedef struct {
    char *repo;
    char *file;
    long long line;
    char *title;
    char *kind;
    char *excerpt;
    double score;
} ranked_section;

typedef struct {
    ranked_section *items;
    size_t count;
} ranked_sections;

typedef struct {
    /** Orgs the question names, by key; the sections of their repos rank higher. */
    const string_list *entity_orgs;
    size_t limit;
} rank_options;

/**
 * The words of a question that carry meaning, cut and folded as the index cuts and folds its text, without the common
 * words; the caller frees the list.
 */
void tarn_rank_terms(const char *question, string_list *terms);
/**
 * Ranks the sections in scope for terms: BM25 over title and body, times the weight of the doc's tarn kind (current,
 * then other, then a record, a superseded record and an archived doc, each a fixed demotion and none left out; an org
 * docs tree's own files count as current, every file of a repo under an `archive` folder as archived), times a lower
 * weight for the source mirror, times the boost for a section in an org the question names. Keeps the best limit
 * sections, at most RANK_SECTIONS_PER_DOC of one doc, and puts a superseded doc below the doc its marker names when
 * both rank. Returns 0, or -1 when the index refused the search.
 * @implNote Boosting the repos a question names was measured against the fifteen proof questions and lost: a question
 * naming Java and TypeScript to compare them pulls each repo's own docs above the doc that compares them.
 */
int tarn_rank_sections(read_context *context, const string_list *terms, const rank_options *options,
                       ranked_sections *sections);
/** How many sections of one linked doc an FAQ entry's link leads to at most. */
#define RANK_SECTIONS_PER_LINKED_DOC 2

/**
 * The sections of one doc in scope (the file, else the README of a folder by that path) that answer terms: the best,
 * and the best of those whose heading holds a word the first's does not, else its first section. Returns how many
 * were written to best, 0 when the doc is not in scope.
 */
size_t tarn_rank_best_in_doc(read_context *context, const string_list *terms, const char *repo, const char *file,
                             ranked_section best[RANK_SECTIONS_PER_LINKED_DOC]);
void tarn_ranked_sections_free(ranked_sections *sections);
void tarn_ranked_section_free(ranked_section *section);
/** Whether a tarn kind is kept as written rather than pruned: a record, a superseded record or an archived doc. */
int tarn_rank_is_record(const char *kind);
/**
 * Whether an FAQ entry's question matches the asked words: at least 2 of its meaningful words, and at least 60% of
 * them, are among the asked words.
 */
int tarn_rank_faq_matches(const string_list *asked_words, const char *question);

#endif
