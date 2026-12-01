#include "curl_run.h"

#include "memory.h"
#include "process.h"

#include "text.h"

#include <ctype.h>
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

/** Whether a header block holds the header name (lower case, colon included) with a value starting with value. */
static int has_header(const char *block, size_t length, const char *name, const char *value) {
    const char *line = block;
    const char *end = block + length;
    size_t name_length = strlen(name);
    while (line < end) {
        const char *next = memchr(line, '\n', (size_t)(end - line));
        size_t index;
        int matches = (size_t)(end - line) > name_length;
        for (index = 0; matches && index < name_length; index++) {
            matches = tolower((unsigned char)line[index]) == name[index];
        }
        if (matches) {
            const char *at = line + name_length;
            while (*at == ' ' || *at == '\t') {
                at++;
            }
            if (strncmp(at, value, strlen(value)) == 0) {
                return 1;
            }
        }
        line = next != NULL ? next + 1 : end;
    }
    return 0;
}

/**
 * The body after every header block `--include` wrote (one per response, so a `100 Continue` comes first), as a new
 * string, with rate_limited set when the last block holds a rate limit's headers. data is freed.
 */
static char *take_body(char *data, int *rate_limited) {
    char *at = data;
    char *body;
    *rate_limited = 0;
    while (strncmp(at, "HTTP/", 5) == 0) {
        char *crlf = strstr(at, "\r\n\r\n");
        char *lf = strstr(at, "\n\n");
        char *end = crlf != NULL && (lf == NULL || crlf < lf) ? crlf + 4 : lf != NULL ? lf + 2 : NULL;
        if (end == NULL) {
            break;
        }
        *rate_limited = has_header(at, (size_t)(end - at), "x-ratelimit-remaining:", "0") ||
                        has_header(at, (size_t)(end - at), "retry-after:", "");
        at = end;
    }
    body = memory_copy_string(at);
    free(data);
    return body;
}

int curl_run_get(const char *url, const char *token, const char *accept, curl_answer *answer) {
    char limit[32];
    const char *arguments[] = {"curl",     "-sS",           "-g", "--include", "--location", "--max-redirs", "3",
                               "--max-filesize", limit, "--config", "-",         "-w",
                               "\\n%{http_code}", url, NULL};
    process_output output;
    size_t length;
    char *input;
    int exit_code;
    char *last_line;
    answer->status = 0;
    answer->body = NULL;
    answer->rate_limited = 0;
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
    answer->body = take_body(output.data, &answer->rate_limited);
    answer->rate_limited = answer->status == 429 || (answer->status == 403 && answer->rate_limited);
    return 0;
}

void curl_answer_free(curl_answer *answer) {
    free(answer->body);
    answer->body = NULL;
}
