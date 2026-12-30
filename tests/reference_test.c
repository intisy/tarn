#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "directory.h"
#include "doc_comment.h"
#include "header_reader.h"
#include "memory.h"
#include "path.h"
#include "reference_build.h"
#include "reference_check.h"
#include "reference_page.h"
#include "reference_text.h"
#include "settings.h"
#include "test_assert.h"

#include <stdlib.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

#define EXPECT_HAS(text, part) EXPECT_TRUE(strstr((text), (part)) != NULL)
#define EXPECT_LACKS(text, part) EXPECT_TRUE(strstr((text), (part)) == NULL)

/** What checking one header at `include/pond.h` prints, its reading included. */
static char *findings_of(const char *header) {
    reference_file file;
    report out;
    char *text;
    report_init(&out);
    if (header_read("include/pond.h", header, strlen(header), &out, &file)) {
        reference_check(&file, &out);
    }
    text = report_format(&out);
    reference_file_free(&file);
    report_free(&out);
    return text;
}

static void expect_findings(const char *header, const char *expected) {
    char *actual = findings_of(header);
    EXPECT_TEXT(actual, expected);
    free(actual);
}

static char *page_of(const char *header) {
    reference_file file;
    reference_names names;
    report out;
    char *page = NULL;
    report_init(&out);
    if (header_read("include/pond.h", header, strlen(header), &out, &file)) {
        reference_names_collect(&file, 1, &names);
        page = reference_write_page(&file, 0, &names, &out);
        reference_names_free(&names);
    }
    if (page == NULL) {
        page = report_format(&out);
    }
    reference_file_free(&file);
    report_free(&out);
    return page;
}

static void append_slice(text_builder *out, const source_text *text) {
    text_builder_append(out, text->start, text->length);
}

/** Each declaration as `<kind letter> <name>(<parameters>){<parts>}`, and each name not shown as `? <text>`. */
static char *outline_of(const char *header) {
    static const char letters[] = "FSETCV";
    reference_file file;
    report out;
    text_builder outline = {0};
    size_t index;
    size_t inner;
    report_init(&out);
    if (!header_read("include/pond.h", header, strlen(header), &out, &file)) {
        char *refusal = report_format(&out);
        text_builder_append_text(&outline, refusal);
        free(refusal);
    }
    for (index = 0; index < file.declaration_count && report_refused_count(&out) == 0; index++) {
        const reference_declaration *item = &file.declarations[index];
        text_builder_append_character(&outline, letters[item->kind]);
        text_builder_append_character(&outline, ' ');
        append_slice(&outline, &item->entry.name);
        text_builder_append_character(&outline, '(');
        for (inner = 0; inner < item->entry.parameter_count; inner++) {
            text_builder_append_text(&outline, inner > 0 ? "," : "");
            append_slice(&outline, &item->entry.parameters[inner]);
        }
        text_builder_append_text(&outline, item->entry.is_variadic ? "...)" : ")");
        for (inner = 0; inner < item->part_count; inner++) {
            text_builder_append_text(&outline, inner > 0 ? "," : "{");
            append_slice(&outline, &item->parts[inner].name);
            text_builder_append(&outline, "^^^^", item->parts[inner].depth);
        }
        text_builder_append_text(&outline, item->part_count > 0 ? "}\n" : "\n");
    }
    for (index = 0; index < file.not_shown_count && report_refused_count(&out) == 0; index++) {
        text_builder_append_text(&outline, "? ");
        append_slice(&outline, &file.not_shown[index]);
        text_builder_append_character(&outline, '\n');
    }
    reference_file_free(&file);
    report_free(&out);
    return text_builder_take(&outline);
}

static void expect_outline(const char *header, const char *expected) {
    char *actual = outline_of(header);
    EXPECT_TEXT(actual, expected);
    free(actual);
}

static void append_comment(text_builder *out, const reference_entry *entry) {
    if (entry->comment.start != NULL) {
        append_slice(out, &entry->name);
        text_builder_append_text(out, " ");
        append_slice(out, &entry->comment);
        text_builder_append_character(out, '\n');
    }
}

/** Expects `<name> <comment>` for each declaration and part that has one, then `? <text>` for what is not shown. */
static void expect_comments(const char *header, const char *expected) {
    reference_file file;
    report out;
    text_builder comments = {0};
    size_t index;
    size_t part;
    report_init(&out);
    EXPECT_TRUE(header_read("include/pond.h", header, strlen(header), &out, &file));
    text_builder_append_text(&comments, "");
    for (index = 0; index < file.declaration_count; index++) {
        append_comment(&comments, &file.declarations[index].entry);
        for (part = 0; part < file.declarations[index].part_count; part++) {
            append_comment(&comments, &file.declarations[index].parts[part]);
        }
    }
    for (index = 0; index < file.not_shown_count; index++) {
        text_builder_append_text(&comments, "? ");
        append_slice(&comments, &file.not_shown[index]);
        text_builder_append_character(&comments, '\n');
    }
    EXPECT_TEXT(comments.text, expected);
    text_builder_free(&comments);
    reference_file_free(&file);
    report_free(&out);
}

static void every_kind_in_the_headers_order(const char *work_folder) {
    (void)work_folder;
    expect_outline("#ifndef POND_H\n#define POND_H\n#include <stdint.h>\n"
                   "#define POND_DEPTH 4u\n#define POND_AREA(width, height) ((width) * (height))\n"
                   "typedef struct pond pond;\n"
                   "typedef enum pond_state { POND_DRY = 0, POND_FULL = (1, 2) } pond_state;\n"
                   "typedef struct pond_fish { uint32_t size; const char *name, *kind; int fins : 3; } pond_fish;\n"
                   "extern const int pond_count;\n"
                   "POND_API int pond_fill(pond *into, uint8_t bytes[POND_DEPTH + 1]);\n"
                   "#endif\n",
                   "C POND_DEPTH()\nC POND_AREA(width,height)\nT pond()\nE pond_state(){POND_DRY,POND_FULL}\n"
                   "S pond_fish(){size,name,kind,fins}\nV pond_count()\nF pond_fill(into,bytes)\n");
}

static void declarators_as_c_writes_them(const char *work_folder) {
    (void)work_folder;
    expect_outline("int a(void);\nint b();\nunsigned int c(unsigned d, unsigned int, const char *const *e, struct f *g);\n"
                   "void (*h(int i, void (*j)(int)))(int k);\n"
                   "typedef int (*l)(void *m, ...);\ntypedef int (n)(int o);\n"
                   "EXPORT(int) p(int q);\nint API(r)(int s);\n"
                   "__attribute__((format(printf, 1, 2))) int t(const char *u, ...) NOEXCEPT;\n"
                   "static inline int v(int w) { return w ? (1) : 2; }\n"
                   "extern int x, *y;\nint (WINAPI *z)(int);\n_Static_assert(sizeof(int) == 4, \"a; b\");\n",
                   "F a()\nF b()\nF c(d,,e,g)\nF h(i,j)\nT l(m...)\nT n(o)\nF p(q)\nF r(s)\nF t(u...)\nF v(w)\n"
                   "V x()\nV y()\nV z()\n");
}

static void only_the_guard_is_taken_for_one(const char *work_folder) {
    (void)work_folder;
    expect_outline("#if A\n#endif\n#define A\n", "C A()\n");
    expect_outline("#ifdef A\n#else\n#define A\n#endif\n", "C A()\n");
    expect_outline("#ifndef A\n#define A 1\n#endif\n", "C A()\n");
    expect_outline("#ifndef A\n#define A\n#endif\nint b;\n", "C A()\nV b()\n");
    expect_outline("/* a */\n#pragma once\n#ifndef A\n#define A 1\nint b;\n#endif /* A */\n// end\n", "V b()\n");
    expect_outline("#ifndef A\n#define A 1\n#define B 2\n#endif\nint b;\n", "C A()\nC B()\nV b()\n");
    expect_outline("#ifndef A\n#define A\nint b;\n#endif\nint c;\n", "V b()\nV c()\n");
    expect_outline("#ifndef A\n#define A 1\nint b;\n#else\nint c;\n#endif\n", "C A()\nV b()\nV c()\n");
    expect_outline("#if !defined(A)\n#define A\n#ifndef B\n#define B\n#endif\n#endif\n", "C B()\n");
}

static void structs_inside_structs(const char *work_folder) {
    (void)work_folder;
    expect_outline("typedef struct a { union { int b; struct { int c; } d; } e; union { int f; }; int (*g)(int h); } a;\n"
                   "struct i { int j; };\nenum { K, L };\ntypedef struct { int m; } n, *o;\nstruct p;\n",
                   "S a(){e,b^,d^,c^^,f,g}\nS i(){j}\nE enum(){K,L}\nS n(){m}\nT o()\n? struct p;\n");
}

static void names_only_a_macro_makes_are_not_shown(const char *work_folder) {
    (void)work_folder;
    expect_outline("POND_BEGIN\n\nPOND_DECLARE(frog);\nPOND_HANDLE(toad)\n\nint old PARAMS((int a));\n"
                   "enum e { A, LIST(X), B };\nint b(void);\nPOND_END\n",
                   "E e(){A,B}\nF b()\n? POND_BEGIN\n? POND_DECLARE(frog);\n? POND_HANDLE(toad)\n? int old PARAMS((int a));\n"
                   "? LIST(X)\n? POND_END\n");
}

static void conditions_are_shown_and_never_decided(const char *work_folder) {
    char *page;
    (void)work_folder;
    page = page_of("#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
                   "#if defined(_WIN32)\n/** Marks what is public. */\n#define POND_API __declspec(dllexport)\n"
                   "#elif defined(__GNUC__)\n#define POND_API __attribute__((x))\n#else\n#define POND_API\n#endif\n"
                   "#if 0\nint never(void);\n#endif\n#if 0\n#else\nint always(void);\n#endif\n"
                   "struct a {\n#ifdef B\n/** The c. */\nint c;\n#endif\n};\n"
                   "#ifdef __cplusplus\n}\nclass d;\n#endif\n");
    EXPECT_HAS(page, "## `POND_API`\n\n```c\n#if defined(_WIN32)\n#define POND_API __declspec(dllexport)\n"
                     "#elif defined(__GNUC__)\n#define POND_API __attribute__((x))\n#else\n#define POND_API\n#endif\n```\n\n"
                     "Marks what is public.\n\n<a id=\"always\">");
    EXPECT_LACKS(page, "Under `#");
    EXPECT_LACKS(page, "never");
    EXPECT_HAS(page, "`always`");
    EXPECT_HAS(page, "`int c` (under `#ifdef B`): The c.");
    EXPECT_TEXT(strstr(page, "## Not shown") == NULL ? page : strstr(page, "## Not shown"), "## Not shown\n\n- Line 12: `#if 0`\n- Line 27: `class d;`\n");
    EXPECT_TRUE(strstr(strstr(page, "id=\"POND_API\"") + 1, "id=\"POND_API\"") == NULL);
    free(page);
}

static void expect_page_has(const char *header, const char *part) {
    char *page = page_of(header);
    if (strstr(page, part) == NULL) {
        EXPECT_TEXT(page, part);
    }
    free(page);
}

static void every_form_of_an_item_stands_in_one_block(const char *work_folder) {
    (void)work_folder;
    expect_page_has("#if A\n#if B\n#define P 1\n#elif C\n#error no\n#else\n#define P 2\n#endif\n#elif D\n#define P 3\n#endif\n"
                    "#ifndef P\n/** The p. */\n#define P 4\n#endif\n",
                    "```c\n#if A\n#if B\n#define P 1\n#elif C\n#else\n#define P 2\n#endif\n#elif D\n#define P 3\n#endif\n"
                    "#ifndef P\n#define P 4\n#endif\n```\n\nThe p.\n");
    expect_page_has("#if A\n/** One. */\nint a;\n#else\n/** One. */\nint a;\n#endif\n/** Two. */\nint b;\n",
                    "\n```\n\nOne.\n\n<a id=\"b\">");
    expect_page_has("typedef struct a a;\n/** An a. */\nstruct a { int b; };\n",
                    "```c\ntypedef struct a a;\nstruct a { int b; };\n```\n\nAn a.\n");
    expect_page_has("#ifdef __cplusplus\n#elif B\nint a;\n#else\nint a;\n#endif\n",
                    "```c\n#ifdef __cplusplus\n#elif B\nint a;\n#endif\nint a;\n```\n");
    expect_page_has("#if A\n/** One. */\nstruct a { /** B. */ int b; };\n#else\n/** Two. */\nstruct a { /** C. */ int c; };\n#endif\n",
                    "```\n\nUnder `#if A`.\n\nOne.\n\n**Members**\n\n- <a id=\"a.b\"></a>`int b`: B.\n\n"
                    "Under `#if A`, `#else`.\n\nTwo.\n\n**Members**\n\n- <a id=\"a.c\"></a>`int c`: C.\n");
}

static void the_overview_lists_every_item_in_its_group(const char *work_folder) {
    (void)work_folder;
    expect_page_has("/** Depth. In water. */\n#define A 1\n/** The b\n * of it, see `d`.\n */\nextern int b;\nstruct c { int x; };\n"
                    "void d(void);\n#define E(x) x\nenum { F };\n/** @return g. */\nint g(void);\n",
                    "## Overview\n\n**Functions**\n\n- [`d`](#d)\n- [`g`](#g)\n\n**Types**\n\n- [`c`](#c)\n- [`enum`](#F)\n\n"
                    "**Constants and macros**\n\n- [`A`](#A): Depth.\n- [`E`](#E)\n\n"
                    "**Variables**\n\n- [`b`](#b): The b of it, see [`d`](#d).\n\n<a id=\"A\">");
}

static void the_overview_keeps_one_line_for_each_item(const char *work_folder) {
    (void)work_folder;
    expect_page_has("/** Resets, in order:\n * - the water\n * - the fish. And more.\n */\nvoid a(void);\nvoid b(void);\n",
                    "- [`a`](#a): Resets, in order: - the water - the fish.\n- [`b`](#b)\n\n");
    expect_page_has("#define a prefix_a\n/** Fills. */\nvoid a(void);\n", "**Functions**\n\n- [`a`](#a): Fills.\n\n<a");
}

static void a_labelled_line_after_the_result_stands_alone(const char *work_folder) {
    (void)work_folder;
    expect_page_has("/**\n * A.\n * @return whether it fits,\n *   or not: never.\n * Water: any.\n *   Salt: too.\n * Two words: no.\n"
                    " * Ice:\n */\nint a(void);\n",
                    "**Returns:** whether it fits, or not: never.\n\nWater: any. Salt: too. Two words: no.\n\nIce:\n");
    expect_page_has("/** A. @return\n * ```\nb: c\n * ```\n */\nint a(void);\n", "**Returns:** \n\n```c\nb: c\n```\n");
}

static void two_readings_that_fit_are_not_shown(const char *work_folder) {
    static const char *const hidden[] = {
        "API EXPORT(int) p(int);",  "API EXPORT() p(int);",     "API EXPORT(int) p;",      "API pond p(other);",
        "pond p(int) NOTHROW;",     "int p(other) LAST;",       "int CALL(x) p(other);",   "EXPORT(pond)(*p)(int);",
        "int CALL(p, (int a), q);", "int CALL(p, (int a)) LAST;", "int CALL(p, 1) NONNULL((1)) LAST;",
        "int p(void (*a)(int), API pond b(other));",            "extern int p LAST;",      "extern API pond p;",
        "EXPORT(pond)(p)(int);",    "int EXPORT(pond)(p);",
        "typedef struct { int a; } PACKED p;",
    };
    size_t index;
    (void)work_folder;
    for (index = 0; index < sizeof hidden / sizeof hidden[0]; index++) {
        text_builder expected = {0};
        text_builder_append_text(&expected, "? ");
        text_builder_append_text(&expected, hidden[index]);
        text_builder_append_text(&expected, "\n");
        expect_outline(hidden[index], expected.text);
        text_builder_free(&expected);
    }
    expect_outline("struct a { int b; pond c GUARDED(lock); int (*d)(int); } PACKED;",
                   "S a(){b,d}\n? pond c GUARDED(lock);\n? PACKED\n");
}

static void one_reading_that_fits_is_shown(const char *work_folder) {
    (void)work_folder;
    expect_outline("API pond a(void);\nAPI pond *b(other);\nint c(const char *d, ...) FORMAT(e, f);\nint g ALIGNED(16);\n"
                   "int ALIGNED(16) h;\nAPI EXPORT(int) i(int j);\nint k(void) NOTHROW(x);\nother l(other);\n"
                   "API pond m(IN pond n, struct o *p);\nextern const pond q;\n",
                   "F a()\nF b()\nF c(d...)\nV g()\nV h()\nF i(j)\nF k()\nF l()\nF m(n,p)\nV q()\n");
    expect_outline("API pond a(void) CONST;\npond b(void) CONST NOTHROW(x);\npond *c(other d) LAST;\nAPI pond e(other f) LAST;\n"
                   "extern int g(char *h, int) NONNULL((1)) LAST;\nAPI pond i() NOTHROW;\nint CALL(x) j(int);\n"
                   "API void CALL k(other l);\nint m(other (*n)(other));\n",
                   "F a()\nF b()\nF c(d)\nF e(f)\nF g(h,)\nF i()\nF j()\nF k(l)\nF m(n)\n");
    expect_outline("pond a(other b) LAST;\nstatic pond c(int d) NONNULL((1));\n", "F a(b)\nF c(d)\n");
    expect_outline("typedef void (CALLP a)(int b);\ntypedef pond (CALLP c)(other);\nvoid (CALL d)(other e);\n"
                   "typedef unsigned __int32 f;\nstruct g { char ALIGNED(sizeof(int)) h; };\n",
                   "T a(b)\nT c()\nF d(e)\nT f()\nS g(){h}\n");
}

/** What docs/definitions/reference.md says of the shapes that are read wrong, held so that it stays true. */
static void the_two_shapes_that_are_read_wrong(const char *work_folder) {
    (void)work_folder;
    expect_outline("API WRAP(void) a(int);\nint WRAP(int) b(int);\n", "F WRAP()\nF WRAP()\n");
    expect_outline("int (a LAST)(int b);\n", "F LAST(b)\n");
    expect_outline("API WRAP(void) a(int b);\nint WRAP(int) c(int d);\n", "F a(b)\nF c(d)\n");
}

static void a_page_is_exact(const char *work_folder) {
    char *page;
    (void)work_folder;
    page = page_of("/**\n * @file\n * A pond, for `pond_fill` and others.\n */\n"
                   "/** Whether it holds water. */\ntypedef enum pond_state {\n    /** None. */\n    POND_DRY = 0,\n"
                   "    POND_FULL /**< To the brim. */\n} pond_state;\n"
                   "/** What fills a pond. */\ntypedef struct pond_rain {\n    int size;\n    /** Asks for more. "
                   "@blocking it waits.\n     * @param how much. */\n    int (*more)(int how);\n} pond_rain;\n"
                   "/**\n * Fills it, see pond_state.\n *\n * @implNote Slow.\n * @param[in] into the pond.\n"
                   " * @return POND_FULL.\n */\nPOND_API int pond_fill(int *into,\n                       int by);\n");
    EXPECT_TEXT(page,
                "# pond.h\n\nA pond, for [`pond_fill`](#pond_fill) and others.\n\n"
                "Made from `include/pond.h` and the comments in it.\n\n"
                "## Overview\n\n**Functions**\n\n- [`pond_fill`](#pond_fill): Fills it, see [pond_state](#pond_state).\n\n"
                "**Types**\n\n- [`pond_state`](#pond_state): Whether it holds water.\n"
                "- [`pond_rain`](#pond_rain): What fills a pond.\n\n"
                "<a id=\"pond_state\"></a>\n\n## `pond_state`\n\n```c\ntypedef enum pond_state {\n    POND_DRY = 0,\n"
                "    POND_FULL\n} pond_state;\n```\n\nWhether it holds water.\n\n**Values**\n\n"
                "- <a id=\"POND_DRY\"></a>`POND_DRY = 0`: None.\n- <a id=\"POND_FULL\"></a>`POND_FULL`: To the brim.\n\n"
                "<a id=\"pond_rain\"></a>\n\n## `pond_rain`\n\n```c\ntypedef struct pond_rain {\n    int size;\n"
                "    int (*more)(int how);\n} pond_rain;\n```\n\nWhat fills a pond.\n\n**Members**\n\n"
                "- <a id=\"pond_rain.more\"></a>`int (*more)(int how)`: Asks for more.\n\n"
                "  **Blocking:** it waits.\n\n  **Parameters**\n\n  - `how`: much.\n\n"
                "<a id=\"pond_fill\"></a>\n\n## `pond_fill`\n\n```c\nPOND_API int pond_fill(int *into,\n"
                "                       int by);\n```\n\nFills it, see [pond_state](#pond_state).\n\n"
                "**Implementation note:** Slow.\n\n**Parameters**\n\n- `into` (in): the pond.\n\n"
                "**Returns:** [POND_FULL](#POND_FULL).\n");
    free(page);
}

static void the_check_refuses_each_fault_at_its_line(const char *work_folder) {
    (void)work_folder;
    expect_findings("/** A. `b` is one. */\nstruct a { int b;\nint c; };\nint d(void);\n"
                    "/** E.\n * @param f one.\n * @param g none.\n * @param f again.\n */\nint e(int f,\n  int h, int);\n"
                    "/** Not one, see `@param x` and me@param y. */\n#define I(j) j\n/* plain */\nMAKE(k);\n",
                    "warned include/pond.h:3 part-without-comment c of a has no comment\n"
                    "refused include/pond.h:4 item-without-comment d has no comment\n"
                    "refused include/pond.h:7 param-names-nothing e has no parameter g\n"
                    "warned include/pond.h:8 param-repeated f of e has a second @param\n"
                    "warned include/pond.h:11 param-unnamed parameter 3 of e has no name\n"
                    "warned include/pond.h:11 param-missing 2 parameters have no @param, the first is h of e\n"
                    "warned include/pond.h:15 not-shown MAKE(k); is not on the page\n");
}

static void one_comment_serves_every_declaration_of_a_name(const char *work_folder) {
    (void)work_folder;
    expect_findings("typedef struct a a;\n/** An a. */\nstruct a { /** B. */ int b; };\n"
                    "/** C.\n * @param ... the rest.\n */\nvoid c(char d, ...);\n",
                    "warned include/pond.h:7 param-missing 1 parameter has no @param, it is d of c\n");
    expect_findings("#if A\n/** D.\n * @param e one.\n * @param g none.\n */\n#define D()\n#else\n#define D(e)\n#endif\n",
                    "refused include/pond.h:4 param-names-nothing D has no parameter g\n");
}

static void a_trailing_comment_belongs_to_what_stands_before(const char *work_folder) {
    (void)work_folder;
    expect_findings("int a; /**< The a. */\n#define B 1 /**< The b. */\nint c; ///< The c,\n       ///< on two lines.\n"
                    "/// The d.\n///\n/// @param e it.\nvoid d(int e);\n/*! The f. */ extern int f;\n",
                    "");
}

static void a_trailing_comment_belongs_to_the_last_name_at_its_depth(const char *work_folder) {
    (void)work_folder;
    expect_comments("struct a { struct { int b; int c; } d; /**< The d. */ };\n", "d /**< The d. */\n");
    expect_comments("struct a { struct { int b; }; /**< The struct. */ int c; /**< The c. */ };\n",
                    "struct /**< The struct. */\nc /**< The c. */\n");
    expect_comments("struct a { int b, /**< The b. */ c; /**< The c. */ int d /**< The d. */, e /**< The e. */; };\n",
                    "b /**< The b. */\nc /**< The c. */\nd /**< The d. */\ne /**< The e. */\n");
    expect_comments("int a, /**< The a. */ b; /**< The b. */\n/** Both. */ int c, /** The d. */ d;\n",
                    "a /**< The a. */\nb /**< The b. */\nc /** Both. */\nd /** The d. */\n");
    expect_comments("int a, b; /**< The b. */\nint c(int d /**< The d. */); /**< The c. */\n",
                    "b /**< The b. */\nc /**< The c. */\n? /**< The d. */\n");
    expect_comments("typedef struct a { int b; } a, *c; /**< The c. */\n", "c /**< The c. */\n");
    expect_comments("enum { A, B = 2, /**< The B. */ C /**< The C. */ };\n", "B /**< The B. */\nC /**< The C. */\n");
    expect_comments("struct a { int b; MAKE(c); /**< Of nothing. */ enum { /**< Of nothing. */ D }; };\n",
                    "? MAKE(c);\n? /**< Of nothing. */\n? /**< Of nothing. */\n");
}

static void no_comment_crosses_a_line_of_the_preprocessor(const char *work_folder) {
    (void)work_folder;
    expect_comments("/** Of the file. */\n#ifndef A\n#define A\nint b;\n#endif\n", "? /** Of the file. */\n");
    expect_comments("/** Of old. */\n#if 0\nint old;\n#endif\nint b;\n", "? /** Of old. */\n? #if 0\n");
    expect_comments("/** Of both. */\n#if A\nint b;\n#endif\n", "? /** Of both. */\n");
    expect_comments("#if A\n/** Of the one. */\n#else\nint b;\n#endif\n", "? /** Of the one. */\n");
    expect_comments("/** Of b. */\n#ifdef __cplusplus\nextern \"C\" {\n#endif\nint b;\n#ifdef __cplusplus\n}\n#endif\n",
                    "? /** Of b. */\n");
    expect_comments("/** Of b. */\n#pragma pack(1)\nint b;\n", "? /** Of b. */\n");
    expect_comments("int b;\n#if A\n/**< Of what? */\n#endif\n", "? /**< Of what? */\n");
    expect_comments("struct a {\nint b;\n#if A\n/**< Of what? */\n/** Of c. */\nint c;\n/** Of d. */\n#endif\nint d;\n};\n",
                    "c /** Of c. */\n? /**< Of what? */\n? /** Of d. */\n");
    expect_comments("enum {\nA,\n#if A\n/**< Of what? */\n/** Of B. */\nB,\n/** Of C. */\n#endif\nC\n#if C\n/**< Of what? */\n"
                    "#endif\n};\n",
                    "B /** Of B. */\n? /**< Of what? */\n? /** Of C. */\n? /**< Of what? */\n");
    expect_comments("int a,\n#if A\n/**< Of what? */\n#endif\nb,\n/** Of c. */\n#if A\nc\n#endif\n;\n",
                    "? /**< Of what? */\n? /** Of c. */\n");
    expect_comments("/** Of the block. */\nextern \"C\" {\nint b;\n}\n/** Of c. */\nextern \"C\" int c;\n",
                    "c /** Of c. */\n? /** Of the block. */\n");
    expect_comments("/** Of b. */\n/* plain */\nint b;\n", "b /** Of b. */\n");
}

static void a_comment_that_says_nothing_is_none(const char *work_folder) {
    (void)work_folder;
    expect_findings("/** */\nint a;\n/***/\nint b;\n/**\n *\n */\nint c;\n///\nint d;\n///\n/// The e.\nint e;\n/**< */\n",
                    "refused include/pond.h:2 item-without-comment a has no comment\n"
                    "refused include/pond.h:4 item-without-comment b has no comment\n"
                    "refused include/pond.h:8 item-without-comment c has no comment\n"
                    "refused include/pond.h:10 item-without-comment d has no comment\n");
}

static void broken_headers_are_refused_with_their_place(const char *work_folder) {
    text_builder deep = {0};
    int level;
    (void)work_folder;
    expect_findings("int a;\nint b(int c;\n", "refused include/pond.h:2 header-unreadable the ( here is never closed\n");
    expect_findings("int a;\n}\n", "refused include/pond.h:2 header-unreadable the } here closes nothing\n");
    expect_findings("int a(int b];", "refused include/pond.h:1 header-unreadable the ] here closes a ( of line 1\n");
    expect_findings("\n/* a\n\n", "refused include/pond.h:2 header-unreadable the comment here is never closed\n");
    expect_findings("\nint a = \"b\n;", "refused include/pond.h:2 header-unreadable the string here is never closed\n");
    expect_findings("int a;\nint b\n", "refused include/pond.h:2 header-unreadable the declaration here never ends\n");
    expect_findings("\n#if A\n", "refused include/pond.h:2 header-unreadable the condition here is never closed\n");
    expect_findings("\n#endif\n", "refused include/pond.h:2 header-unreadable #endif without a condition\n");
    expect_findings("#if A\n#else\n#elif B\n#endif\n",
                    "refused include/pond.h:3 header-unreadable #elif after the #else of its condition\n");
    expect_findings("\nint a\xff;", "refused include/pond.h:2 header-unreadable a byte here is not UTF-8\n");
    for (level = 0; level < 200; level++) {
        text_builder_append_text(&deep, "struct a {\n");
    }
    expect_findings(deep.text, "refused include/pond.h:65 header-unreadable brackets nest deeper than 64\n");
    text_builder_free(&deep);
}

/** Expects an outline that begins with one item and the start of what is not shown. */
static void expect_outline_of_two(const char *header, const char *start) {
    char *actual = outline_of(header);
    EXPECT_TRUE(strncmp(actual, start, strlen(start)) == 0);
    free(actual);
}

static void one_unreadable_declaration_leaves_the_others(const char *work_folder) {
    (void)work_folder;
    expect_outline("typedef struct { OBJECT_HEAD } thing;\nint a;\n", "S thing()\nV a()\n? OBJECT_HEAD\n");
    expect_outline("struct a { int b; struct { int c } d; int e };\nint f;\n", "S a(){b,d}\nV f()\n? int c\n? int e\n");
    expect_outline("enum a { 1, B, = (C, D), E };\nint f;\n", "E a(){B,E}\nV f()\n? 1\n? = (C, D)\n");
    expect_outline("#define\n#define 1\nint a;\n", "V a()\n? #define\n? #define 1\n");
}

static void limits_refuse_what_is_past_them(const char *work_folder) {
    text_builder text = {0};
    size_t count;
    char *findings;
    (void)work_folder;
    text_builder_append_text(&text, "int a(");
    for (count = 0; count <= HEADER_MAXIMUM_LIST; count++) {
        text_builder_append_text(&text, count > 0 ? ",int b" : "int b");
    }
    text_builder_append_text(&text, ");");
    text_builder_append_text(&text, "int c(void);");
    expect_outline_of_two(text.text, "F c()\n? int a(");
    text_builder_free(&text);
    text_builder_append_text(&text, "#define A(");
    for (count = 0; count <= HEADER_MAXIMUM_LIST; count++) {
        text_builder_append_text(&text, count > 0 ? ",b" : "b");
    }
    text_builder_append_text(&text, ")\nint c(void);");
    expect_outline_of_two(text.text, "F c()\n? #define A(");
    text_builder_free(&text);
    text_builder_append_text(&text, "int c");
    for (count = 0; count <= HEADER_MAXIMUM_LIST; count++) {
        text_builder_append_text(&text, ",c");
    }
    text_builder_append_text(&text, ";");
    findings = outline_of(text.text);
    EXPECT_HAS(findings, "V c()\n? int c,c");
    free(findings);
    text_builder_free(&text);
    text_builder_append_text(&text, "/**");
    while (text.length < HEADER_MAXIMUM_COMMENT_BYTES) {
        text_builder_append_text(&text, " word");
    }
    text_builder_append_text(&text, "*/ int a;");
    findings = findings_of(text.text);
    EXPECT_HAS(findings, "refused include/pond.h:1 item-without-comment a has no comment\nwarned include/pond.h:1 not-shown ");
    free(findings);
    while (text.length <= HEADER_MAXIMUM_BYTES) {
        text_builder_append_text(&text, "int a;\n");
    }
    expect_findings(text.text, "refused include/pond.h:0 header-unreadable the file holds more than 2097152 bytes\n");
    text_builder_free(&text);
}

static void a_page_past_its_limit_is_refused(const char *work_folder) {
    text_builder text = {0};
    int statement;
    int count;
    char *page;
    (void)work_folder;
    for (statement = 0; statement < 20; statement++) {
        size_t start = text.length;
        text_builder_append_text(&text, "/**");
        while (text.length - start < HEADER_MAXIMUM_COMMENT_BYTES - 64) {
            text_builder_append_text(&text, " word");
        }
        text_builder_append_text(&text, "*/ int");
        for (count = 0; count < 250; count++) {
            char name[32];
            snprintf(name, sizeof name, "%s a%d_%d", count > 0 ? "," : "", statement, count);
            text_builder_append_text(&text, name);
        }
        text_builder_append_text(&text, ";\n");
    }
    page = page_of(text.text);
    EXPECT_TEXT(page, "refused include/pond.h:3 page-too-large here its page grows past 33554432 bytes\n");
    free(page);
    text_builder_free(&text);
}

/** Appends a text over and over until the header has that many bytes. */
static void fill(text_builder *text, const char *part, size_t length) {
    while (text->length + strlen(part) <= length) {
        text_builder_append_text(text, part);
    }
}

/** Reads, judges and writes a header, and expects that the first finding of any begins as given. */
static void expect_bounded(text_builder *header, const char *read_as, const char *page_as) {
    char *findings = findings_of(header->text);
    char *page = page_of(header->text);
    EXPECT_TRUE(strncmp(findings, read_as, strlen(read_as)) == 0);
    EXPECT_TRUE(strncmp(page, page_as, strlen(page_as)) == 0);
    if (test_failures > 0) {
        printf("%.200s\n%.200s\n", findings, page);
    }
    free(findings);
    free(page);
    text_builder_free(header);
}

/**
 * Inputs whose cost once grew with the square of their size. Each is refused, by its count of steps, as soon as
 * something in them is read again for every name.
 */
static void hostile_headers_stay_within_their_steps(const char *work_folder) {
    text_builder text = {0};
    int count;
    (void)work_folder;
    text_builder_append_text(&text, "/**");
    fill(&text, "x", 65000);
    text_builder_append_text(&text, "*/");
    fill(&text, "int a;", 700000);
    expect_bounded(&text, "", "# pond.h");
    text_builder_append_text(&text, "/**");
    fill(&text, " `aaaaaaaaab`", 65000);
    text_builder_append_text(&text, "*/enum e{");
    fill(&text, "aaaaaaaaa,", 1200000);
    text_builder_append_text(&text, "};");
    expect_bounded(&text, "warned include/pond.h:1 part-without-comment ", "# pond.h");
    for (count = 0; count < 30; count++) {
        size_t start = text.length;
        text_builder_append_text(&text, "/** A.");
        fill(&text, " @param a", start + 65000);
        text_builder_append_text(&text, "*/int f(int a);");
    }
    expect_bounded(&text, "warned include/pond.h:1 param-repeated ", "# pond.h");
    text_builder_append_text(&text, "/** A. */struct a { struct {");
    fill(&text, "int b;", 600000);
    text_builder_append_text(&text, "} d;");
    fill(&text, "/**< D. */", 1600000);
    text_builder_append_text(&text, "};");
    expect_bounded(&text, "warned include/pond.h:1 part-without-comment ", "# pond.h");
    text_builder_append_text(&text, "/** A. */struct a { /** B. */struct {");
    fill(&text, "int b;", 600000);
    text_builder_append_text(&text, "} c0");
    for (count = 1; count < 250; count++) {
        text_builder_append_text(&text, ",c");
    }
    text_builder_append_text(&text, ";};");
    expect_bounded(&text, "warned include/pond.h:1 part-without-comment ", "# pond.h");
    for (count = 0; count < 30; count++) {
        size_t ticks;
        text_builder_append_text(&text, "/** ");
        for (ticks = 1; ticks < 350; ticks++) {
            text_builder_append_repeated(&text, '`', ticks);
            text_builder_append_character(&text, ' ');
        }
        text_builder_append_text(&text, "*/int a;");
    }
    expect_bounded(&text, "", "# pond.h");
}

static void what_takes_too_many_steps_is_refused_at_its_place(const char *work_folder) {
    text_builder text = {0};
    int statement;
    int count;
    char *findings;
    (void)work_folder;
    text_builder_append_text(&text, "/** A. */\nint a;\n");
    for (statement = 0; statement < 3; statement++) {
        text_builder_append_text(&text, "/**");
        fill(&text, " @param a", (size_t)(statement + 1) * 65000);
        text_builder_append_text(&text, "*/\nint b");
        for (count = 1; count < 250; count++) {
            char name[32];
            snprintf(name, sizeof name, ",b%d_%d", statement, count);
            text_builder_append_text(&text, name);
        }
        text_builder_append_text(&text, ";\n");
    }
    findings = findings_of(text.text);
    EXPECT_HAS(findings, "refused include/pond.h:4 too-many-steps ");
    free(findings);
    text_builder_free(&text);
    text_builder_append_text(&text, "enum e {\n");
    for (count = 0; count <= 131072; count++) {
        text_builder_append_text(&text, count % 2 == 0 ? "a," : "a,\n");
    }
    text_builder_append_text(&text, "};");
    expect_bounded(&text, "refused include/pond.h:65537 header-unreadable the file declares more than 131072 names\n",
                   "refused include/pond.h:65537 header-unreadable ");
    fill(&text, "POND_BEGIN\n\n", 131073 * 12);
    expect_bounded(&text, "refused include/pond.h:262145 header-unreadable more than 131072 texts of it cannot be shown\n",
                   "refused include/pond.h:262145 header-unreadable ");
}

/** A comment's text as the Markdown of an item named `pond_self`, with `pond_a`, `list` and `POND_B` to link. */
static char *markdown_of(const char *comment) {
    static const char declared[] = "int pond_a(void);\nint list(void);\nenum { POND_B };\nint pond_self;";
    reference_file file;
    reference_names names;
    reference_place place;
    source_text text;
    text_builder markdown = {0};
    report out;
    report_init(&out);
    header_read("include/pond.h", declared, strlen(declared), &out, &file);
    reference_names_collect(&file, 1, &names);
    text.start = comment;
    text.length = strlen(comment);
    text.line = 1;
    place.names = &names;
    place.files = &file;
    place.page = "pond.md";
    place.file = 0;
    place.language = "c";
    place.item = file.declarations[3].entry.name;
    reference_write_text(&markdown, &place, &text, 0, 0);
    reference_names_free(&names);
    reference_file_free(&file);
    report_free(&out);
    return text_builder_take(&markdown);
}

static void expect_markdown(const char *comment, const char *expected) {
    char *actual = markdown_of(comment);
    EXPECT_TEXT(actual, expected);
    free(actual);
}

static void names_in_a_comment_become_links(const char *work_folder) {
    (void)work_folder;
    expect_markdown("pond_a, `pond_a`, `pond_a()`, `pond_a + 1`, POND_B, a pond_ab and pond_self.",
                    "[pond_a](#pond_a), [`pond_a`](#pond_a), [`pond_a()`](#pond_a), `pond_a + 1`, [POND_B](#POND_B), a "
                    "pond_ab and pond_self.");
    expect_markdown("The list is one, list() and `list` name it.",
                    "The list is one, [list](#list)() and [`list`](#list) name it.");
    expect_markdown("https://a.example/pond_a. http://b.example",
                    "<https://a.example/pond_a>. http\\://b.example");
}

static void comments_keep_their_blocks(const char *work_folder) {
    (void)work_folder;
    expect_markdown("One\ntwo.\n\n- a\n  b\n- c\n\n  d\n  1. e\n  2. f\n\nend\n",
                    "One two.\n\n- a b\n- c\n\n  d\n\n  1. e\n  2. f\n\nend");
    expect_markdown("Code:\n\n    if (a < b)\n      <b>\n\nand\n```\n<i>\n```\nend",
                    "Code:\n\n```c\nif (a < b)\n  <b>\n```\n\nand\n\n```c\n<i>\n```\n\nend");
}

static void comments_open_nothing_of_their_own(const char *work_folder) {
    (void)work_folder;
    expect_markdown("<script>x</script> <javascript:x> [a](javascript:x) ![b](c) &lt; a & b",
                    "\\<script>x\\</script> \\<javascript:x> \\[a](javascript:x) \\!\\[b](c) \\&lt; a & b");
    expect_markdown("!pond_a !`list` ![x] a! b != c !", "\\![pond_a](#pond_a) \\![`list`](#list) \\!\\[x] a! b != c !");
    expect_markdown("&#60; &#x3c; &copy; &_ www.x.example @a ```x`y", "\\&#60; \\&#x3c; \\&copy; &\\_ www\\.x.example \\@a \\`\\`\\`x\\`y");
    expect_markdown("1234567890. a\n\n123456789. b\n\n`  ` ` ` ` c `", "1234567890\\. a\n\n123456789. b\n\n`  ` ` ` `c`");
    expect_markdown("# a\n\n> b\n\n---\n\n1) c\n\n- # d\n\n_e_ *f* ~g~ |h| __i\\",
                    "\\# a\n\n\\> b\n\n\\---\n\n1. c\n\n- \\# d\n\n\\_e\\_ \\*f\\* \\~g\\~ \\|h\\| \\_\\_i\\\\");
    expect_markdown("a ` b\n\n``c", "a \\` b\n\n\\`\\`c");
    expect_markdown("```\nnever closed", "```c\nnever closed\n```");
    expect_markdown("```\n~~~\n~~~~\n````", "```c\n~~~\n~~~~\n```");
    expect_markdown("`a\n- b`", "\\`a\n\n- b\\`");
}

static void code_spans_hold_any_backticks(const char *work_folder) {
    text_builder out = {0};
    (void)work_folder;
    reference_write_code_span(&out, "'`'\n x", 6);
    EXPECT_TEXT(out.text, "``'`'  x``");
    text_builder_free(&out);
    reference_write_code_span(&out, "`a", 2);
    EXPECT_TEXT(out.text, "`` `a ``");
    text_builder_free(&out);
    reference_write_code_block(&out, "c", "a ```\nb", 7, 2);
    EXPECT_TEXT(out.text, "````c\n  a ```\n  b\n  ````");
    text_builder_free(&out);
}

static void words_are_split_outside_code(const char *work_folder) {
    static const char text[] = "/**\n * A `x @b y` c@d @e, f.\n * \\param g h\n * @brief i\n * @returns j\n */";
    source_text comment;
    doc_comment parsed;
    (void)work_folder;
    comment.start = text;
    comment.length = strlen(text);
    comment.line = 5;
    doc_comment_parse(&comment, &parsed);
    EXPECT_TRUE(parsed.count == 4);
    EXPECT_TRUE(source_text_is(&parsed.sections[0].text, "A `x @b y` c@d @e, f."));
    EXPECT_TRUE(source_text_is(&parsed.sections[1].argument, "g") && parsed.sections[1].argument.line == 7);
    EXPECT_TRUE(source_text_is(&parsed.sections[1].text, "h"));
    EXPECT_TRUE(parsed.sections[2].word.length == 0 && source_text_is(&parsed.sections[2].text, "i"));
    EXPECT_TRUE(doc_comment_find(&parsed, "return") == &parsed.sections[3]);
    doc_comment_free(&parsed);
}

static void marks_of_code_become_code(const char *work_folder) {
    (void)work_folder;
    expect_page_has("/** Fills @p into, see (@ref pond_b) or @c pond_b(). \\p by. `@p x` and me@p y. @p */\nvoid pond_a(int into, int by);\n"
                    "int pond_b;\n",
                    "\n\nFills `into`, see ([`pond_b`](#pond_b)) or [`pond_b()`](#pond_b). `by`. `@p x` and me\\@p y.\n\n**P**\n");
    expect_page_has("/** A:\n * @code{.c}\n * a @b (1);\n *\n *   x();\n * @endcode\n * Then @code a() @endcode ends.\n */\nint a;\n",
                    "\n\nA:\n\n```c\na @b (1);\n\n  x();\n```\n\nThen `a()` ends.\n");
    expect_page_has("/** A @code\n * b\n * @endcode c */\nint a;\n", "\n\nA\n\n```c\nb\n```\n\nc\n");
    expect_page_has("/** A\n * @code\n * @b ` c\n */\nint a;\n", "\n\nA\n\n```c\n@b ` c\n```\n");
    expect_page_has("/** A\n * ```\n * @b\n *\n * @c d\n * ```\n */\nint a;\n", "\n\nA\n\n```c\n@b\n\n@c d\n```\n");
}

static void a_comment_is_parsed_once_for_its_names(const char *work_folder) {
    source_text comment = source_text_from("/** A. */", 9, 1);
    doc_comment_memo memo;
    reference_work work = {0, 100};
    (void)work_folder;
    memset(&memo, 0, sizeof memo);
    doc_comment_recall(&memo, &comment, &work);
    EXPECT_TRUE(doc_comment_recall(&memo, &comment, &work)->count == 1);
    EXPECT_TRUE(work.taken == comment.length);
    doc_comment_memo_free(&memo);
}

/** Code written as a block of its own adds lines the comment has not. */
static void findings_after_code_keep_their_line(const char *work_folder) {
    (void)work_folder;
    expect_findings("/** A @code b\n * c @endcode d\n * @param e none.\n */\nint a(void);\n",
                    "refused include/pond.h:3 param-names-nothing a has no parameter e\n");
}

static void bytes_that_are_not_utf8_cost_one_comment(const char *work_folder) {
    (void)work_folder;
    expect_findings("/** A. */\nint a;\n/**\n * B\xfc. */\nint b; // \xe4\n#define C 1 /**< \xf6 */\n/** D. */\n"
                    "#define D 1 // \xe4\n",
                    "refused include/pond.h:5 item-without-comment b has no comment\n"
                    "refused include/pond.h:6 item-without-comment C has no comment\n"
                    "warned include/pond.h:3 not-shown /** * B\xef\xbf\xbd. */ is not on the page\n"
                    "warned include/pond.h:6 not-shown /**< \xef\xbf\xbd */ is not on the page\n");
    expect_findings("/** A. */\nint a;\n#define A \"\xfc\"\n",
                    "refused include/pond.h:3 header-unreadable a byte here is not UTF-8\n");
    expect_findings("int a;\nint b\xfc;\n", "refused include/pond.h:2 header-unreadable a byte here is not UTF-8\n");
}

static void marks_that_mislead_a_reader_are_spaces(const char *work_folder) {
    (void)work_folder;
    expect_page_has("/** A\xe2\x80\xae" "b\xe2\x81\xa6" "c\x1b[31md\x7f" "e. */\nint a;\n", "\n\nA b c \\[31md e.\n");
}

static void rare_shapes_are_read_as_c_reads_them(const char *work_folder) {
    (void)work_folder;
    expect_outline("#ifndef __cplusplus\nint a;\n#else\nint b;\n#endif\n#if defined __cplusplus\nint c;\n#endif\n",
                   "V a()\n? int b;\n? int c;\n");
    expect_page_has("#ifdef A\nint a;\n#elifdef B\nint b;\n#elifndef C\nint c;\n#endif\n",
                    "```c\n#ifdef A\n#elifdef B\n#elifndef C\nint c;\n#endif\n```");
    expect_outline("[[nodiscard]] int a(void);\nint b [[maybe_unused]];\n__extension__ typedef int c;\n"
                   "[[gnu::format(printf, 1)]] void d(int e);\nstruct [[gnu::aligned(8)]] f { int g; };\n",
                   "F a()\nV b()\nT c()\nF d(e)\nS f(){g}\n");
    expect_outline("static_assert(1, \"a\");\n_Static_assert(1, \"b\");\nint a;\n", "V a()\n");
    expect_findings("/** A. */\nstruct a {\n    /** One of both. */\n    union { int b; int c; };\n};\n",
                    "warned include/pond.h:4 part-without-comment b of a has no comment\n"
                    "warned include/pond.h:4 part-without-comment c of a has no comment\n");
    expect_page_has("/** A. */\nstruct a {\n    /** One of both. */\n    union { int b; int c; };\n};\n",
                    "</a>`union { ... }`: One of both.\n");
    expect_page_has("int/**/a;\n", "```c\nint a;\n```");
    expect_comments("/** Lone. */\nPOND_BEGIN\n\nint a;\n", "? /** Lone. */\n? POND_BEGIN\n");
    expect_comments("struct a {\n    /** Not of b. */\n#define C 1\n    int b;\n};\n", "C /** Not of b. */\n");
}

static void rare_comments_keep_their_meaning(const char *work_folder) {
    (void)work_folder;
    expect_findings("/** A.\n * @param ... none\n * @param\n */\nint a(void);\n",
                    "refused include/pond.h:2 param-names-nothing a has no parameter ...\n"
                    "refused include/pond.h:3 param-names-nothing a @param of a has no name\n");
    expect_page_has("/** A.\n * @param b: the b\n * @retval 0 fine\n */\nint a(int b);\n", "- `b`: the b\n\n**Returns:** 0 fine\n");
    expect_page_has("/** A.\n     First:\n\n         code\n */\nint a;\n", "\n\nA. First:\n\n```c\ncode\n```\n");
    expect_page_has("/** @file\n * One. */\n/** @file\n * Two. */\nint a;\n", "# pond.h\n\nOne.\n");
    expect_page_has("#if A \\\n  && B\n#ifdef C\n/** A. */\nstruct a;\n#endif\n#else\n#if D\n/** B. */\nstruct a;\n"
                    "#endif\n#endif\n",
                    "A.\n\nUnder `#if A \\   && B`, `#else`, `#if D`.\n\nB.");
    expect_markdown("- a\n\n\tb", "- a\n\n  b");
    expect_page_has("/** A ` b.\n *\n * @e f ` g. */\nint a;\n", "A \\` b.\n\n**E:** f \\` g.\n");
    expect_markdown("``` a ` b\nc", "\\`\\`\\` a \\` b c");
}

static void pages_have_steady_addresses(const char *work_folder) {
    char *text = reference_page_path("include/pond/deep.h");
    (void)work_folder;
    EXPECT_TEXT(text, "pond/deep.md");
    free(text);
    text = reference_page_path("src/include.h");
    EXPECT_TEXT(text, "src/include.md");
    free(text);
    text = reference_page_address("a/b/c.md", "a/d.md");
    EXPECT_TEXT(text, "../../a/d.md");
    free(text);
}

static void write_file(const char *work_folder, const char *path, const char *content) {
    char *on_disk = path_on_disk(work_folder, path);
    char *folder = path_parent(on_disk);
    EXPECT_TRUE(directory_make_all(folder) == 0);
    EXPECT_TRUE(directory_replace_file(on_disk, content, strlen(content)) == 0);
    free(folder);
    free(on_disk);
}

static char *read_file(const char *work_folder, const char *path) {
    char *on_disk = path_on_disk(work_folder, path);
    char *content = NULL;
    size_t length;
    if (directory_read_file(on_disk, &content, &length) != 0) {
        content = memory_copy_string("(missing)");
    }
    free(on_disk);
    return content;
}

/** Builds the repo in the work folder into its `out`, and returns what was reported. */
static char *build(const char *work_folder) {
    reference_surface surface;
    report out;
    char *output = path_join(work_folder, "out");
    char *findings;
    report_init(&out);
    if (reference_surface_read(work_folder, &out, &surface)) {
        reference_surface_write(&surface, output, &out);
    }
    reference_surface_free(&surface);
    findings = report_format(&out);
    report_free(&out);
    free(output);
    return findings;
}

static void expect_build(const char *work_folder, const char *settings, const char *expected) {
    char *findings;
    write_file(work_folder, SETTINGS_FILE, settings);
    findings = build(work_folder);
    EXPECT_TEXT(findings, expected);
    free(findings);
}

static void expect_file(const char *work_folder, const char *path, const char *expected) {
    char *content = read_file(work_folder, path);
    EXPECT_TEXT(content, expected);
    free(content);
}

static void a_surface_is_written_with_links_between_its_pages(const char *work_folder) {
    char *page;
    write_file(work_folder, "include/pond/a.h", "/** @file The first. More of it. */\n/** See b_two. */\nint a_one;\n");
    write_file(work_folder, "include/b.h", "/** See `a_one`. */\nint b_two;\n");
    expect_build(work_folder, "\xef\xbb\xbf{\"format\": 3, \"surface\": [\"include/pond/a.h\", \"include/b.h\"]}", "");
    expect_file(work_folder, "out/reference/README.md",
                "# Reference\n\n- [pond/a.h](pond/a.md): The first.\n- [b.h](b.md)\n");
    page = read_file(work_folder, "out/reference/pond/a.md");
    EXPECT_HAS(page, "See [b_two](../b.md#b_two).");
    free(page);
    page = read_file(work_folder, "out/reference/b.md");
    EXPECT_HAS(page, "See [`a_one`](pond/a.md#a_one).");
    free(page);
}

/** A name both files have leads to the page it is read on. */
static void a_link_prefers_the_page_it_stands_on(const char *work_folder) {
    static const char header[] = "/** One. */\nint pond_a;\n/** See pond_a. */\nint b;\n";
    char *page;
    write_file(work_folder, "a.h", header);
    write_file(work_folder, "b.h", header);
    expect_build(work_folder, "{\"surface\": [\"a.h\", \"b.h\"]}", "");
    page = read_file(work_folder, "out/reference/b.md");
    EXPECT_HAS(page, "See [pond_a](#pond_a).");
    free(page);
}

static void line_ends_do_not_change_a_page(const char *work_folder) {
    char *unix_page = page_of("/**\n * A\n * b.\n */\n#define A \\\n  1\nint a(int b,\n      int c);\n");
    char *windows_page =
        page_of("\xef\xbb\xbf/**\r\n * A\r\n * b.\r\n */\r\n#define A \\\r\n  1\r\nint a(int b,\r\n      int c);\r\n");
    (void)work_folder;
    EXPECT_TEXT(windows_page, unix_page);
    EXPECT_LACKS(windows_page, "\r");
    free(unix_page);
    free(windows_page);
}

static void a_broken_header_writes_nothing(const char *work_folder) {
    write_file(work_folder, "a.h", "int a;\n");
    write_file(work_folder, "b.h", "int b(;\n");
    expect_build(work_folder, "{\"surface\": [\"a.h\", \"b.h\"]}",
                 "refused b.h:1 header-unreadable the ( here is never closed\n");
    expect_file(work_folder, "out/reference/a.md", "(missing)");
}

/** Makes a link at `path` that leads to `target`, both below the work folder; returns 0 where this user may not. */
static int make_link(const char *work_folder, const char *path, const char *target) {
    char *link = path_on_disk(work_folder, path);
    char *leads_to = path_on_disk(work_folder, target);
    int is_made;
#ifdef _WIN32
    char *at;
    for (at = leads_to; *at != '\0'; at++) {
        *at = *at == '/' ? '\\' : *at;
    }
    is_made = CreateSymbolicLinkA(link, leads_to, directory_is_directory(leads_to) ? 3 : 2) != 0;
#else
    is_made = symlink(leads_to, link) == 0;
#endif
    if (!is_made) {
        puts("no link can be made here");
    }
    free(leads_to);
    free(link);
    return is_made;
}

static void remove_link(const char *work_folder, const char *path) {
    char *link = path_on_disk(work_folder, path);
    EXPECT_TRUE(directory_remove_file(link) == 0 || directory_remove_folder(link) == 0);
    free(link);
}

/** Whether links can be made; the case is passed over where they cannot. */
static int can_link(const char *work_folder) {
    write_file(work_folder, "probe/a", "");
    return make_link(work_folder, "probe/b", "probe/a");
}

static void no_link_is_read_through(const char *work_folder) {
    if (!can_link(work_folder)) {
        return;
    }
    write_file(work_folder, "away/a.h", "int a;\n");
    make_link(work_folder, "b.h", "away/a.h");
    make_link(work_folder, "include", "away");
    expect_build(work_folder, "{\"surface\": [\"b.h\"]}",
                 "refused b.h:0 surface-missing the file is not there, or a link leads to it\n");
    expect_build(work_folder, "{\"surface\": [\"include/a.h\"]}",
                 "refused include/a.h:0 surface-missing the file is not there, or a link leads to it\n");
}

static void settings_behind_a_link_are_not_read(const char *work_folder) {
    char *findings;
    char *other;
    if (!can_link(work_folder)) {
        return;
    }
    write_file(work_folder, "away/a.h", "int a;\n");
    write_file(work_folder, "away/tarn.json", "{\"surface\": [\"away/a.h\"]}");
    make_link(work_folder, "docs", "away");
    findings = build(work_folder);
    EXPECT_TEXT(findings, "refused docs/tarn.json:0 settings-unreadable the file cannot be read\n");
    free(findings);
    write_file(work_folder, "other/docs/kept", "");
    make_link(work_folder, "other/docs/tarn.json", "away/tarn.json");
    make_link(work_folder, "other/away", "away");
    other = path_join(work_folder, "other");
    findings = build(other);
    EXPECT_TEXT(findings, "refused docs/tarn.json:0 settings-unreadable the file cannot be read\n");
    free(findings);
    free(other);
}

static void nothing_is_written_through_a_link(const char *work_folder) {
    static const char settings[] = "{\"surface\": [\"pond/a.h\"]}";
    if (!can_link(work_folder)) {
        return;
    }
    write_file(work_folder, "pond/a.h", "int a;\n");
    write_file(work_folder, "away/a.md", "kept");
    write_file(work_folder, "away/pond/a.md", "kept");
    write_file(work_folder, "away/README.md", "kept");
    write_file(work_folder, "out/kept", "");
    make_link(work_folder, "out/reference", "away");
    expect_build(work_folder, settings, "refused pond/a.md:0 page-unwritable the page cannot be written\n");
    expect_file(work_folder, "away/pond/a.md", "kept");
    remove_link(work_folder, "out/reference");
    write_file(work_folder, "out/reference/kept", "");
    make_link(work_folder, "out/reference/pond", "away");
    expect_build(work_folder, settings, "refused pond/a.md:0 page-unwritable the page cannot be written\n");
    expect_file(work_folder, "away/a.md", "kept");
    remove_link(work_folder, "out/reference/pond");
    write_file(work_folder, "out/reference/pond/kept", "");
    make_link(work_folder, "out/reference/pond/a.md", "away/a.md");
    expect_build(work_folder, settings, "refused pond/a.md:0 page-unwritable the page cannot be written\n");
    expect_file(work_folder, "away/a.md", "kept");
    remove_link(work_folder, "out/reference/pond/a.md");
    make_link(work_folder, "out/reference/pond/a.md.new", "away/a.md");
    expect_build(work_folder, settings, "");
    expect_file(work_folder, "away/a.md", "kept");
    expect_file(work_folder, "out/reference/pond/a.md.new", "(missing)");
}

static void a_page_replaces_the_one_of_before(const char *work_folder) {
    char *page;
    write_file(work_folder, "a.h", "int a;\n");
    write_file(work_folder, "out/reference/a.md", "of before, and longer than the page that replaces it");
    write_file(work_folder, "out/reference/a.md.new", "left by a build that was stopped");
    expect_build(work_folder, "{\"surface\": [\"a.h\"]}", "");
    page = read_file(work_folder, "out/reference/a.md");
    EXPECT_HAS(page, "# a.h\n");
    EXPECT_LACKS(page, "of before");
    free(page);
    expect_file(work_folder, "out/reference/a.md.new", "(missing)");
}

static void two_files_never_make_one_page(const char *work_folder) {
    expect_build(work_folder, "{\"surface\": [\"a.h\", \"b.h\", \"A.h\", \"include/a.h\", \"readme.h\"]}",
                 "refused docs/tarn.json:0 surface-path surface[2] makes the same page as a.h\n"
                 "refused docs/tarn.json:0 surface-path surface[3] makes the same page as A.h\n"
                 "refused docs/tarn.json:0 surface-path surface[4] makes the same page as the index\n");
    expect_build(work_folder, "{\"surface\": [\"pond./a.h\"]}",
                 "refused docs/tarn.json:0 surface-path surface[0] is no plain path from the repo's root\n");
}

static void a_surface_has_limits_as_a_whole(const char *work_folder) {
    text_builder settings = {0};
    text_builder header = {0};
    char name[64];
    int count;
    text_builder_append_text(&settings, "{\"surface\": [\"a0.h\"");
    for (count = 1; count <= 4096; count++) {
        snprintf(name, sizeof name, ",\"a%d.h\"", count);
        text_builder_append_text(&settings, name);
    }
    text_builder_append_text(&settings, "]}");
    expect_build(work_folder, settings.text,
                 "refused docs/tarn.json:0 surface-too-large \"surface\" names more than 4096 files\n");
    text_builder_free(&settings);
    fill(&header, "//xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\n", 2000000);
    text_builder_append_text(&settings, "{\"surface\": [\"a0.h\"");
    for (count = 0; count < 34; count++) {
        snprintf(name, sizeof name, "a%d.h", count);
        write_file(work_folder, name, header.text);
        snprintf(name, sizeof name, ",\"a%d.h\"", count);
        text_builder_append_text(&settings, count > 0 ? name : "");
    }
    text_builder_append_text(&settings, "]}");
    expect_build(work_folder, settings.text,
                 "refused a33.h:0 surface-too-large with it the surface holds more than 67108864 bytes\n");
    expect_file(work_folder, "out/reference/a0.md", "(missing)");
    text_builder_free(&settings);
    text_builder_free(&header);
}

static void settings_past_their_limit_are_refused(const char *work_folder) {
    text_builder settings = {0};
    text_builder_append_text(&settings, "{\"surface\": [\"a.h\"]}");
    text_builder_append_repeated(&settings, ' ', 1024 * 1024);
    write_file(work_folder, "a.h", "int a;\n");
    expect_build(work_folder, settings.text, "refused docs/tarn.json:0 settings-unreadable the file cannot be read\n");
    text_builder_free(&settings);
}

static void settings_are_not_trusted(const char *work_folder) {
    char *findings = build(work_folder);
    EXPECT_TEXT(findings, "refused docs/tarn.json:0 settings-unreadable the file cannot be read\n");
    free(findings);
    write_file(work_folder, "a.h", "int a;\n");
    write_file(work_folder, "include/a.h", "int a;\n");
    expect_build(work_folder, "{\n\"surface\": [\n", "refused docs/tarn.json:3 settings-unreadable it is not JSON\n");
    expect_build(work_folder, "{\"surface\": []}",
                 "refused docs/tarn.json:0 surface-missing \"surface\" is no list of files\n");
    expect_build(work_folder, "{\"surface\": [1]}",
                 "refused docs/tarn.json:0 surface-missing \"surface\" is no list of files\n");
    expect_build(work_folder, "{\"surface\": [\"../a.h\", \"/a.h\", \"C:/a.h\", \"b\\\\a.h\", \"x/./a.h\", \"a)b.h\"]}",
                 "refused docs/tarn.json:0 surface-path surface[0] is no plain path from the repo's root\n"
                 "refused docs/tarn.json:0 surface-path surface[1] is no plain path from the repo's root\n"
                 "refused docs/tarn.json:0 surface-path surface[2] is no plain path from the repo's root\n"
                 "refused docs/tarn.json:0 surface-path surface[3] is no plain path from the repo's root\n"
                 "refused docs/tarn.json:0 surface-path surface[4] is no plain path from the repo's root\n"
                 "refused docs/tarn.json:0 surface-path surface[5] is no plain path from the repo's root\n");
    expect_build(work_folder, "{\"surface\": [\"a.h\", \"include/a.h\"]}",
                 "refused docs/tarn.json:0 surface-path surface[1] makes the same page as a.h\n");
    expect_build(work_folder, "{\"surface\": [\"a.ts\", \"gone.h\"]}",
                 "refused docs/tarn.json:0 surface-path a.ts is no C header, the one language read so far\n");
    expect_build(work_folder, "{\"surface\": [\"gone.h\", \"A.h\"]}",
                 "refused gone.h:0 surface-missing the file is not there, or a link leads to it\n"
                 "refused A.h:0 surface-missing the file is not there, or a link leads to it\n");
}

/** One of each kind of text the reader does not show; the list below has a line for every one, and no other. */
static void nothing_is_left_out_in_silence(const char *work_folder) {
    (void)work_folder;
    expect_outline("#include <stdint.h>\n#pragma once\n_Static_assert(1, \"a\");\nPOND_BEGIN\n\n"
                   "/** Of a call. */\nPOND_DECLARE(frog);\nint old PARAMS((int a));\nstruct far_away;\nstruct here;\n"
                   "struct here { int a; POND_FIELD(b); int PARAMS((c)); };\nenum { A, LIST(X) };\n"
                   "struct { int lost; };\n#undef A\n/** Of nothing. */\n#include \"b.h\"\n"
                   "/** Replaced. */\n/** Of c. */\nint c(int d /**< Of d. */);\n/**< Of c again. */\n"
                   "#define E /** Inside. */ 1\n#if 0\nint dead;\n#endif\n"
                   "#ifdef __cplusplus\nclass f;\n#define G 1\n#endif\n"
                   "static int h(void) { /** In a body. */ return 1; }\nint (*)(int);\n/** At the end. */\n",
                   "S here(){a}\nE enum(){A}\nF c(d)\nC E()\nF h()\n"
                   "? POND_BEGIN\n? /** Of a call. */\n? POND_DECLARE(frog);\n? int old PARAMS((int a));\n"
                   "? struct far_away;\n? POND_FIELD(b);\n? int PARAMS((c));\n? LIST(X)\n? struct { int lost; };\n"
                   "? #undef A\n? /** Of nothing. */\n? /** Replaced. */\n? /**< Of d. */\n? /**< Of c again. */\n"
                   "? /** Inside. */\n? #if 0\n? class f;\n? #define G 1\n? int (*)(int);\n? /** At the end. */\n");
}

static source_text text_of(const char *text) {
    source_text result;
    result.start = text;
    result.length = strlen(text);
    result.line = 1;
    return result;
}

static void write_plain_code(const source_text *declaration, int is_part, text_builder *out) {
    (void)is_part;
    append_slice(out, declaration);
}

/** A trait as another reader would hand it over: a method, a value of its own and a condition that is no `#if`. */
static void another_language_fits_the_model(const char *work_folder) {
    static source_text parameters[2];
    static reference_entry parts[2];
    static reference_condition condition;
    static reference_declaration declaration;
    static reference_file file;
    reference_names names;
    report out;
    char *text;
    (void)work_folder;
    parameters[0] = text_of("self");
    parameters[1] = text_of("water");
    condition.opening = text_of("#[cfg(feature = \"rain\")]");
    condition.previous = REFERENCE_NONE;
    condition.outer = REFERENCE_NONE;
    parts[0].name = text_of("fill");
    parts[0].declaration = text_of("fn fill(&mut self, water: u32) -> bool");
    parts[0].comment = text_of("/// Fills it.\n/// @param self the pond\n/// @param water how much\n/// @return whether it fits");
    parts[0].parameters = parameters;
    parts[0].parameter_count = 2;
    parts[1].name = text_of("DEPTH");
    parts[1].declaration = text_of("const DEPTH: u32");
    parts[1].condition = REFERENCE_NONE;
    declaration.kind = REFERENCE_RECORD;
    declaration.entry.name = text_of("Pond");
    declaration.entry.declaration = text_of("pub trait Pond { ... }");
    declaration.entry.comment = text_of("/// Holds water.");
    declaration.parts = parts;
    declaration.part_count = 2;
    declaration.next = REFERENCE_NONE;
    declaration.is_first = 1;
    file.path = "src/pond.rs";
    file.language = "rust";
    file.write_code = write_plain_code;
    file.declarations = &declaration;
    file.declaration_count = 1;
    file.conditions = &condition;
    file.condition_count = 1;
    report_init(&out);
    reference_names_collect(&file, 1, &names);
    text = reference_write_page(&file, 0, &names, &out);
    EXPECT_TEXT(text, "# src/pond.rs\n\nMade from `src/pond.rs` and the comments in it.\n\n"
                      "## Overview\n\n**Types**\n\n- [`Pond`](#Pond): Holds water.\n\n<a id=\"Pond\"></a>\n\n## `Pond`\n\n"
                      "```rust\n#[cfg(feature = \"rain\")]\npub trait Pond { ... }\n```\n\nHolds water.\n\n"
                      "**Members**\n\n- <a id=\"Pond.fill\"></a>`fn fill(&mut self, water: u32) -> bool`: Fills it.\n\n"
                      "  **Parameters**\n\n  - `self`: the pond\n  - `water`: how much\n\n"
                      "  **Returns:** whether it fits\n");
    free(text);
    reference_check(&file, &out);
    text = report_format(&out);
    EXPECT_TEXT(text, "warned src/pond.rs:1 part-without-comment DEPTH of Pond has no comment\n");
    free(text);
    reference_names_free(&names);
    report_free(&out);
}

static const test_case cases[] = {
    {"every-kind-in-the-headers-order", every_kind_in_the_headers_order},
    {"declarators-as-c-writes-them", declarators_as_c_writes_them},
    {"only-the-guard-is-taken-for-one", only_the_guard_is_taken_for_one},
    {"structs-inside-structs", structs_inside_structs},
    {"names-only-a-macro-makes-are-not-shown", names_only_a_macro_makes_are_not_shown},
    {"conditions-are-shown-and-never-decided", conditions_are_shown_and_never_decided},
    {"every-form-of-an-item-stands-in-one-block", every_form_of_an_item_stands_in_one_block},
    {"the-overview-lists-every-item-in-its-group", the_overview_lists_every_item_in_its_group},
    {"the-overview-keeps-one-line-for-each-item", the_overview_keeps_one_line_for_each_item},
    {"a-labelled-line-after-the-result-stands-alone", a_labelled_line_after_the_result_stands_alone},
    {"two-readings-that-fit-are-not-shown", two_readings_that_fit_are_not_shown},
    {"one-reading-that-fits-is-shown", one_reading_that_fits_is_shown},
    {"the-two-shapes-that-are-read-wrong", the_two_shapes_that_are_read_wrong},
    {"a-page-is-exact", a_page_is_exact},
    {"the-check-refuses-each-fault-at-its-line", the_check_refuses_each_fault_at_its_line},
    {"one-comment-serves-every-declaration-of-a-name", one_comment_serves_every_declaration_of_a_name},
    {"a-trailing-comment-belongs-to-what-stands-before", a_trailing_comment_belongs_to_what_stands_before},
    {"a-trailing-comment-belongs-to-the-last-name-at-its-depth",
     a_trailing_comment_belongs_to_the_last_name_at_its_depth},
    {"no-comment-crosses-a-line-of-the-preprocessor", no_comment_crosses_a_line_of_the_preprocessor},
    {"a-comment-that-says-nothing-is-none", a_comment_that_says_nothing_is_none},
    {"broken-headers-are-refused-with-their-place", broken_headers_are_refused_with_their_place},
    {"one-unreadable-declaration-leaves-the-others", one_unreadable_declaration_leaves_the_others},
    {"limits-refuse-what-is-past-them", limits_refuse_what_is_past_them},
    {"a-page-past-its-limit-is-refused", a_page_past_its_limit_is_refused},
    {"hostile-headers-stay-within-their-steps", hostile_headers_stay_within_their_steps},
    {"what-takes-too-many-steps-is-refused-at-its-place", what_takes_too_many_steps_is_refused_at_its_place},
    {"a-surface-has-limits-as-a-whole", a_surface_has_limits_as_a_whole},
    {"names-in-a-comment-become-links", names_in_a_comment_become_links},
    {"comments-keep-their-blocks", comments_keep_their_blocks},
    {"comments-open-nothing-of-their-own", comments_open_nothing_of_their_own},
    {"code-spans-hold-any-backticks", code_spans_hold_any_backticks},
    {"words-are-split-outside-code", words_are_split_outside_code},
    {"marks-of-code-become-code", marks_of_code_become_code},
    {"a-comment-is-parsed-once-for-its-names", a_comment_is_parsed_once_for_its_names},
    {"findings-after-code-keep-their-line", findings_after_code_keep_their_line},
    {"bytes-that-are-not-utf8-cost-one-comment", bytes_that_are_not_utf8_cost_one_comment},
    {"marks-that-mislead-a-reader-are-spaces", marks_that_mislead_a_reader_are_spaces},
    {"rare-shapes-are-read-as-c-reads-them", rare_shapes_are_read_as_c_reads_them},
    {"rare-comments-keep-their-meaning", rare_comments_keep_their_meaning},
    {"a-link-prefers-the-page-it-stands-on", a_link_prefers_the_page_it_stands_on},
    {"pages-have-steady-addresses", pages_have_steady_addresses},
    {"a-surface-is-written-with-links-between-its-pages", a_surface_is_written_with_links_between_its_pages},
    {"line-ends-do-not-change-a-page", line_ends_do_not_change_a_page},
    {"a-broken-header-writes-nothing", a_broken_header_writes_nothing},
    {"no-link-is-read-through", no_link_is_read_through},
    {"settings-behind-a-link-are-not-read", settings_behind_a_link_are_not_read},
    {"nothing-is-written-through-a-link", nothing_is_written_through_a_link},
    {"a-page-replaces-the-one-of-before", a_page_replaces_the_one_of_before},
    {"two-files-never-make-one-page", two_files_never_make_one_page},
    {"settings-past-their-limit-are-refused", settings_past_their_limit_are_refused},
    {"settings-are-not-trusted", settings_are_not_trusted},
    {"nothing-is-left-out-in-silence", nothing_is_left_out_in_silence},
    {"another-language-fits-the-model", another_language_fits_the_model},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
