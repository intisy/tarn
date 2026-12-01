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

static const code_extension extensions[] = {
    {".c", LEXER_C},       {".h", LEXER_C},       {".cc", LEXER_C},      {".cpp", LEXER_C},    {".cxx", LEXER_C},
    {".hpp", LEXER_C},     {".hh", LEXER_C},      {".m", LEXER_C},       {".java", LEXER_C},   {".kt", LEXER_C},
    {".kts", LEXER_C},     {".groovy", LEXER_C},  {".gradle", LEXER_C},  {".scala", LEXER_C},  {".ts", LEXER_C},
    {".mts", LEXER_C},     {".cts", LEXER_C},     {".tsx", LEXER_C},     {".js", LEXER_C},     {".mjs", LEXER_C},
    {".cjs", LEXER_C},     {".jsx", LEXER_C},     {".rs", LEXER_C},      {".go", LEXER_C},     {".cs", LEXER_C},
    {".swift", LEXER_C},   {".dart", LEXER_C},    {".zig", LEXER_C},     {".py", LEXER_SHELL}, {".sh", LEXER_SHELL},
    {".bash", LEXER_SHELL}, {".zsh", LEXER_SHELL}, {".ps1", LEXER_SHELL}, {".cmake", LEXER_CMAKE},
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

/**
 * Posts each identifier outside comments and strings once per file, at the line it first appears on; the other lines
 * are found on demand by reading the file again, which keeps the index to one row per name and file.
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
        if (token.kind != TOKEN_IDENTIFIER) {
            continue;
        }
        if (count == capacity) {
            capacity = capacity == 0 ? 256 : capacity * 2;
            postings = memory_resize(postings, capacity * sizeof *postings);
        }
        postings[count].start = token.start;
        postings[count].length = token.length;
        postings[count].line = token.line;
        count++;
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
