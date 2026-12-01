#include "git_log.h"

#include "memory.h"
#include "process.h"

#include <stdlib.h>
#include <string.h>

char *git_root_commit(const char *checkout) {
    const char *arguments[] = {"git", "-C", checkout, "rev-list", "--max-parents=0", "HEAD", NULL};
    process_output output;
    char *least = NULL;
    char *line;
    char *next;
    if (process_run(arguments, NULL, &output) != 0) {
        process_output_free(&output);
        return NULL;
    }
    for (line = output.data; *line != '\0'; line = next) {
        size_t length = strcspn(line, "\r\n");
        next = line + length + strspn(line + length, "\r\n");
        if (length > 0 && (least == NULL || strncmp(line, least, length) < 0)) {
            free(least);
            least = memory_copy_bytes(line, length);
        }
    }
    process_output_free(&output);
    return least;
}

long git_commits_ahead(const char *checkout, const char *ahead, const char *behind) {
    char *range = memory_allocate(strlen(ahead) + strlen(behind) + 3);
    const char *arguments[] = {"git", "-C", checkout, "rev-list", "--count", NULL, NULL};
    process_output output;
    long count = -1;
    strcpy(range, behind);
    strcat(range, "..");
    strcat(range, ahead);
    arguments[5] = range;
    if (process_run(arguments, NULL, &output) == 0) {
        count = strtol(output.data, NULL, 10);
    }
    process_output_free(&output);
    free(range);
    return count;
}

int git_fetch(const char *checkout) {
    const char *arguments[] = {"git", "-C", checkout, "fetch", "--quiet", "--all", NULL};
    process_output output;
    int result = process_run(arguments, NULL, &output);
    process_output_free(&output);
    return result == 0 ? 0 : -1;
}

int git_is_dirty(const char *checkout) {
    const char *arguments[] = {"git", "-C", checkout, "status", "--porcelain", "--untracked-files=no", NULL};
    process_output output;
    int dirty = -1;
    if (process_run(arguments, NULL, &output) == 0) {
        dirty = output.length > 0;
    }
    process_output_free(&output);
    return dirty;
}
