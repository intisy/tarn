#ifndef TARN_CURL_RUN_H
#define TARN_CURL_RUN_H

/** What a host answered: the HTTP status, the body, and whether its status and headers say it is rate-limited. */
typedef struct {
    int status;
    char *body;
    int rate_limited;
} curl_answer;

#define CURL_RUN_MISSING (-2)
#define CURL_RUN_TOO_LARGE (-3)
/** The largest answer tarn takes from a host; a page of a hundred repos is well under a megabyte. */
#define CURL_RUN_MAX_BYTES 8388608

/**
 * Whether token can be handed to curl: no token, or one without a line break, which would end its configuration line
 * and start another option.
 */
int curl_run_token_is_valid(const char *token);
/**
 * GETs url through the system `curl`, the headers and the token, when there is one, handed to it as a configuration
 * on standard input (`curl --config -`), so the token is in no argument list and no file; its quote and backslash are
 * escaped as that configuration's quoting asks. accept is the Accept header. A redirect, a moved repo's, is followed up to
 * three times, and curl sends the token to the same host only. The answer's headers are read
 * (`--include`) only to tell a rate limit, a 429 or a 403 carrying `x-ratelimit-remaining: 0` or `retry-after`, from
 * any other refusal. The URL is taken literally (`-g`), and an
 * answer over CURL_RUN_MAX_BYTES is refused by curl and again here. Returns 0 with answer filled whatever the status,
 * CURL_RUN_MISSING when curl could not be started, CURL_RUN_TOO_LARGE, or -1 when it failed to reach the host or the
 * token is not valid.
 */
int curl_run_get(const char *url, const char *token, const char *accept, curl_answer *answer);
void curl_answer_free(curl_answer *answer);

#endif
