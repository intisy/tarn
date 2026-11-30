#include "test_assert.h"

int test_failures = 0;

int test_run_named(const test_case *cases, size_t count, int argument_count, char **arguments) {
    size_t index;
    if (argument_count != 3) {
        fprintf(stderr, "usage: %s <case> <work folder>\n", arguments[0]);
        return 2;
    }
    for (index = 0; index < count; index++) {
        if (strcmp(cases[index].name, arguments[1]) == 0) {
            cases[index].run(arguments[2]);
            return test_failures == 0 ? 0 : 1;
        }
    }
    fprintf(stderr, "no case named %s\n", arguments[1]);
    return 2;
}
