#include "rule_duplicated.h"

#include "markdown.h"
#include "memory.h"
#include "path.h"
#include "text.h"
#include "walk.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/** One section: where it starts and the sorted, distinct hashes of its runs of words. */
typedef struct {
    const char *doc;
    size_t line;
    uint64_t *runs;
    size_t run_count;
} section_runs;

typedef struct {
    section_runs *items;
    size_t count;
} sections;

/** The words of a section so far, each lowered to ASCII lower case. */
typedef struct {
    char **items;
    size_t count;
} word_list;

static int is_word_byte(unsigned char byte) {
    return (byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || byte >= 0x80;
}

static void add_words(word_list *words, const char *text) {
    const unsigned char *scan = (const unsigned char *)text;
    while (*scan != '\0') {
        size_t length = 0;
        char *word;
        size_t index;
        while (*scan != '\0' && !is_word_byte(*scan)) {
            scan++;
        }
        while (is_word_byte(scan[length])) {
            length++;
        }
        if (length == 0) {
            break;
        }
        word = memory_copy_bytes((const char *)scan, length);
        for (index = 0; index < length; index++) {
            if (word[index] >= 'A' && word[index] <= 'Z') {
                word[index] = (char)(word[index] - 'A' + 'a');
            }
        }
        words->items = memory_resize(words->items, (words->count + 1) * sizeof *words->items);
        words->items[words->count++] = word;
        scan += length;
    }
}

static void free_words(word_list *words) {
    size_t index;
    for (index = 0; index < words->count; index++) {
        free(words->items[index]);
    }
    free(words->items);
    words->items = NULL;
    words->count = 0;
}

static uint64_t hash_run(char *const *words) {
    uint64_t hash = 1469598103934665603ULL;
    size_t word;
    for (word = 0; word < DUPLICATED_RUN_WORDS; word++) {
        const unsigned char *byte;
        for (byte = (const unsigned char *)words[word]; *byte != '\0'; byte++) {
            hash = (hash ^ *byte) * 1099511628211ULL;
        }
        hash = (hash ^ ' ') * 1099511628211ULL;
    }
    return hash;
}

static int compare_hashes(const void *left, const void *right) {
    uint64_t first = *(const uint64_t *)left;
    uint64_t second = *(const uint64_t *)right;
    return first < second ? -1 : first > second ? 1 : 0;
}

/** Ends the section the words belong to: keeps it when it has enough distinct runs, and empties the words. */
static void end_section(sections *found, const char *doc, size_t line, word_list *words) {
    section_runs section;
    size_t total;
    size_t index;
    size_t distinct = 0;
    if (words->count < DUPLICATED_RUN_WORDS) {
        free_words(words);
        return;
    }
    total = words->count - DUPLICATED_RUN_WORDS + 1;
    section.runs = memory_allocate(total * sizeof *section.runs);
    for (index = 0; index < total; index++) {
        section.runs[index] = hash_run(&words->items[index]);
    }
    qsort(section.runs, total, sizeof *section.runs, compare_hashes);
    for (index = 0; index < total; index++) {
        if (distinct == 0 || section.runs[index] != section.runs[distinct - 1]) {
            section.runs[distinct++] = section.runs[index];
        }
    }
    free_words(words);
    if (distinct < DUPLICATED_FEWEST_RUNS) {
        free(section.runs);
        return;
    }
    section.doc = doc;
    section.line = line;
    section.run_count = distinct;
    found->items = memory_resize(found->items, (found->count + 1) * sizeof *found->items);
    found->items[found->count++] = section;
}

static void read_doc(const check_context *context, const char *doc, sections *found) {
    char *on_disk = path_on_disk(context->repo_root, doc);
    text_document document;
    unsigned char *fenced;
    word_list words = {NULL, 0};
    size_t section_line = 1;
    int in_generated = 0;
    size_t index;
    int loaded = text_document_load(on_disk, &document) == 0;
    free(on_disk);
    if (!loaded) {
        return;
    }
    fenced = text_fenced_lines(&document);
    for (index = 0; index < document.count; index++) {
        const text_line *line = &document.lines[index];
        if (fenced[index]) {
            continue;
        }
        if (text_is_generated_marker(line->text)) {
            in_generated = !text_is_generated_end(line->text);
        } else if (markdown_heading_level(line->text) > 0) {
            end_section(found, doc, section_line, &words);
            section_line = line->number;
        } else if (!in_generated) {
            add_words(&words, line->text);
        }
    }
    end_section(found, doc, section_line, &words);
    free(fenced);
    text_document_free(&document);
}

static size_t shared_runs(const section_runs *left, const section_runs *right) {
    size_t first = 0;
    size_t second = 0;
    size_t shared = 0;
    while (first < left->run_count && second < right->run_count) {
        if (left->runs[first] == right->runs[second]) {
            shared++;
            first++;
            second++;
        } else if (left->runs[first] < right->runs[second]) {
            first++;
        } else {
            second++;
        }
    }
    return shared;
}

static size_t overlap_percent(const section_runs *left, const section_runs *right) {
    size_t shorter = left->run_count < right->run_count ? left->run_count : right->run_count;
    return shared_runs(left, right) * 100 / shorter;
}

static void warn_repeats(const check_context *context, const sections *found, size_t later) {
    size_t best = 0;
    size_t best_percent = 0;
    size_t earlier;
    for (earlier = 0; earlier < later; earlier++) {
        size_t percent = overlap_percent(&found->items[earlier], &found->items[later]);
        if (percent > best_percent) {
            best_percent = percent;
            best = earlier;
        }
    }
    if (best_percent >= DUPLICATED_PERCENT) {
        report_add(context->out, SEVERITY_WARNED, found->items[later].doc, found->items[later].line,
                   "section-duplicated", "repeats %zu%% of the section at %s:%zu", best_percent,
                   found->items[best].doc, found->items[best].line);
    }
}

void rule_duplicated_check(const check_context *context) {
    string_list docs;
    sections found = {NULL, 0};
    size_t index;
    walk_descent_docs(context, &docs);
    for (index = 0; index < docs.count; index++) {
        read_doc(context, docs.items[index], &found);
    }
    for (index = 1; index < found.count; index++) {
        warn_repeats(context, &found, index);
    }
    for (index = 0; index < found.count; index++) {
        free(found.items[index].runs);
    }
    free(found.items);
    string_list_free(&docs);
}
