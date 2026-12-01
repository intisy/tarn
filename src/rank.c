#include "rank.h"

#include "memory.h"
#include "sqlite3.h"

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

static const kind_weight kind_weights[] = {
    {"current", 1.0},
    {"other", 0.5},
    {"record", 0.3},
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

static ranked_doc *find_doc(ranked_docs *docs, const char *repo, const char *file) {
    size_t index;
    for (index = 0; index < docs->count; index++) {
        if (strcmp(docs->items[index].repo, repo) == 0 && strcmp(docs->items[index].file, file) == 0) {
            return &docs->items[index];
        }
    }
    return NULL;
}

static void take_section(ranked_docs *docs, sqlite3_stmt *row, double score) {
    const char *repo = (const char *)sqlite3_column_text(row, 0);
    const char *file = (const char *)sqlite3_column_text(row, 1);
    ranked_doc *doc = find_doc(docs, repo, file);
    if (doc != NULL && doc->score >= score) {
        return;
    }
    if (doc == NULL) {
        docs->items = memory_resize(docs->items, (docs->count + 1) * sizeof *docs->items);
        doc = &docs->items[docs->count++];
        doc->repo = memory_copy_string(repo);
        doc->file = memory_copy_string(file);
    } else {
        free(doc->title);
        free(doc->kind);
        free(doc->excerpt);
    }
    doc->line = sqlite3_column_int64(row, 2);
    doc->title = memory_copy_string((const char *)sqlite3_column_text(row, 3));
    doc->kind = memory_copy_string((const char *)sqlite3_column_text(row, 4));
    doc->excerpt = excerpt_of((const char *)sqlite3_column_text(row, 5));
    doc->score = score;
}

static int compare_docs(const void *left, const void *right) {
    const ranked_doc *first = left;
    const ranked_doc *second = right;
    int by_file;
    if (first->score != second->score) {
        return first->score < second->score ? 1 : -1;
    }
    by_file = strcmp(first->repo, second->repo);
    return by_file != 0 ? by_file : strcmp(first->file, second->file);
}

static void keep_best(ranked_docs *docs, size_t limit) {
    size_t index;
    if (docs->count > 1) {
        qsort(docs->items, docs->count, sizeof *docs->items, compare_docs);
    }
    for (index = limit; index < docs->count; index++) {
        free(docs->items[index].repo);
        free(docs->items[index].file);
        free(docs->items[index].title);
        free(docs->items[index].kind);
        free(docs->items[index].excerpt);
    }
    if (docs->count > limit) {
        docs->count = limit;
    }
}

int tarn_rank_docs(read_context *context, const string_list *terms, const rank_options *options, ranked_docs *docs) {
    char *expression;
    sqlite3_stmt *query;
    docs->items = NULL;
    docs->count = 0;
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
                         "AND (?3 OR " READ_EFFECTIVE_KIND("section", "r") " NOT IN ('record', 'archived')) ORDER BY "
                         "bm25(section_search, " TITLE_WEIGHT ", " BODY_WEIGHT ") LIMIT ?2");
    if (query == NULL) {
        free(expression);
        return -1;
    }
    sqlite3_bind_text(query, 1, expression, -1, SQLITE_STATIC);
    sqlite3_bind_int(query, 2, CANDIDATE_SECTIONS);
    sqlite3_bind_int(query, 3, options->records);
    while (sqlite3_step(query) == SQLITE_ROW) {
        const char *kind = (const char *)sqlite3_column_text(query, 4);
        take_section(docs, query,
                     -sqlite3_column_double(query, 6) * weight_of(kind) *
                         mirror_weight((const char *)sqlite3_column_text(query, 1)) *
                         boost_of(options, (const char *)sqlite3_column_text(query, 7)));
    }
    sqlite3_finalize(query);
    free(expression);
    keep_best(docs, options->limit);
    return 0;
}

void tarn_ranked_docs_free(ranked_docs *docs) {
    keep_best(docs, 0);
    free(docs->items);
    docs->items = NULL;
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
