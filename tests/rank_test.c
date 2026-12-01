#include "rank.h"
#include "string_list.h"
#include "test_assert.h"

/** Whether the asked words, space-separated and lower case as ask splits them, match the FAQ question. */
static int matches(const char *asked, const char *question) {
    string_list words;
    const char *at = asked;
    int matched;
    string_list_init(&words);
    while (*at != '\0') {
        size_t length = strcspn(at, " ");
        char word[64];
        memcpy(word, at, length);
        word[length] = '\0';
        string_list_push(&words, word);
        at += length;
        while (*at == ' ') {
            at++;
        }
    }
    matched = tarn_rank_faq_matches(&words, question);
    string_list_free(&words);
    return matched;
}

static void faq_matches_at_sixty_percent(const char *work_folder) {
    (void)work_folder;
    EXPECT_TRUE(matches("how does the engine keep time", "How does the engine keep time without a clock?"));
}

static void faq_needs_sixty_percent(const char *work_folder) {
    (void)work_folder;
    EXPECT_TRUE(!matches("engine keep", "How does the engine keep time without a clock?"));
}

static void faq_needs_two_words(const char *work_folder) {
    (void)work_folder;
    EXPECT_TRUE(!matches("why clocks", "Why clocks?"));
}

static void faq_reads_a_plural_as_its_singular(const char *work_folder) {
    (void)work_folder;
    EXPECT_TRUE(matches("how is a clock read", "How are clocks read?"));
}

static void faq_does_not_pair_use_with_user(const char *work_folder) {
    (void)work_folder;
    EXPECT_TRUE(!matches("why use the cache", "Who is the user of the cache?"));
}

static const test_case cases[] = {
    {"faq-matches-at-sixty-percent", faq_matches_at_sixty_percent},
    {"faq-needs-sixty-percent", faq_needs_sixty_percent},
    {"faq-needs-two-words", faq_needs_two_words},
    {"faq-reads-a-plural-as-its-singular", faq_reads_a_plural_as_its_singular},
    {"faq-does-not-pair-use-with-user", faq_does_not_pair_use_with_user},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
