#include "header_reader.h"
#include "reference_check.h"
#include "reference_page.h"
#include "test_assert.h"
#include "text_builder.h"

#include <stdlib.h>
#include <time.h>

#define CHUNK 200u

static const char *const seeds[] = {
    "#ifndef POND_H\n#define POND_H\n#include <stdint.h>\n/** @file What a pond is. */\n"
    "/** A pond. `POND_DRY` when empty.\n *\n * - one\n *   1. two `three`\n *\n *     code();\n */\n"
    "typedef struct pond { union { int a; struct { int b; } c; } d; int (*fill)(struct pond *self, int by); } pond;\n"
    "/** States. */\ntypedef enum pond_state { POND_DRY = 0, /**< None. */ POND_FULL = (1 << 2) } pond_state;\n#endif\n",
    "#if defined(A) && !B\n#define POND_API __declspec(dllexport)\n#elif C\n#define POND_API\n#else\n#error no\n#endif\n"
    "/** Fills it, see pond_drain and <b>this</b> [x](javascript:y).\n * @param[in,out] self the pond\n * @param by how much\n"
    " * @return whether it fits, https://pond.example/a_b.\n */\nPOND_API int pond_fill(int *self, unsigned by);\n"
    "/// Drains it.\n/// @param self the pond\nextern void (*pond_drain(int self))(int);\n",
    "#ifdef __cplusplus\nextern \"C\" {\n#endif\n#define POND_AREA(w, h, ...) \\\n    ((w) * (h)) /**< Its area. */\n"
    "POND_BEGIN\n\nPOND_DECLARE(frog);\nstatic inline int pond_twice(int a) { return '{' + a; }\n"
    "/* plain */ extern const char *const names[], other[2][3];\n#ifdef __cplusplus\n}\nclass c;\n#endif\n",
};

static const char *const snippets[] = {
    "(", ")", "{", "}", "[", "]", ";", ",", "*", "=", ":", "#if A\n", "#if 0\n", "#else\n", "#elif B\n", "#endif\n",
    "\n#define D(", "\"", "'", "/*", "*/", "/**", "/**<", "///", "//", "\\\n", "\\", "\n", "`", "```\n", "~~~\n", "@param ",
    "@return ", "\n * - ", "\n * 1. ", "\n *     ", "<", "](", "&#", "_", "typedef ", "struct ", "union {", "enum ", "...",
    "extern \"C\" {", "#ifdef __cplusplus\n", "[[", "__attribute__((", "a(", "a ", "\xff", "\xe2\x80\xae", "\r\n", "\t", "# ",
    " POND_API(", "(int)", "(void)", " a(b)", "\n * Pond: ", "#if A\nint a;\n#endif\n", "#elif B\nint a;\n",
};

#define SNIPPET_COUNT (sizeof snippets / sizeof snippets[0])

static unsigned long long state = 88172645463325252ULL;

static size_t random_below(size_t limit) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (size_t)(state % limit);
}

static void insert(text_builder *text, size_t at, const char *bytes, size_t length) {
    text_builder rest = {0};
    text_builder_append(&rest, text->text + at, text->length - at);
    text->length = at;
    text_builder_append(text, bytes, length);
    text_builder_append(text, rest.text, rest.length);
    text_builder_free(&rest);
}

static void erase(text_builder *text, size_t at, size_t length) {
    memmove(text->text + at, text->text + at + length, text->length - at - length);
    text->length -= length;
}

static void change(text_builder *text) {
    size_t at = random_below(text->length);
    size_t length = random_below(text->length - at < CHUNK ? text->length - at : CHUNK);
    const char *snippet = snippets[random_below(SNIPPET_COUNT)];
    size_t repeats = random_below(8) == 0 ? random_below(CHUNK) : 1;
    char *copied;
    switch (random_below(4)) {
    case 0:
        text->text[at] = (char)random_below(256);
        break;
    case 1:
        erase(text, at, length);
        break;
    case 2:
        for (; repeats > 0; repeats--) {
            insert(text, at, snippet, strlen(snippet));
        }
        break;
    default:
        copied = malloc(length + 1);
        memcpy(copied, text->text + at, length);
        insert(text, random_below(text->length), copied, length);
        free(copied);
    }
}

/** Whether HTML the page itself does not write opens at a position. */
static int opens_html(const char *text) {
    return text[0] == '<' && strncmp(text, "<a id=\"", 7) != 0 && strncmp(text, "</a>", 4) != 0 &&
           strncmp(text, "<https://", 9) != 0;
}

/** Whether a link, whose text a `[` opened, leads anywhere but to an anchor of the page. */
static int leads_away(const char *text, int is_link_open) {
    return is_link_open && text[0] == ']' && text[1] == '(' && text[2] != '#';
}

static size_t count_run(const char *text, char character) {
    size_t count = 0;
    while (text[count] == character) {
        count++;
    }
    return count;
}

/** The position after a code block or span opened at `text`, as CommonMark closes it, or NULL when it never closes. */
static const char *skip_code(const char *text, int is_block) {
    size_t fence = count_run(text, '`');
    const char *at = text + fence;
    while (*at != '\0') {
        size_t run = count_run(at, '`');
        int starts_line = at[-1] == '\n' || at[-1] == ' ';
        if (is_block ? run >= fence && starts_line : run == fence) {
            return at + run;
        }
        if (!is_block && at[0] == '\n') {
            return NULL;
        }
        at += run > 0 ? run : 1;
    }
    return NULL;
}

/** Whether the backticks at a position fence a block, which the page always marks with a language. */
static int opens_block(const char *page, const char *text) {
    size_t fence = count_run(text, '`');
    return fence >= 3 && text[fence] == 'c' && text[fence + 1] == '\n' &&
           (text == page || text[-1] == '\n' || text[-1] == ' ');
}

/** Reads a page as Markdown does, and expects that nothing in it opens HTML, a foreign link or code without an end. */
static void expect_safe(const char *page) {
    const char *at = page;
    int is_link_open = 0;
    while (at != NULL && *at != '\0') {
        if (*at == '\\' && at[1] != '\0') {
            at += 2;
        } else if (*at == '`') {
            at = skip_code(at, opens_block(page, at));
            EXPECT_TRUE(at != NULL);
        } else {
            EXPECT_TRUE(!opens_html(at));
            EXPECT_TRUE(!leads_away(at, is_link_open));
            is_link_open = *at == '[' || (is_link_open && *at != ']');
            at++;
        }
    }
}

/** Everything `tarn build` does with one header; returns the page, or NULL when it was refused. */
static char *build(const char *text, size_t length) {
    reference_file file;
    reference_names names;
    report out;
    char *page = NULL;
    report_init(&out);
    if (header_read("include/pond.h", text, length, &out, &file)) {
        reference_check(&file, &out);
        reference_names_collect(&file, 1, &names);
        page = reference_write_page(&file, 0, &names, &out);
        reference_names_free(&names);
    }
    EXPECT_TRUE(page != NULL || report_refused_count(&out) > 0);
    reference_file_free(&file);
    report_free(&out);
    return page;
}

static int try_header(const char *text, size_t length) {
    int failures = test_failures;
    char *page = build(text, length);
    int is_read = page != NULL;
    if (is_read) {
        expect_safe(page);
    }
    free(page);
    if (test_failures > failures) {
        fwrite(text, 1, length, stderr);
        fputs("\n----\n", stderr);
    }
    return is_read;
}

/** A header of one snippet over and over, up to the most bytes a header may hold. */
static void try_repeated(const char *snippet) {
    text_builder text = {0};
    clock_t start = clock();
    while (text.length + strlen(snippet) <= HEADER_MAXIMUM_BYTES) {
        text_builder_append_text(&text, snippet);
    }
    try_header(text.text, text.length);
    text_builder_free(&text);
    if (clock() - start > 5 * CLOCKS_PER_SEC) {
        fprintf(stderr, "%.0f s for repeated: %s\n", (double)(clock() - start) / CLOCKS_PER_SEC, snippet);
    }
}

static void try_changed(size_t *read) {
    text_builder text = {0};
    size_t changes = 1 + random_below(8);
    text_builder_append_text(&text, seeds[random_below(sizeof seeds / sizeof seeds[0])]);
    for (; changes > 0 && text.length > 1; changes--) {
        change(&text);
    }
    *read += (size_t)try_header(text.text, text.length);
    text_builder_free(&text);
}

/** `<runs> <seconds>`: changes the seeds that many times, and goes on until that much time has passed. */
int main(int argument_count, char **arguments) {
    long runs = argument_count > 1 ? atol(arguments[1]) : 1;
    long seconds = argument_count > 2 ? atol(arguments[2]) : 0;
    time_t start = time(NULL);
    size_t read = 0;
    long run;
    size_t index;
    for (index = 0; index < SNIPPET_COUNT; index++) {
        try_repeated(snippets[index]);
    }
    for (run = 0; (run < runs || time(NULL) - start < seconds) && test_failures == 0; run++) {
        try_changed(&read);
    }
    printf("%ld changed headers, %zu of them read, in %ld s\n", run, read, (long)(time(NULL) - start));
    EXPECT_TRUE(read > 0 && read < (size_t)run);
    return test_failures == 0 ? 0 : 1;
}
