#include "answer.h"
#include "command.h"
#include "curl_run.h"
#include "directory.h"
#include "hosts.h"
#include "memory.h"
#include "path.h"
#include "places.h"
#include "store.h"
#include "string_list.h"
#include "written.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char usage[] = "usage: tarn hosts [--account <account>] [--json] [--snapshot <file>]\n"
                            "Lists every GitHub account the local remotes name; TARN_TOKEN or GH_TOKEN adds private "
                            "repos and the purposes of repos not on disk. --snapshot writes the listed repos as the "
                            "repos snapshot tarn check reads.\n";

static const char host_name[] = "github.com";

typedef struct {
    const char *account;
    const char *snapshot_path;
    int json;
} hosts_command;

typedef struct {
    tarn_store *store;
    const char *token;
    int json;
    int printed;
    /** The accounts whose listing the host refused in this run, which no snapshot may be written without. */
    string_list refused;
} hosts_run;

static int parse_hosts_command(int argument_count, char **arguments, hosts_command *parsed) {
    int index;
    memset(parsed, 0, sizeof *parsed);
    for (index = 1; index < argument_count; index++) {
        if (strcmp(arguments[index], "--json") == 0) {
            parsed->json = 1;
        } else if (strcmp(arguments[index], "--account") == 0 && command_has_value(index, argument_count)) {
            parsed->account = arguments[++index];
        } else if (strcmp(arguments[index], "--snapshot") == 0 && command_has_value(index, argument_count)) {
            parsed->snapshot_path = arguments[++index];
        } else {
            return 0;
        }
    }
    return 1;
}

static sqlite3_stmt *prepare(tarn_store *store, const char *sql) {
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(tarn_store_database(store), sql, -1, &statement, NULL) != SQLITE_OK) {
        sqlite3_finalize(statement);
        return NULL;
    }
    return statement;
}

/** The accounts the local remotes on GitHub name, each once whatever its case; vendored repos name someone else's. */
static void local_accounts(tarn_store *store, const char *only, string_list *accounts) {
    sqlite3_stmt *query = prepare(store, "SELECT min(account) FROM repo WHERE host = ? AND account <> '' AND NOT "
                                         "vendored GROUP BY lower(account) ORDER BY lower(account)");
    string_list_init(accounts);
    if (query == NULL) {
        return;
    }
    sqlite3_bind_text(query, 1, host_name, -1, SQLITE_STATIC);
    while (sqlite3_step(query) == SQLITE_ROW) {
        const char *account = (const char *)sqlite3_column_text(query, 0);
        if (only == NULL || strcmp(account, only) == 0) {
            string_list_push(accounts, account);
        }
    }
    sqlite3_finalize(query);
    if (only != NULL && accounts->count == 0) {
        string_list_push(accounts, only);
    }
}

static int is_on_disk(tarn_store *store, const char *account, const char *name) {
    sqlite3_stmt *query = prepare(store, "SELECT 1 FROM repo WHERE host = ? AND lower(account) = lower(?) AND "
                                         "lower(remote_name) = lower(?) LIMIT 1");
    int found;
    if (query == NULL) {
        return 0;
    }
    sqlite3_bind_text(query, 1, host_name, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, account, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, name, -1, SQLITE_STATIC);
    found = sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    return found;
}

/** Why a file could not be read, as an account's status prints it after `refused: `. */
typedef struct {
    char text[64];
} file_refusal;

/**
 * Reads one file of a repo not on disk into content, NULL when the host has none. Returns 0, or -1 with refusal filled
 * when the host refused for any other reason: a rate limit says nothing about whether the file exists, so it is never
 * read as absent.
 */
static int remote_file(const hosts_run *run, const char *account, const char *name, const char *path, char **content,
                       file_refusal *refusal) {
    int status = 0;
    int read = hosts_github_file(account, name, path, run->token, content, &status);
    if (read == HOSTS_FILE_READ || read == HOSTS_FILE_ABSENT) {
        return 0;
    }
    if (read == HOSTS_FILE_RATE_LIMITED) {
        snprintf(refusal->text, sizeof refusal->text, "rate-limited");
    } else if (read == HOSTS_CURL_MISSING) {
        snprintf(refusal->text, sizeof refusal->text, "curl is missing");
    } else if (status > 0) {
        snprintf(refusal->text, sizeof refusal->text, "HTTP %d reading %s", status, path);
    } else {
        snprintf(refusal->text, sizeof refusal->text, "no answer reading %s", path);
    }
    return -1;
}

/** The version a version file read through the host declares, from a first line `tarn <n>`, or NULL. */
static int remote_version(const hosts_run *run, const char *account, const char *name, const char *path,
                          char **version, file_refusal *refusal) {
    char *content = NULL;
    int result = remote_file(run, account, name, path, &content, refusal);
    *version = NULL;
    if (content != NULL && strncmp(content, "tarn ", 5) == 0) {
        *version = memory_copy_bytes(content + 5, strcspn(content + 5, "\r\n"));
        hosts_strip_controls(*version);
    }
    free(content);
    return result;
}

static int remote_purpose(const hosts_run *run, const char *account, const char *name, const char *path,
                          char **purpose, file_refusal *refusal) {
    char *content = NULL;
    int result = remote_file(run, account, name, path, &content, refusal);
    *purpose = content != NULL ? tarn_written_purpose(content, strlen(content)) : NULL;
    if (*purpose != NULL) {
        hosts_strip_controls(*purpose);
    }
    free(content);
    return result;
}

/**
 * The version a repo not on disk follows and its purpose sentence: a repo tree's from `docs/VERSION` and
 * `docs/README.md`, an org tree's from a root `VERSION` reading `tarn <n>` and the root `README.md`. Returns 0, or -1
 * with refusal filled.
 */
static int remote_tree(const hosts_run *run, const char *account, const char *name, char **version, char **purpose,
                       file_refusal *refusal) {
    int org_tree = 0;
    *purpose = NULL;
    if (remote_version(run, account, name, "docs/VERSION", version, refusal) != 0) {
        return -1;
    }
    if (*version == NULL) {
        if (remote_version(run, account, name, "VERSION", version, refusal) != 0) {
            return -1;
        }
        org_tree = *version != NULL;
    }
    return remote_purpose(run, account, name, org_tree ? "README.md" : "docs/README.md", purpose, refusal);
}

#define STORE_REFUSED_BY_HOST (-2)

/** Stores one listed repo; returns 0, -1 when the store refused, or STORE_REFUSED_BY_HOST with refusal filled. */
static int store_repo(const hosts_run *run, const char *account, const host_repo *repo, int on_disk,
                      file_refusal *refusal) {
    sqlite3_stmt *statement;
    char *version = NULL;
    char *purpose = NULL;
    int done;
    if (!on_disk && run->token != NULL && remote_tree(run, account, repo->name, &version, &purpose, refusal) != 0) {
        free(version);
        free(purpose);
        return STORE_REFUSED_BY_HOST;
    }
    statement = prepare(run->store, "INSERT OR REPLACE INTO host_repo(host, account, name, private, archived, "
                                    "default_branch, follows_tarn, purpose) VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
    if (statement == NULL) {
        free(version);
        free(purpose);
        return -1;
    }
    sqlite3_bind_text(statement, 1, host_name, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 2, account, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 3, repo->name, -1, SQLITE_STATIC);
    sqlite3_bind_int(statement, 4, repo->private_repo);
    sqlite3_bind_int(statement, 5, repo->archived);
    sqlite3_bind_text(statement, 6, repo->default_branch, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 7, version, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 8, purpose, -1, SQLITE_STATIC);
    done = sqlite3_step(statement) == SQLITE_DONE;
    sqlite3_finalize(statement);
    free(version);
    free(purpose);
    return done ? 0 : -1;
}

static int record_listing(tarn_store *store, const char *account, const char *status) {
    sqlite3_stmt *statement = prepare(store, "INSERT OR REPLACE INTO host_listing(host, account, listed_at, status) "
                                             "VALUES (?, ?, ?, ?)");
    int done;
    if (statement == NULL) {
        return -1;
    }
    sqlite3_bind_text(statement, 1, host_name, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 2, account, -1, SQLITE_STATIC);
    sqlite3_bind_int64(statement, 3, (long long)time(NULL));
    sqlite3_bind_text(statement, 4, status, -1, SQLITE_STATIC);
    done = sqlite3_step(statement) == SQLITE_DONE;
    sqlite3_finalize(statement);
    return done ? 0 : -1;
}

/**
 * Replaces an account's listing in one transaction, so a run stopped midway, or refused by the host while reading a
 * repo's files, leaves the previous one whole. Returns 0, -1, or STORE_REFUSED_BY_HOST with refusal filled.
 */
static int store_listing(const hosts_run *run, const char *account, const host_listing *listing, size_t *absent,
                         file_refusal *refusal) {
    char *forget = sqlite3_mprintf("DELETE FROM host_repo WHERE host = %Q AND account = %Q", host_name, account);
    size_t index;
    int result = tarn_store_execute(run->store, "BEGIN IMMEDIATE") == 0 && tarn_store_execute(run->store, forget) == 0
                     ? 0
                     : -1;
    sqlite3_free(forget);
    *absent = 0;
    for (index = 0; result == 0 && index < listing->count; index++) {
        int on_disk = is_on_disk(run->store, account, listing->items[index].name);
        *absent += !on_disk;
        result = store_repo(run, account, &listing->items[index], on_disk, refusal);
    }
    if (result == 0 && record_listing(run->store, account, "listed") == 0) {
        return tarn_store_execute(run->store, "COMMIT");
    }
    tarn_store_execute(run->store, "ROLLBACK");
    return result == STORE_REFUSED_BY_HOST ? STORE_REFUSED_BY_HOST : -1;
}

static void print_account(hosts_run *run, const char *account, const char *status, const host_listing *listing,
                          size_t absent) {
    if (run->json) {
        fputs(run->printed++ == 0 ? "\n  {\"account\": " : ",\n  {\"account\": ", stdout);
        answer_write_json_string(account, stdout);
        fputs(", \"status\": ", stdout);
        answer_write_json_string(status, stdout);
        printf(", \"repos\": %zu, \"not_on_disk\": %zu, \"names_refused\": %zu}", listing->count, absent,
               listing->names_refused);
        return;
    }
    if (strcmp(status, "listed") != 0) {
        printf("%s  %s\n", account, status);
        return;
    }
    printf("%s  %zu %s, %zu not on disk", account, listing->count, listing->count == 1 ? "repo" : "repos", absent);
    if (listing->names_refused > 0) {
        printf(", %zu %s refused", listing->names_refused, listing->names_refused == 1 ? "name" : "names");
    }
    fputs("\n", stdout);
}

static void refuse_account(hosts_run *run, const char *account, const char *status, const host_listing *listing) {
    record_listing(run->store, account, "refused");
    string_list_push(&run->refused, account);
    print_account(run, account, status, listing, 0);
}

/** Lists one account; returns 0, HOSTS_CURL_MISSING, or -1 when the store refused a write. */
static int list_account(hosts_run *run, const char *account) {
    host_listing listing;
    int listed = hosts_github_list(account, run->token, &listing);
    size_t absent = 0;
    int result = 0;
    if (listed == HOSTS_CURL_MISSING) {
        hosts_listing_free(&listing);
        return HOSTS_CURL_MISSING;
    }
    if (listed != 0) {
        char status[96];
        if (listing.refused_reason != NULL) {
            snprintf(status, sizeof status, "refused: %s", listing.refused_reason);
        } else {
            snprintf(status, sizeof status, listing.refused_status > 0 ? "refused: HTTP %d" : "refused: no answer",
                     listing.refused_status);
        }
        hosts_listing_free(&listing);
        refuse_account(run, account, status, &listing);
    } else {
        file_refusal refusal;
        result = store_listing(run, account, &listing, &absent, &refusal);
        if (result == STORE_REFUSED_BY_HOST) {
            char status[96];
            snprintf(status, sizeof status, "refused: %s", refusal.text);
            hosts_listing_free(&listing);
            refuse_account(run, account, status, &listing);
            result = strcmp(refusal.text, "curl is missing") == 0 ? HOSTS_CURL_MISSING : 0;
        } else {
            print_account(run, account, "listed", &listing, absent);
        }
    }
    hosts_listing_free(&listing);
    return result;
}

static const char *find_token(void) {
    const char *token = getenv("TARN_TOKEN");
    if (token == NULL || token[0] == '\0') {
        token = getenv("GH_TOKEN");
    }
    return token != NULL && token[0] != '\0' ? token : NULL;
}

static int list_accounts(hosts_run *run, const string_list *accounts) {
    size_t index;
    int result = 0;
    if (run->json) {
        printf("{\"command\": \"hosts\", \"token\": %s, \"accounts\": [", run->token != NULL ? "true" : "false");
    } else if (run->token == NULL) {
        puts("no TARN_TOKEN or GH_TOKEN: public repos only, no purpose fetched");
    }
    for (index = 0; index < accounts->count && result == 0; index++) {
        result = list_account(run, accounts->items[index]);
    }
    if (run->json) {
        fputs(run->printed > 0 ? "\n ]}\n" : "]}\n", stdout);
    }
    if (result == HOSTS_CURL_MISSING) {
        fputs("tarn: curl was not found on PATH; tarn hosts runs it to reach the hosts\n", stderr);
        return EXIT_REFUSED;
    }
    return result == 0 ? 0 : EXIT_REFUSED;
}

static const char snapshot_query[] =
    "SELECT h.account || '/' || h.name, h.private, h.archived, coalesce((SELECT r.follows_tarn FROM repo r WHERE "
    "r.host = h.host AND lower(r.account) = lower(h.account) AND lower(r.remote_name) = lower(h.name) AND NOT "
    "r.vendored LIMIT 1), h.follows_tarn), coalesce((SELECT r.purpose FROM repo r WHERE r.host = h.host AND "
    "lower(r.account) = lower(h.account) AND lower(r.remote_name) = lower(h.name) AND NOT r.vendored LIMIT 1), "
    "h.purpose) FROM host_repo h WHERE h.host = ? AND h.account = ? ORDER BY h.name";

static void append_text(char **text, size_t *length, const char *added) {
    size_t count = strlen(added);
    *text = memory_resize(*text, *length + count + 1);
    memcpy(*text + *length, added, count + 1);
    *length += count;
}

/** The purpose as a snapshot carries it: one line without control characters or padding, or NULL when empty. */
static char *snapshot_purpose(const char *purpose) {
    char *cleaned;
    size_t start = 0;
    size_t end;
    if (purpose == NULL) {
        return NULL;
    }
    cleaned = memory_copy_string(purpose);
    hosts_strip_controls(cleaned);
    end = strlen(cleaned);
    while (start < end && cleaned[start] == ' ') {
        start++;
    }
    while (end > start && cleaned[end - 1] == ' ') {
        end--;
    }
    if (start == end) {
        free(cleaned);
        return NULL;
    }
    memmove(cleaned, cleaned + start, end - start);
    cleaned[end - start] = '\0';
    return cleaned;
}

/** One snapshot line per repo the account lists, in the order of their names. */
static void append_account_lines(tarn_store *store, const char *account, char **text, size_t *length) {
    sqlite3_stmt *query = prepare(store, snapshot_query);
    if (query == NULL) {
        return;
    }
    sqlite3_bind_text(query, 1, host_name, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, account, -1, SQLITE_STATIC);
    while (sqlite3_step(query) == SQLITE_ROW) {
        char *purpose = snapshot_purpose((const char *)sqlite3_column_text(query, 4));
        const char *state = sqlite3_column_int(query, 2) ? "archived"
                            : sqlite3_column_type(query, 3) != SQLITE_NULL ? "follows"
                                                                            : "not";
        append_text(text, length, (const char *)sqlite3_column_text(query, 0));
        append_text(text, length, sqlite3_column_int(query, 1) ? " private " : " public ");
        append_text(text, length, state);
        if (purpose != NULL) {
            append_text(text, length, " - ");
            append_text(text, length, purpose);
        }
        append_text(text, length, "\n");
        free(purpose);
    }
    sqlite3_finalize(query);
}

/** Writes the accounts listed in this run as the repos snapshot; a refused listing would leave repos out, so none. */
static int write_snapshot(const hosts_run *run, const string_list *accounts, const char *path) {
    char *text = memory_copy_string("");
    size_t length = 0;
    size_t index;
    int written;
    if (run->refused.count > 0) {
        fprintf(stderr, "tarn: the host refused the listing of %s, so no snapshot is written\n", run->refused.items[0]);
        free(text);
        return EXIT_REFUSED;
    }
    for (index = 0; index < accounts->count; index++) {
        append_account_lines(run->store, accounts->items[index], &text, &length);
    }
    written = directory_replace_file(path, text, length) == 0;
    if (!written) {
        fprintf(stderr, "tarn: the snapshot %s cannot be written\n", path);
    }
    free(text);
    return written ? 0 : EXIT_REFUSED;
}

int command_hosts_run(int argument_count, char **arguments) {
    hosts_command parsed;
    tarn_environment environment = tarn_environment_of_process();
    tarn_place_paths places;
    string_list accounts;
    hosts_run run;
    char *store_path;
    int result;
    if (!parse_hosts_command(argument_count, arguments, &parsed)) {
        fputs(usage, stderr);
        return EXIT_BAD_USAGE;
    }
    memset(&run, 0, sizeof run);
    run.token = find_token();
    if (!curl_run_token_is_valid(run.token)) {
        fputs("tarn: the token in TARN_TOKEN or GH_TOKEN holds a line break, which no token does\n", stderr);
        return EXIT_REFUSED;
    }
    if (tarn_places(&environment, &places) != 0) {
        fputs("tarn: the cache and state places cannot be found; set TARN_CACHE and TARN_STATE\n", stderr);
        return EXIT_REFUSED;
    }
    store_path = path_join(places.cache, TARN_STORE_FILE);
    run.json = parsed.json;
    string_list_init(&run.refused);
    if (tarn_store_open(store_path, &run.store) != 0) {
        fprintf(stderr, "tarn: the index %s cannot be opened\n", store_path);
        result = EXIT_REFUSED;
    } else {
        local_accounts(run.store, parsed.account, &accounts);
        result = list_accounts(&run, &accounts);
        if (result == 0 && parsed.snapshot_path != NULL) {
            result = write_snapshot(&run, &accounts, parsed.snapshot_path);
        }
        string_list_free(&accounts);
        tarn_store_close(run.store);
    }
    string_list_free(&run.refused);
    free(store_path);
    tarn_place_paths_free(&places);
    return result;
}
