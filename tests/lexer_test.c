#include "lexer.h"
#include "memory.h"
#include "test_assert.h"

#include <stdlib.h>

/** Every token as `<kind letter>:<text>@<line>`, separated by spaces: I identifier, S string, W word, N number, P punctuation. */
static char *tokens_of(const char *text, lexer_syntax syntax) {
    static const char letters[] = "?ISWNP";
    tarn_lexer lexer;
    lexer_token token;
    char *joined = memory_copy_string("");
    lexer_init(&lexer, text, strlen(text), syntax);
    for (token = lexer_next(&lexer); token.kind != TOKEN_END; token = lexer_next(&lexer)) {
        char head[32];
        size_t used = strlen(joined);
        snprintf(head, sizeof head, "%s%c:", used > 0 ? " " : "", letters[token.kind]);
        joined = memory_resize(joined, used + strlen(head) + token.length + 32);
        strcat(joined, head);
        strncat(joined, token.start, token.length);
        snprintf(joined + strlen(joined), 32, "@%zu", token.line);
    }
    return joined;
}

static void expect_tokens(const char *text, lexer_syntax syntax, const char *expected) {
    char *actual = tokens_of(text, syntax);
    EXPECT_TEXT(actual, expected);
    free(actual);
}

static void c_comments_and_strings(const char *work_folder) {
    (void)work_folder;
    expect_tokens("int x = f(\"a \\\" b\", 'c'); // g()\n/* h(\n */ k_2(0x1F);", LEXER_C,
                  "I:int@1 I:x@1 P:=@1 I:f@1 P:(@1 S:a \\\" b@1 P:,@1 S:c@1 P:)@1 P:;@1 I:k_2@3 P:(@3 N:0x1F@3 "
                  "P:)@3 P:;@3");
}

static void shell_comments_and_quotes(const char *work_folder) {
    (void)work_folder;
    expect_tokens("echo \"$HOME/x\" 'y z' # tail\ncount=$#\nrm -f a#b\n", LEXER_SHELL,
                  "I:echo@1 S:$HOME/x@1 S:y z@1 I:count@2 P:=@2 P:$@2 P:#@2 I:rm@3 P:-@3 I:f@3 I:a@3 P:#@3 I:b@3");
}

static void cmake_arguments_brackets_and_comments(const char *work_folder) {
    (void)work_folder;
    expect_tokens("# a comment(\nfile(WRITE ${OUT}/x.txt \"a;b\") #[[ block\ncomment ]]\nset(V [=[raw ]] text]=])\n",
                  LEXER_CMAKE,
                  "I:file@2 P:(@2 I:WRITE@2 W:${OUT}/x.txt@2 S:a;b@2 P:)@2 I:set@4 P:(@4 I:V@4 S:raw ]] text@4 P:)@4");
}

static void crlf_and_bom_count_lines_as_lf(const char *work_folder) {
    (void)work_folder;
    expect_tokens("\xef\xbb\xbf" "a(\r\nb)\r\n\r\nc", LEXER_CMAKE, "I:a@1 P:(@1 I:b@2 P:)@2 I:c@4");
    expect_tokens("a(\nb)\n\nc", LEXER_CMAKE, "I:a@1 P:(@1 I:b@2 P:)@2 I:c@4");
}

static const test_case cases[] = {
    {"c-comments-and-strings", c_comments_and_strings},
    {"shell-comments-and-quotes", shell_comments_and_quotes},
    {"cmake-arguments-brackets-and-comments", cmake_arguments_brackets_and_comments},
    {"crlf-and-bom-count-lines-as-lf", crlf_and_bom_count_lines_as_lf},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
