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

static char *page_url(const char *base, const char *account, int page) {
    char *url = memory_allocate(strlen(account) + 128);
    sprintf(url, "https://api.github.com/%s/%s/repos?type=all&per_page=%d&page=%d", base, account, PAGE_SIZE, page);
    return url;
}

static char *text_member(const cJSON *object, const char *name) {
    const cJSON *member = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsString(member) ? memory_copy_string(member->valuestring) : memory_copy_string("");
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
        if (!cJSON_IsObject(entry)) {
            continue;
        }
        listing->items = memory_resize(listing->items, (listing->count + 1) * sizeof *listing->items);
        repo = &listing->items[listing->count++];
        repo->name = text_member(entry, "name");
        repo->default_branch = text_member(entry, "default_branch");
        repo->private_repo = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(entry, "private"));
        repo->archived = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(entry, "archived"));
        count++;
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
        if (run != 0 || answer.status != 200) {
            listing->refused_status = answer.status;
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
    if (token == NULL) {
        return list_pages("users", account, NULL, listing);
    }
    result = list_pages("orgs", account, token, listing);
    if (result == -1 && listing->refused_status == 404) {
        hosts_listing_free(listing);
        listing->refused_status = 0;
        result = list_pages("users", account, token, listing);
    }
    return result;
}

char *hosts_github_file(const char *account, const char *name, const char *path, const char *token) {
    char *url = memory_allocate(strlen(account) + strlen(name) + strlen(path) + 64);
    curl_answer answer;
    char *content = NULL;
    sprintf(url, "https://api.github.com/repos/%s/%s/contents/%s", account, name, path);
    if (curl_run_get(url, token, "application/vnd.github.raw", &answer) == 0 && answer.status == 200) {
        content = answer.body;
        answer.body = NULL;
    }
    curl_answer_free(&answer);
    free(url);
    return content;
}
