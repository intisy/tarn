#ifndef TARN_CURL_RUN_H
#define TARN_CURL_RUN_H

/** What a host answered: the HTTP status and the body. */
typedef struct {
    int status;
    char *body;
} curl_answer;

#define CURL_RUN_MISSING (-2)

/**
 * GETs url through the system `curl`, the headers and the token, when there is one, handed to it as a configuration
 * on standard input (`curl --config -`), so the token is in no argument list and no file. accept is the Accept
 * header. Returns 0 with answer filled whatever the status, CURL_RUN_MISSING when curl could not be started, or -1
 * when it failed to reach the host.
 */
int curl_run_get(const char *url, const char *token, const char *accept, curl_answer *answer);
void curl_answer_free(curl_answer *answer);

#endif
