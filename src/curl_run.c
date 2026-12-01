#include "curl_run.h"

#include "memory.h"
#include "process.h"

#include <stdlib.h>
#include <string.h>

static void append(char **text, size_t *length, const char *part) {
    size_t added = strlen(part);
    *text = memory_resize(*text, *length + added + 1);
    memcpy(*text + *length, part, added + 1);
    *length += added;
}

/** The configuration curl reads from standard input: one `header = "..."` line per header. */
static char *configuration(const char *token, const char *accept, size_t *length) {
    char *text = NULL;
    *length = 0;
    append(&text, length, "header = \"Accept: ");
    append(&text, length, accept);
    append(&text, length, "\"\nheader = \"X-GitHub-Api-Version: 2022-11-28\"\n");
    if (token != NULL) {
        append(&text, length, "header = \"Authorization: Bearer ");
        append(&text, length, token);
        append(&text, length, "\"\n");
    }
    return text;
}

int curl_run_get(const char *url, const char *token, const char *accept, curl_answer *answer) {
    const char *arguments[] = {"curl", "-sS", "--config", "-", "-w", "\\n%{http_code}", url, NULL};
    process_output output;
    size_t length;
    char *input = configuration(token, accept, &length);
    int exit_code = process_run_with_input(arguments, input, length, &output);
    char *last_line;
    memset(input, 0, length);
    free(input);
    answer->status = 0;
    answer->body = NULL;
    if (exit_code == PROCESS_NOT_STARTED) {
        return CURL_RUN_MISSING;
    }
    last_line = strrchr(output.data, '\n');
    if (exit_code != 0 || last_line == NULL) {
        process_output_free(&output);
        return -1;
    }
    answer->status = atoi(last_line + 1);
    *last_line = '\0';
    answer->body = output.data;
    return 0;
}

void curl_answer_free(curl_answer *answer) {
    free(answer->body);
    answer->body = NULL;
}
