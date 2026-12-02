#include "rank.h"

#include "memory.h"
#include "written.h"
#include "sqlite3.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CANDIDATE_SECTIONS 4000
#define EXCERPT_LENGTH 160
#define TITLE_WEIGHT "2.0"
#define BODY_WEIGHT "1.0"
#define ORG_BOOST 1.2
#define SOURCE_MIRROR_WEIGHT 0.5
#define FAQ_SHARE 0.6
#define FAQ_MINIMUM_TERMS 2

typedef struct {
    const char *kind;
    double weight;
} kind_weight;

/**
 * A record loses ties and nothing more (rev 298 (3)): its score is divided by 1.25, so it ranks below a current section
 * whose score is within a quarter of its own and above one it beats by more, a section that shares only incidental
 * words with the question. A superseded record loses the same margin to a record, and is moved below the replacement
 * it names besides; an archived file loses to all. A file outside tarn's kinds is weighed as before.
 * @implNote The earlier flat 0.3 for a record sank a spec that matched three times better than the current section
 * above it, which is how three holdout answers that lived only in a spec were lost (proof run 2).
 */
#define TIE_MARGIN 1.25

static const kind_weight kind_weights[] = {
    {"current", 1.0},
    {"other", 0.5},
    {"record", 1.0 / TIE_MARGIN},
    {"superseded", 1.0 / (TIE_MARGIN * TIE_MARGIN)},
    {"archived", 0.1},
};

static const char *const common_words[] = {
    "about", "and",   "any",   "are",  "can",   "does",  "doing", "each",  "for",   "from",  "has",   "have",
    "how",   "into",  "its",   "it's", "never", "not",   "one",   "the",   "then",  "there", "this",  "that",
    "today", "two",   "use",   "using", "was",  "way",   "what",  "when",  "where", "which", "who",   "whose",
    "why",   "will",  "with",  "you",  "your",  "our",   "out",   "all",   "but",   "did",   "get",   "had",
    "him",   "his",   "her",   "she",  "they",  "them",  "their", "these", "those", "were",  "would", "should",
    "could", "may",   "might", "must", "than",  "too",   "very",  "via",   "being", "been",  "while", "other",
};

static int is_common(const char *word) {
    size_t index;
    for (index = 0; index < sizeof common_words / sizeof common_words[0]; index++) {
        if (strcmp(common_words[index], word) == 0) {
            return 1;
        }
    }
    return 0;
}

#define LONGEST_TERM 63

static int keep_term(void *context, int flags, const char *token, int length, int start, int end) {
    string_list *terms = context;
    char word[LONGEST_TERM + 1];
    (void)flags;
    (void)start;
    (void)end;
    if (length > 2 && length <= LONGEST_TERM) {
        memcpy(word, token, (size_t)length);
        word[length] = '\0';
        if (!is_common(word) && !string_list_contains(terms, word)) {
            string_list_push(terms, word);
        }
    }
    return SQLITE_OK;
}

static fts5_api *fts5_of(sqlite3 *database) {
    fts5_api *api = NULL;
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(database, "SELECT fts5(?1)", -1, &statement, NULL) == SQLITE_OK) {
        sqlite3_bind_pointer(statement, 1, (void *)&api, "fts5_api_ptr", NULL);
        sqlite3_step(statement);
    }
    sqlite3_finalize(statement);
    return api;
}

/**
 * @implNote The words are cut by the index's own `unicode61` tokenizer, never by a byte test: a word holding a character
 * it reads as a separator, such as U+2019 in `host’s` or an en dash, would reach the index as a phrase, which a
 * `detail = 'column'` table refuses, and the whole search would answer nothing.
 */
void tarn_rank_terms(const char *question, string_list *terms) {
    sqlite3 *database = NULL;
    fts5_api *api;
    void *user_data = NULL;
    fts5_tokenizer tokenizer;
    Fts5Tokenizer *made = NULL;
    string_list_init(terms);
    if (sqlite3_open_v2(":memory:", &database, SQLITE_OPEN_READWRITE, NULL) == SQLITE_OK &&
        (api = fts5_of(database)) != NULL &&
        api->xFindTokenizer(api, "unicode61", &user_data, &tokenizer) == SQLITE_OK &&
        tokenizer.xCreate(user_data, NULL, 0, &made) == SQLITE_OK) {
        tokenizer.xTokenize(made, terms, FTS5_TOKENIZE_QUERY, question, (int)strlen(question), keep_term);
        tokenizer.xDelete(made);
    }
    sqlite3_close(database);
}

/** The terms as an FTS5 query matching any of them, each quoted so no word reads as an operator. */
static char *match_expression(const string_list *terms) {
    size_t total = 1;
    size_t index;
    char *expression;
    for (index = 0; index < terms->count; index++) {
        total += strlen(terms->items[index]) + 6;
    }
    expression = memory_allocate(total);
    expression[0] = '\0';
    for (index = 0; index < terms->count; index++) {
        if (index > 0) {
            strcat(expression, " OR ");
        }
        strcat(expression, "\"");
        strcat(expression, terms->items[index]);
        strcat(expression, "\"");
    }
    return expression;
}

static double weight_of(const char *kind) {
    size_t index;
    for (index = 0; index < sizeof kind_weights / sizeof kind_weights[0]; index++) {
        if (strcmp(kind_weights[index].kind, kind) == 0) {
            return kind_weights[index].weight;
        }
    }
    return kind_weights[1].weight;
}

int tarn_rank_is_record(const char *kind) {
    return strcmp(kind, "record") == 0 || strcmp(kind, "superseded") == 0 || strcmp(kind, "archived") == 0;
}

/** The source mirror describes code folder by folder; it answers where a thing is, rarely how or why. */
static double mirror_weight(const char *file) {
    return strncmp(file, "docs/source/", strlen("docs/source/")) == 0 ? SOURCE_MIRROR_WEIGHT : 1.0;
}

static double boost_of(const rank_options *options, const char *org) {
    size_t index;
    for (index = 0; org != NULL && options->entity_orgs != NULL && index < options->entity_orgs->count; index++) {
        const char *named = options->entity_orgs->items[index];
        size_t length = strlen(named);
        if (strncmp(org, named, length) == 0 && (org[length] == '\0' || org[length] == '/')) {
            return ORG_BOOST;
        }
    }
    return 1.0;
}

/** The body's start on one line, cut before a character rather than inside one. */
static char *excerpt_of(const char *body) {
    size_t length = strlen(body);
    size_t index;
    int cut = length > EXCERPT_LENGTH;
    char *excerpt;
    if (cut) {
        length = EXCERPT_LENGTH;
        while (length > 0 && ((unsigned char)body[length] & 0xC0) == 0x80) {
            length--;
        }
    }
    excerpt = memory_allocate(length + 4);
    for (index = 0; index < length; index++) {
        excerpt[index] = body[index] == '\n' ? ' ' : body[index];
    }
    strcpy(excerpt + length, cut ? "..." : "");
    return excerpt;
}

void tarn_ranked_section_free(ranked_section *section) {
    free(section->repo);
    free(section->file);
    free(section->title);
    free(section->kind);
    free(section->excerpt);
}

/** Appends the section a row holds: repo, file, line, title, kind and body, in that order. */
static void take_section(ranked_sections *sections, sqlite3_stmt *row, double score) {
    ranked_section *section;
    sections->items = memory_resize(sections->items, (sections->count + 1) * sizeof *sections->items);
    section = &sections->items[sections->count++];
    section->repo = memory_copy_string((const char *)sqlite3_column_text(row, 0));
    section->file = memory_copy_string((const char *)sqlite3_column_text(row, 1));
    section->line = sqlite3_column_int64(row, 2);
    section->title = memory_copy_string((const char *)sqlite3_column_text(row, 3));
    section->kind = memory_copy_string((const char *)sqlite3_column_text(row, 4));
    section->excerpt = excerpt_of((const char *)sqlite3_column_text(row, 5));
    section->score = score;
}

static int compare_sections(const void *left, const void *right) {
    const ranked_section *first = left;
    const ranked_section *second = right;
    int order;
    if (first->score != second->score) {
        return first->score < second->score ? 1 : -1;
    }
    order = strcmp(first->repo, second->repo);
    if (order == 0) {
        order = strcmp(first->file, second->file);
    }
    return order != 0 ? order : (first->line > second->line) - (first->line < second->line);
}

static int same_doc(const ranked_section *first, const ranked_section *second) {
    return strcmp(first->repo, second->repo) == 0 && strcmp(first->file, second->file) == 0;
}

static size_t kept_of_doc(const ranked_sections *sections, size_t kept, const ranked_section *section) {
    size_t index;
    size_t count = 0;
    for (index = 0; index < kept; index++) {
        count += (size_t)same_doc(&sections->items[index], section);
    }
    return count;
}

/** Sorts by score and keeps the best limit sections, at most RANK_SECTIONS_PER_DOC of any one doc. */
static void keep_best(ranked_sections *sections, size_t limit) {
    size_t index;
    size_t kept = 0;
    if (sections->count > 1) {
        qsort(sections->items, sections->count, sizeof *sections->items, compare_sections);
    }
    for (index = 0; index < sections->count; index++) {
        if (kept < limit && kept_of_doc(sections, kept, &sections->items[index]) < RANK_SECTIONS_PER_DOC) {
            sections->items[kept++] = sections->items[index];
        } else {
            tarn_ranked_section_free(&sections->items[index]);
        }
    }
    sections->count = kept;
}

/** Whether the marker line of old's doc names candidate's doc as its replacement. */
static int is_replaced_by(read_context *context, const ranked_section *old, const ranked_section *candidate) {
    sqlite3_stmt *query;
    int found;
    if (strcmp(old->repo, candidate->repo) != 0 || same_doc(old, candidate)) {
        return 0;
    }
    query = read_prepare(context, "SELECT 1 FROM link l JOIN scope_file r ON r.repo = l.repo AND r.file = l.file AND "
                                  "r.blob = l.blob WHERE l.relation = 'superseded-by' AND l.repo = ?1 AND l.file = ?2 "
                                  "AND l.target = ?3");
    sqlite3_bind_text(query, 1, old->repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, old->file, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, candidate->file, -1, SQLITE_STATIC);
    found = query != NULL && sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    return found;
}

/** Moves each superseded section that ranks above its replacement to just below the replacement's first section. */
static void below_replacements(read_context *context, ranked_sections *sections) {
    size_t index = 0;
    while (index < sections->count) {
        size_t later;
        int moved = 0;
        if (strcmp(sections->items[index].kind, TARN_KIND_SUPERSEDED) == 0) {
            for (later = index + 1; later < sections->count && !moved; later++) {
                if (is_replaced_by(context, &sections->items[index], &sections->items[later])) {
                    ranked_section old = sections->items[index];
                    memmove(&sections->items[index], &sections->items[index + 1],
                            (later - index) * sizeof *sections->items);
                    sections->items[later] = old;
                    moved = 1;
                }
            }
        }
        if (!moved) {
            index++;
        }
    }
}

int tarn_rank_sections(read_context *context, const string_list *terms, const rank_options *options,
                       ranked_sections *sections) {
    char *expression;
    sqlite3_stmt *query;
    sections->items = NULL;
    sections->count = 0;
    if (terms->count == 0) {
        return 0;
    }
    expression = match_expression(terms);
    query = read_prepare(context,
                         "SELECT section.repo, section.file, section.line, section.title, "
                         READ_EFFECTIVE_KIND("section", "r") ", section.body, bm25(section_search, " TITLE_WEIGHT ", "
                         BODY_WEIGHT "), repo.org FROM section_search JOIN section ON section.id = "
                         "section_search.rowid JOIN scope_file r ON r.repo = section.repo AND r.file = section.file "
                         "AND r.blob = section.blob JOIN repo ON repo.key = section.repo WHERE section_search MATCH ?1 "
                         "ORDER BY bm25(section_search, " TITLE_WEIGHT ", " BODY_WEIGHT ") LIMIT ?2");
    if (query == NULL) {
        free(expression);
        return -1;
    }
    sqlite3_bind_text(query, 1, expression, -1, SQLITE_STATIC);
    sqlite3_bind_int(query, 2, CANDIDATE_SECTIONS);
    while (sqlite3_step(query) == SQLITE_ROW) {
        const char *kind = (const char *)sqlite3_column_text(query, 4);
        take_section(sections, query,
                     -sqlite3_column_double(query, 6) * weight_of(kind) *
                         mirror_weight((const char *)sqlite3_column_text(query, 1)) *
                         boost_of(options, (const char *)sqlite3_column_text(query, 7)));
    }
    sqlite3_finalize(query);
    free(expression);
    keep_best(sections, options->limit);
    below_replacements(context, sections);
    return 0;
}

/** How many sections of the whole index hold a term, through the index so stems and case count as the search does. */
static long long sections_holding(read_context *context, const char *term) {
    sqlite3_stmt *query = read_prepare(context, "SELECT count(*) FROM section_search WHERE section_search MATCH ?1");
    char *quoted = sqlite3_mprintf("\"%w\"", term);
    long long count = 0;
    sqlite3_bind_text(query, 1, quoted, -1, SQLITE_TRANSIENT);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        count = sqlite3_column_int64(query, 0);
    }
    sqlite3_finalize(query);
    sqlite3_free(quoted);
    return count;
}

/** Each term's rarity over the whole index, `log(1 + sections / sections holding it)`, into weights. */
static void term_rarities(read_context *context, const string_list *terms, double *weights) {
    sqlite3_stmt *query = read_prepare(context, "SELECT count(*) FROM section");
    double total = 1.0;
    size_t index;
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        total = (double)sqlite3_column_int64(query, 0);
    }
    sqlite3_finalize(query);
    for (index = 0; index < terms->count; index++) {
        long long holding = sections_holding(context, terms->items[index]);
        weights[index] = log(1.0 + total / (double)(holding > 0 ? holding : 1));
    }
}

/** Whether a section holds a term, in the column given (`title`) or anywhere (NULL). */
static int section_holds(sqlite3_stmt *query, long long section, const char *column, const char *term) {
    char *expression = column != NULL ? sqlite3_mprintf("%s : \"%w\"", column, term) : sqlite3_mprintf("\"%w\"", term);
    int holds;
    sqlite3_reset(query);
    sqlite3_bind_int64(query, 1, section);
    sqlite3_bind_text(query, 2, expression, -1, SQLITE_TRANSIENT);
    holds = sqlite3_step(query) == SQLITE_ROW;
    sqlite3_free(expression);
    return holds;
}

/** What a section of a linked doc offers the question: its weight, and which question words its heading holds. */
typedef struct {
    double weight;
    unsigned long heading_terms;
} section_offer;

#define MOST_TERMS_TRACKED 32

/**
 * A word the section holds counts by its rarity over the whole index, and once more when its heading holds it, since
 * a heading says what the section is about where the body may only mention a word.
 */
static section_offer offer_of(read_context *context, const string_list *terms, const double *weights,
                              long long section) {
    sqlite3_stmt *query = read_prepare(context, "SELECT 1 FROM section_search WHERE rowid = ?1 AND section_search MATCH ?2");
    section_offer offer = {0.0, 0};
    size_t index;
    for (index = 0; query != NULL && index < terms->count; index++) {
        if (!section_holds(query, section, NULL, terms->items[index])) {
            continue;
        }
        offer.weight += weights[index];
        if (section_holds(query, section, "title", terms->items[index])) {
            offer.weight += weights[index];
            if (index < MOST_TERMS_TRACKED) {
                offer.heading_terms |= 1UL << index;
            }
        }
    }
    sqlite3_finalize(query);
    return offer;
}

/**
 * The sections of one linked doc that answer the question: the one with the greatest offer, and after it the best of
 * those whose heading holds a question word the first's heading does not, which answers another part of the
 * question. Returns how many were written to best, 0 when the doc is not in scope.
 * @implNote By score alone a doc's opening, short and titled with the doc's own subject, outranked the section that
 * answers (proof run 2); by a plain count of words held a neighbour holding more common words did (proof run 3); by
 * rarity alone a neighbour without the question's word in its heading did (`communication.md` "What is not built"
 * over "Process to process"), and one section could not answer a question asking two things (`plan.md`, the activation
 * plan and its cycles).
 */
size_t tarn_rank_best_in_doc(read_context *context, const string_list *terms, const char *repo, const char *file,
                             ranked_section best[RANK_SECTIONS_PER_LINKED_DOC]) {
    char *expression = match_expression(terms);
    sqlite3_stmt *query = read_prepare(
        context, "WITH matched(id, score) AS (SELECT rowid, bm25(section_search, " TITLE_WEIGHT ", " BODY_WEIGHT ") FROM "
                 "section_search WHERE ?3 <> '' AND section_search MATCH ?3) SELECT s.repo, s.file, s.line, s.title, "
                 READ_EFFECTIVE_KIND("s", "r") ", s.body, s.id FROM section s" READ_SCOPED_SECTION "LEFT JOIN matched m "
                 "ON m.id = s.id WHERE s.repo = ?1 AND (s.file = ?2 OR s.file = ?2 || '/README.md') ORDER BY s.file = ?2 "
                 "DESC, m.score IS NULL, m.score, s.line");
    ranked_sections candidates = {NULL, 0};
    section_offer *offers = NULL;
    double *weights = memory_allocate((terms->count + 1) * sizeof *weights);
    size_t chosen = 0;
    size_t second = (size_t)-1;
    size_t count = 0;
    size_t index;
    term_rarities(context, terms, weights);
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, file, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, expression, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        if (candidates.count > 0 && strcmp((const char *)sqlite3_column_text(query, 1), candidates.items[0].file) != 0) {
            break;
        }
        offers = memory_resize(offers, (candidates.count + 1) * sizeof *offers);
        offers[candidates.count] = offer_of(context, terms, weights, sqlite3_column_int64(query, 6));
        take_section(&candidates, query, 0.0);
        if (offers[candidates.count - 1].weight > offers[chosen].weight) {
            chosen = candidates.count - 1;
        }
    }
    sqlite3_finalize(query);
    free(expression);
    free(weights);
    for (index = 0; index < candidates.count; index++) {
        int adds_a_part = (offers[index].heading_terms & ~offers[chosen].heading_terms) != 0;
        if (index != chosen && adds_a_part &&
            (second == (size_t)-1 || offers[index].weight > offers[second].weight)) {
            second = index;
        }
    }
    if (candidates.count > 0) {
        best[count++] = candidates.items[chosen];
    }
    if (second != (size_t)-1) {
        best[count++] = candidates.items[second];
    }
    for (index = 0; index < candidates.count; index++) {
        if (index != chosen && index != second) {
            tarn_ranked_section_free(&candidates.items[index]);
        }
    }
    free(candidates.items);
    free(offers);
    return count;
}

void tarn_ranked_sections_free(ranked_sections *sections) {
    size_t index;
    for (index = 0; index < sections->count; index++) {
        tarn_ranked_section_free(&sections->items[index]);
    }
    free(sections->items);
    sections->items = NULL;
    sections->count = 0;
}

/** A word's length without a plural `s`, so `clocks` and `clock` share a stem and `use` and `user` do not. */
static size_t stem_length(const char *word) {
    size_t length = strlen(word);
    return length > 3 && word[length - 1] == 's' && word[length - 2] != 's' ? length - 1 : length;
}

static int same_stem(const char *left, const char *right) {
    size_t length = stem_length(left);
    return length == stem_length(right) && strncmp(left, right, length) == 0;
}

int tarn_rank_faq_matches(const string_list *asked, const char *question) {
    string_list terms;
    size_t index;
    size_t held = 0;
    tarn_rank_terms(question, &terms);
    for (index = 0; index < terms.count; index++) {
        size_t word;
        for (word = 0; word < asked->count; word++) {
            if (same_stem(terms.items[index], asked->items[word])) {
                held++;
                break;
            }
        }
    }
    index = terms.count;
    string_list_free(&terms);
    return held >= FAQ_MINIMUM_TERMS && (double)held >= FAQ_SHARE * (double)index;
}
