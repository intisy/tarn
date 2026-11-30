#include "test_git.h"

#include "directory.h"
#include "memory.h"
#include "path.h"
#include "process.h"
#include "test_assert.h"

#include <stdarg.h>
#include <stdlib.h>

#define MAX_GIT_ARGUMENTS 16

char *git_in(const char *folder, ...) {
    const char *arguments[MAX_GIT_ARGUMENTS] = {"git", "-C", folder};
    size_t count = 3;
    process_output output;
    char *line = NULL;
    va_list list;
    va_start(list, folder);
    while (count < MAX_GIT_ARGUMENTS - 1 && (arguments[count] = va_arg(list, const char *)) != NULL) {
        count++;
    }
    va_end(list);
    arguments[count] = NULL;
    if (process_run(arguments, NULL, &output) != 0) {
        fprintf(stderr, "git %s %s failed in %s\n", arguments[3], count > 4 ? arguments[4] : "", folder);
        test_failures++;
    } else {
        line = memory_copy_bytes(output.data, strcspn(output.data, "\r\n"));
    }
    process_output_free(&output);
    return line;
}

void run_git(const char *folder, const char *first, const char *second, const char *third, const char *fourth) {
    free(git_in(folder, first, second, third, fourth, NULL));
}

void write_file(const char *folder, const char *relative, const char *content) {
    char *path = path_join(folder, relative);
    char *parent = path_parent(path);
    directory_make_all(parent);
    EXPECT_TRUE(directory_replace_file(path, content, strlen(content)) == 0);
    free(parent);
    free(path);
}

void commit_file(const char *folder, const char *relative, const char *content, const char *message) {
    write_file(folder, relative, content);
    run_git(folder, "add", "-A", NULL, NULL);
    run_git(folder, "commit", "-q", "-m", message);
}
