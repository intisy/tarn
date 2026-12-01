#ifndef TARN_TEST_ASSERT_H
#define TARN_TEST_ASSERT_H

#include <stdio.h>
#include <string.h>

/** Each failed expectation prints where and what, and marks the case failed without stopping it. */
extern int test_failures;

#define EXPECT_TRUE(condition)                                                                                         \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            fprintf(stderr, "%s:%d: expected %s\n", __FILE__, __LINE__, #condition);                                   \
            test_failures++;                                                                                           \
        }                                                                                                              \
    } while (0)

#define EXPECT_TEXT(actual, expected)                                                                                  \
    do {                                                                                                               \
        const char *actual_text = (actual);                                                                            \
        const char *expected_text = (expected);                                                                        \
        if (actual_text == NULL || strcmp(actual_text, expected_text) != 0) {                                          \
            fprintf(stderr, "%s:%d: %s is \"%s\", expected \"%s\"\n", __FILE__, __LINE__, #actual,                    \
                    actual_text == NULL ? "(null)" : actual_text, expected_text);                                      \
            test_failures++;                                                                                           \
        }                                                                                                              \
    } while (0)

typedef struct {
    const char *name;
    void (*run)(const char *work_folder);
} test_case;

/** Runs the case named by arguments[1] with arguments[2] as its own empty work folder; exits 0 when it passed. */
int test_run_named(const test_case *cases, size_t count, int argument_count, char **arguments);

#endif
