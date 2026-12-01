#include "curl_run.h"

#include "memory.h"
#include "process.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** curl's exit code when an answer is larger than `--max-filesize` allows. */
#define CURL_FILE_TOO_LARGE 63

static void append(char **text, size_t *length, const char *part) {
    size_t added = strlen(part);
    *text = memory_resize(*text, *length + added + 1);
    memcpy(*text + *length, part, added + 1);
    *length += added;
}

int curl_run_token_is_valid(const char *token) {
    return token == NULL || strpbrk(token, "\r\n") == NULL;
}

/** Appends text inside a quoted value of curl's configuration, where a backslash escapes the next character. */
static void append_quoted(char **text, size_t *length, const char *value) {
    char escaped[3] = {'\\', '\0', '\0'};
    char plain[2] = {'\0', '\0'};
    for (; *value != '\0'; value++) {
        if (*value == '\\' || *value == '"') {
            escaped[1] = *value;
            append(text, length, escaped);
        } else {
            plain[0] = *value;
            append(text, length, plain);
        }
    }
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
        append_quoted(&text, length, token);
        append(&text, length, "\"\n");
    }
    return text;
}

int curl_run_get(const char *url, const char *token, const char *accept, curl_answer *answer) {
    char limit[32];
    const char *arguments[] = {"curl", "-sS", "-g", "--max-filesize", limit, "--config", "-", "-w", "\\n%{http_code}",
                               url, NULL};
    process_output output;
    size_t length;
    char *input;
    int exit_code;
    char *last_line;
    answer->status = 0;
    answer->body = NULL;
    if (!curl_run_token_is_valid(token)) {
        return -1;
    }
    snprintf(limit, sizeof limit, "%d", CURL_RUN_MAX_BYTES);
    input = configuration(token, accept, &length);
    exit_code = process_run_with_input(arguments, input, length, &output);
    memset(input, 0, length);
    free(input);
    if (exit_code == PROCESS_NOT_STARTED) {
        return CURL_RUN_MISSING;
    }
    if (exit_code == CURL_FILE_TOO_LARGE || output.length > (size_t)CURL_RUN_MAX_BYTES + 16) {
        process_output_free(&output);
        return CURL_RUN_TOO_LARGE;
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
