/*
 * A stand-in for git that the staleness cases put alone on PATH, built as `git`: it appends its argument list to
 * TARN_STUB_GIT_LOG when that is set, answers nothing for a repo root ending in a separator, answers
 * `rev-parse --is-shallow-repository` with `true` only for a root ending in `source-doc-shallow`, and prints a fixed
 * author time per pathspec only when asked for `%at`.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *pathspec;
    const char *stamp;
} stamp_of;

static const stamp_of stamps[] = {
    {":(glob)*.c", "1700000000"},           {":(glob)docs/source/*", "1697408000"},
    {":(glob)src/*.c", "1700000000"},       {":(glob)docs/source/src/*", "1698272000"},
    {":(glob)lib/*.c", "1700000000"},       {":(glob)docs/source/lib/*", "1698790400"},
};

static void log_arguments(int argument_count, char **arguments) {
    const char *path = getenv("TARN_STUB_GIT_LOG");
    FILE *log = path != NULL && path[0] != '\0' ? fopen(path, "ab") : NULL;
    int index;
    if (log == NULL) {
        return;
    }
    for (index = 1; index < argument_count; index++) {
        fprintf(log, "%s%s", arguments[index], index + 1 < argument_count ? " " : "\n");
    }
    fclose(log);
}

static int ends_with(const char *text, const char *suffix) {
    size_t length = strlen(text);
    size_t suffix_length = strlen(suffix);
    return length >= suffix_length && strcmp(text + length - suffix_length, suffix) == 0;
}

int main(int argument_count, char **arguments) {
    const char *root = argument_count > 2 ? arguments[2] : "";
    const char *stamp = NULL;
    int author = 0;
    int index;
    size_t known;
    log_arguments(argument_count, arguments);
    if (root[0] == '\0' || ends_with(root, "/") || ends_with(root, "\\")) {
        return 0;
    }
    if (argument_count > 3 && strcmp(arguments[3], "rev-parse") == 0) {
        puts(ends_with(root, "source-doc-shallow") ? "true" : "false");
        return 0;
    }
    for (index = 1; index < argument_count; index++) {
        author |= strcmp(arguments[index], "--format=%at") == 0;
        for (known = 0; known < sizeof stamps / sizeof stamps[0]; known++) {
            if (strcmp(arguments[index], stamps[known].pathspec) == 0) {
                stamp = stamps[known].stamp;
            }
        }
    }
    if (author && stamp != NULL) {
        puts(stamp);
    }
    return 0;
}
