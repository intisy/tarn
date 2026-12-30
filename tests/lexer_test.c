#include "lexer.h"
#include "memory.h"
#include "test_assert.h"

#include <stdlib.h>

/** Every token as `<kind letter>:<text>@<line>`, separated by spaces: I identifier, S string, W word, N number, P
 * punctuation, C comment, D directive. */
static char *tokens_of(const char *text, lexer_syntax syntax) {
    static const char letters[] = "?ISWNPCD";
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

static void template_literal_is_one_string(const char *work_folder) {
    (void)work_folder;
    expect_tokens("f(`a ${g(`b ${h}`)} c`, d)", LEXER_SCRIPT, "I:f@1 P:(@1 S:a ${g(`b ${h}`)} c@1 P:,@1 I:d@1 P:)@1");
}

static void jsx_text_is_skipped(const char *work_folder) {
    (void)work_folder;
    expect_tokens("x = <a b=\"c\">t {y} <i/>u</a>;\nz = q < r;", LEXER_JSX,
                  "I:x@1 P:=@1 P:<@1 I:a@1 I:b@1 P:=@1 S:c@1 P:>@1 P:{@1 I:y@1 P:}@1 P:<@1 I:i@1 P:>@1 I:a@1 P:;@1 "
                  "I:z@2 P:=@2 I:q@2 P:<@2 I:r@2 P:;@2");
}

static void shell_heredoc_is_skipped(const char *work_folder) {
    (void)work_folder;
    expect_tokens("cat <<-EOF\n\tbody words\n\tEOF\nnext\n", LEXER_SHELL, "I:cat@1 P:<<@1 I:next@4");
}

static void triple_quotes_run_over_lines(const char *work_folder) {
    (void)work_folder;
    expect_tokens("s = \"\"\"\nx \"y\"\n\"\"\"; t", LEXER_TRIPLE_QUOTED, "I:s@1 P:=@1 S:\nx \"y\"\n@1 P:;@3 I:t@3");
}

static void declarations_keep_comments_and_directives(const char *work_folder) {
    (void)work_folder;
    expect_tokens("a // b \n#define C(d) \\\r\n  # d \"/*\" /* e\n*/ f\r\n/**\n g */ x # y\n  #if h", LEXER_C_DECLARATIONS,
                  "I:a@1 C:// b@1 D:#define C(d) \\\r\n  # d \"/*\" /* e\n*/ f@2 C:/**\n g */@5 I:x@6 P:#@6 I:y@6 D:#if h@7");
}

static const test_case cases[] = {
    {"c-comments-and-strings", c_comments_and_strings},
    {"shell-comments-and-quotes", shell_comments_and_quotes},
    {"cmake-arguments-brackets-and-comments", cmake_arguments_brackets_and_comments},
    {"crlf-and-bom-count-lines-as-lf", crlf_and_bom_count_lines_as_lf},
    {"template-literal-is-one-string", template_literal_is_one_string},
    {"jsx-text-is-skipped", jsx_text_is_skipped},
    {"shell-heredoc-is-skipped", shell_heredoc_is_skipped},
    {"triple-quotes-run-over-lines", triple_quotes_run_over_lines},
    {"declarations-keep-comments-and-directives", declarations_keep_comments_and_directives},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
