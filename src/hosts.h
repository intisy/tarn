#ifndef TARN_HOSTS_H
#define TARN_HOSTS_H

#include <stddef.h>

/** One repo of a host account as the host lists it. */
typedef struct {
    char *name;
    int private_repo;
    int archived;
    char *default_branch;
} host_repo;

typedef struct {
    host_repo *items;
    size_t count;
    /** The HTTP status that refused the listing, 0 when it succeeded. */
    int refused_status;
    /** Why the listing was refused when no status says it (`rate-limited` for a rate limit), or NULL. */
    const char *refused_reason;
    /** Entries the host listed under a name GitHub would never give a repo, left out. */
    size_t names_refused;
} host_listing;

#define HOSTS_CURL_MISSING (-2)

/**
 * Every repo of a GitHub account, page by page: with a token through the org listing, which includes the private
 * repos the token sees, and the user listing when the account is no org; without one through the public user listing.
 * Returns 0, HOSTS_CURL_MISSING, or -1 with refused_status set (or 0 when the host was not reached).
 */
int hosts_github_list(const char *account, const char *token, host_listing *listing);
void hosts_listing_free(host_listing *listing);

#define HOSTS_FILE_READ 0
#define HOSTS_FILE_ABSENT 1
#define HOSTS_FILE_RATE_LIMITED (-3)

/**
 * One file of a repo's default branch, raw, into content as a new string, a moved repo's redirect followed. Returns
 * HOSTS_FILE_READ; HOSTS_FILE_RATE_LIMITED when the host refuses for a rate limit, which says nothing about the file;
 * HOSTS_FILE_ABSENT when it answers any other 4xx, that it has none or will not give it; HOSTS_CURL_MISSING; or -1
 * with status set when it failed (a server error) or could not be reached.
 */
int hosts_github_file(const char *account, const char *name, const char *path, const char *token, char **content,
                      int *status);

/**
 * Removes every control character from text a host gave, C0, DEL and C1 alike, so printing it cannot move the
 * cursor or change the terminal.
 */
void hosts_strip_controls(char *text);

#endif
