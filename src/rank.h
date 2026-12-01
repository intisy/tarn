#ifndef TARN_RANK_H
#define TARN_RANK_H

#include "reading.h"
#include "string_list.h"

#include <stddef.h>

/** One doc in a ranked answer, by its best-matching section. */
typedef struct {
    char *repo;
    char *file;
    long long line;
    char *title;
    char *kind;
    char *excerpt;
    double score;
} ranked_doc;

typedef struct {
    ranked_doc *items;
    size_t count;
} ranked_docs;

typedef struct {
    /** Orgs the question names, by key; the sections of their repos rank higher. */
    const string_list *entity_orgs;
    /** Records and archived docs are ranked too, below the current ones, rather than left out. */
    int records;
    size_t limit;
} rank_options;

/**
 * The words of a question that carry meaning, cut and folded as the index cuts and folds its text, without the common
 * words; the caller frees the list.
 */
void tarn_rank_terms(const char *question, string_list *terms);
/**
 * Ranks the docs in scope for terms by their best section: BM25 over title and body, times the weight of the doc's tarn
 * kind (an org docs tree's own files count as current, every file of a repo under an `archive` folder as archived),
 * times a lower weight for the source mirror, times the boost for a section in an org the question names. Returns 0,
 * or -1 when the index refused the search.
 * @implNote Boosting the repos a question names was measured against the fifteen proof questions and lost: a question
 * naming Java and TypeScript to compare them pulls each repo's own docs above the doc that compares them.
 */
int tarn_rank_docs(read_context *context, const string_list *terms, const rank_options *options, ranked_docs *docs);
void tarn_ranked_docs_free(ranked_docs *docs);
/**
 * Whether an FAQ entry's question matches the asked words: at least 2 of its meaningful words, and at least 60% of
 * them, are among the asked words.
 */
int tarn_rank_faq_matches(const string_list *asked_words, const char *question);

#endif
