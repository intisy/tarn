#include "emit.h"
#include "extract_helpers.h"
#include "extractor.h"
#include "lexer.h"
#include "memory.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

/** An extension the identifier index reads and the syntax its comments and strings follow. */
typedef struct {
    const char *suffix;
    lexer_syntax syntax;
} code_extension;

/**
 * Only languages whose comments and strings one of the lexer's syntaxes reads by the language's own rules, so no text
 * is ever posted as a name.
 * @implNote Left out on purpose, and named by every answer about references as TARN_REFERENCES_NOT_EXTRACTED: Python
 * and PowerShell, whose strings and comments shell rules misread; Lua, whose comments and long strings no syntax reads;
 * Rust (raw strings, lifetimes), Go (raw strings in backticks), C# (verbatim strings) and Zig (line strings), whose
 * multi-line strings C rules end at the first line end; Swift (`#"..."#`), Dart (`r'...'`) and Groovy with its Gradle
 * scripts (`/.../`), whose raw and slashy strings triple-quote rules read as code; and `.m`, which MATLAB shares with
 * Objective-C.
 */
static const code_extension extensions[] = {
    {".c", LEXER_C},
    {".h", LEXER_C},
    {".cc", LEXER_C},
    {".cpp", LEXER_C},
    {".cxx", LEXER_C},
    {".hpp", LEXER_C},
    {".hh", LEXER_C},
    {".java", LEXER_TRIPLE_QUOTED},
    {".kt", LEXER_TRIPLE_QUOTED},
    {".kts", LEXER_TRIPLE_QUOTED},
    {".scala", LEXER_TRIPLE_QUOTED},
    {".ts", LEXER_SCRIPT},
    {".mts", LEXER_SCRIPT},
    {".cts", LEXER_SCRIPT},
    {".tsx", LEXER_JSX},
    {".js", LEXER_JSX},
    {".mjs", LEXER_JSX},
    {".cjs", LEXER_JSX},
    {".jsx", LEXER_JSX},
    {".sh", LEXER_SHELL},
    {".bash", LEXER_SHELL},
    {".zsh", LEXER_SHELL},
    {".cmake", LEXER_CMAKE},
};

/** One identifier and the line it first appears on. */
typedef struct {
    const char *start;
    size_t length;
    size_t line;
} posting;

static int syntax_of(const char *path, lexer_syntax *syntax) {
    size_t index;
    if (extract_path_named(path, "CMakeLists.txt", NULL)) {
        *syntax = LEXER_CMAKE;
        return 1;
    }
    for (index = 0; index < sizeof extensions / sizeof extensions[0]; index++) {
        if (extract_path_named(path, NULL, extensions[index].suffix)) {
            *syntax = extensions[index].syntax;
            return 1;
        }
    }
    return 0;
}

static int claims(const char *path) {
    lexer_syntax syntax;
    return syntax_of(path, &syntax);
}

static int compare_postings(const void *left, const void *right) {
    const posting *first = left;
    const posting *second = right;
    size_t shorter = first->length < second->length ? first->length : second->length;
    int order = memcmp(first->start, second->start, shorter);
    if (order != 0) {
        return order;
    }
    if (first->length != second->length) {
        return first->length < second->length ? -1 : 1;
    }
    return first->line < second->line ? -1 : first->line > second->line ? 1 : 0;
}

static int same_identifier(const posting *first, const posting *second) {
    return first->length == second->length && memcmp(first->start, second->start, first->length) == 0;
}

static void add_posting(posting **postings, size_t *count, size_t *capacity, const lexer_token *token) {
    if (*count == *capacity) {
        *capacity = *capacity == 0 ? 256 : *capacity * 2;
        *postings = memory_resize(*postings, *capacity * sizeof **postings);
    }
    (*postings)[*count].start = token->start;
    (*postings)[*count].length = token->length;
    (*postings)[*count].line = token->line;
    (*count)++;
}

/**
 * Posts each identifier outside comments and strings once per file, at the line it first appears on; the other lines
 * are found on demand by reading the file again, which keeps the index to one row per name and file. In CMake the
 * names inside a generator expression are posted too, quoted or not.
 */
static int extract(const tarn_source *source, tarn_emit *emit) {
    tarn_lexer lexer;
    lexer_token token;
    lexer_syntax syntax = LEXER_C;
    posting *postings = NULL;
    size_t count = 0;
    size_t capacity = 0;
    size_t index;
    syntax_of(source->path, &syntax);
    lexer_init(&lexer, source->content, source->length, syntax);
    for (token = lexer_next(&lexer); token.kind != TOKEN_END; token = lexer_next(&lexer)) {
        if (token.kind == TOKEN_IDENTIFIER) {
            add_posting(&postings, &count, &capacity, &token);
        } else if (syntax == LEXER_CMAKE && (token.kind == TOKEN_WORD || token.kind == TOKEN_STRING)) {
            lexer_generator_scan scan = {0, 0};
            lexer_token inside;
            while (lexer_next_generator_identifier(&token, &scan, &inside)) {
                add_posting(&postings, &count, &capacity, &inside);
            }
        }
    }
    if (count > 1) {
        qsort(postings, count, sizeof *postings, compare_postings);
    }
    for (index = 0; index < count; index++) {
        if (index == 0 || !same_identifier(&postings[index], &postings[index - 1])) {
            char *identifier = memory_copy_bytes(postings[index].start, postings[index].length);
            const char *values[1];
            values[0] = identifier;
            tarn_emit_fact(emit, "references", postings[index].line, values);
            free(identifier);
        }
    }
    free(postings);
    return 0;
}

const tarn_extractor tarn_extractor_identifiers = {"identifiers", claims, extract, TARN_READS_FILE_ONLY};
