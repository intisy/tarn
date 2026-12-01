#include "hosts.h"

#include "cJSON.h"
#include "curl_run.h"
#include "memory.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE_SIZE 100
#define MAX_PAGES 100

static const char json_accept[] = "application/vnd.github+json";

#define MAX_NAME_LENGTH 100

static int is_unreserved(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == '-' || character == '_' || character == '~' ||
           character == '.';
}

/** text as one URL path segment: every byte but an unreserved one percent-encoded, and `.` too when it is all dots. */
static char *encoded_segment(const char *text) {
    static const char hex[] = "0123456789ABCDEF";
    char *encoded = memory_allocate(3 * strlen(text) + 1);
    char *at = encoded;
    int only_dots = strspn(text, ".") == strlen(text);
    for (; *text != '\0'; text++) {
        unsigned char byte = (unsigned char)*text;
        if (is_unreserved(*text) && !(only_dots && byte == '.')) {
            *at++ = *text;
        } else {
            *at++ = '%';
            *at++ = hex[byte >> 4];
            *at++ = hex[byte & 15];
        }
    }
    *at = '\0';
    return encoded;
}

static char *page_url(const char *base, const char *account, int page) {
    char *segment = encoded_segment(account);
    char *url = memory_allocate(strlen(segment) + 128);
    sprintf(url, "https://api.github.com/%s/%s/repos?type=all&per_page=%d&page=%d", base, segment, PAGE_SIZE, page);
    free(segment);
    return url;
}

/** Whether name is one GitHub gives a repo: 1 to 100 letters, digits, `-`, `_` and `.`, and not `.` or `..`. */
static int is_repo_name(const char *name) {
    size_t length = strlen(name);
    size_t index;
    if (length == 0 || length > MAX_NAME_LENGTH || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        return 0;
    }
    for (index = 0; index < length; index++) {
        if (!is_unreserved(name[index]) || name[index] == '~') {
            return 0;
        }
    }
    return 1;
}

void hosts_strip_controls(char *text) {
    unsigned char *from = (unsigned char *)text;
    unsigned char *to = (unsigned char *)text;
    while (*from != '\0') {
        if (*from < 0x20 || *from == 0x7f) {
            from++;
        } else if (from[0] == 0xc2 && from[1] >= 0x80 && from[1] <= 0x9f) {
            from += 2;
        } else {
            *to++ = *from++;
        }
    }
    *to = '\0';
}

static char *text_member(const cJSON *object, const char *name) {
    const cJSON *member = cJSON_GetObjectItemCaseSensitive(object, name);
    char *text = memory_copy_string(cJSON_IsString(member) ? member->valuestring : "");
    hosts_strip_controls(text);
    return text;
}

/** Adds the repos of one page; returns how many the page held, or -1 when it was no JSON array. */
static int add_page(const char *body, host_listing *listing) {
    cJSON *page = cJSON_Parse(body);
    const cJSON *entry;
    int count = 0;
    if (!cJSON_IsArray(page)) {
        cJSON_Delete(page);
        return -1;
    }
    cJSON_ArrayForEach(entry, page) {
        host_repo *repo;
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(entry, "name");
        if (!cJSON_IsObject(entry)) {
            continue;
        }
        count++;
        if (!cJSON_IsString(name) || !is_repo_name(name->valuestring)) {
            listing->names_refused++;
            continue;
        }
        listing->items = memory_resize(listing->items, (listing->count + 1) * sizeof *listing->items);
        repo = &listing->items[listing->count++];
        repo->name = memory_copy_string(name->valuestring);
        repo->default_branch = text_member(entry, "default_branch");
        repo->private_repo = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(entry, "private"));
        repo->archived = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(entry, "archived"));
    }
    cJSON_Delete(page);
    return count;
}

/** Lists every page under one base (`orgs` or `users`); returns 0, HOSTS_CURL_MISSING, or -1 with the status. */
static int list_pages(const char *base, const char *account, const char *token, host_listing *listing) {
    int page;
    for (page = 1; page <= MAX_PAGES; page++) {
        char *url = page_url(base, account, page);
        curl_answer answer;
        int run = curl_run_get(url, token, json_accept, &answer);
        int added;
        free(url);
        if (run == CURL_RUN_MISSING) {
            return HOSTS_CURL_MISSING;
        }
        if (run == CURL_RUN_TOO_LARGE) {
            listing->refused_reason = "an answer over the size limit";
            return -1;
        }
        if (run != 0 || answer.status != 200) {
            listing->refused_status = answer.status;
            if (run == 0 && answer.rate_limited) {
                listing->refused_reason = "rate-limited";
            }
            curl_answer_free(&answer);
            return -1;
        }
        added = add_page(answer.body, listing);
        curl_answer_free(&answer);
        if (added < 0) {
            listing->refused_status = 200;
            return -1;
        }
        if (added < PAGE_SIZE) {
            return 0;
        }
    }
    return 0;
}

void hosts_listing_free(host_listing *listing) {
    size_t index;
    for (index = 0; index < listing->count; index++) {
        free(listing->items[index].name);
        free(listing->items[index].default_branch);
    }
    free(listing->items);
    listing->items = NULL;
    listing->count = 0;
}

int hosts_github_list(const char *account, const char *token, host_listing *listing) {
    int result;
    listing->items = NULL;
    listing->count = 0;
    listing->refused_status = 0;
    listing->refused_reason = NULL;
    listing->names_refused = 0;
    if (token == NULL) {
        return list_pages("users", account, NULL, listing);
    }
    result = list_pages("orgs", account, token, listing);
    if (result == -1 && listing->refused_status == 404) {
        hosts_listing_free(listing);
        listing->refused_status = 0;
        listing->names_refused = 0;
        result = list_pages("users", account, token, listing);
    }
    return result;
}

int hosts_github_file(const char *account, const char *name, const char *path, const char *token, char **content,
                      int *status) {
    char *account_segment = encoded_segment(account);
    char *name_segment = encoded_segment(name);
    char *url = memory_allocate(strlen(account_segment) + strlen(name_segment) + strlen(path) + 64);
    curl_answer answer;
    int run;
    int result;
    *content = NULL;
    sprintf(url, "https://api.github.com/repos/%s/%s/contents/%s", account_segment, name_segment, path);
    free(account_segment);
    free(name_segment);
    run = curl_run_get(url, token, "application/vnd.github.raw", &answer);
    *status = answer.status;
    if (run == CURL_RUN_MISSING) {
        result = HOSTS_CURL_MISSING;
    } else if (run == 0 && answer.status == 200) {
        *content = answer.body;
        answer.body = NULL;
        result = HOSTS_FILE_READ;
    } else if (run == 0 && answer.rate_limited) {
        result = HOSTS_FILE_RATE_LIMITED;
    } else if (run == 0 && answer.status >= 400 && answer.status < 500) {
        result = HOSTS_FILE_ABSENT;
    } else {
        result = -1;
    }
    curl_answer_free(&answer);
    free(url);
    return result;
}
