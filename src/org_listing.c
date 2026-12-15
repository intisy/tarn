#include "org_listing.h"

#include "cJSON.h"
#include "directory.h"
#include "memory.h"
#include "path.h"
#include "process.h"
#include "text.h"
#include "written.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char github_word[] = "github";
static const char github_host[] = "github.com";

static const char *text_member(const cJSON *object, const char *name) {
    const cJSON *member = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsString(member) ? member->valuestring : NULL;
}

static int visible_member(const cJSON *object) {
    const cJSON *member = cJSON_GetObjectItemCaseSensitive(object, "visible");
    return cJSON_IsBool(member) ? cJSON_IsTrue(member) : -1;
}

/** The host of a declared account: its own, else the provider's one public host where it has one. */
static const char *account_host(const cJSON *accounts, const char *account) {
    const cJSON *item;
    cJSON_ArrayForEach(item, accounts) {
        const char *named = text_member(item, "account");
        const char *host = text_member(item, "host");
        const char *provider = text_member(item, "provider");
        if (named != NULL && strcmp(named, account) == 0) {
            return host != NULL ? host : provider != NULL && strcmp(provider, github_word) == 0 ? github_host : provider;
        }
    }
    return NULL;
}

static void add_home(org_listing *out, const cJSON *accounts, const cJSON *home) {
    const char *account = text_member(home, "account");
    const char *name = text_member(home, "name");
    const char *host = account != NULL ? account_host(accounts, account) : NULL;
    const cJSON *archived = cJSON_GetObjectItemCaseSensitive(home, "archived");
    org_listed_repo *item;
    if (account == NULL || name == NULL || host == NULL) {
        return;
    }
    out->items = memory_resize(out->items, (out->count + 1) * sizeof *out->items);
    item = &out->items[out->count++];
    item->host = memory_copy_string(host);
    item->account = memory_copy_string(account);
    item->name = memory_copy_string(name);
    item->visible = visible_member(home);
    item->archived = cJSON_IsTrue(archived);
}

static void read_accounts(org_listing *out, const cJSON *accounts) {
    const cJSON *item;
    cJSON_ArrayForEach(item, accounts) {
        const char *account = text_member(item, "account");
        if (account != NULL && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "anonymous")) &&
            cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "listed"))) {
            string_list_push(&out->anonymous_accounts, account);
        }
    }
}

static org_layer read_layer(const cJSON *root) {
    const cJSON *parent = cJSON_GetObjectItemCaseSensitive(root, "parent");
    if (cJSON_IsNull(parent)) {
        return ORG_LAYER_TOP;
    }
    return cJSON_IsObject(parent) ? ORG_LAYER_CHILD : ORG_LAYER_UNREAD;
}

/** Reads naula's answer; returns 0 when it is not the listing naula prints. */
static int read_answer(const char *text, org_listing *out, int *complete) {
    cJSON *root = cJSON_Parse(text);
    const cJSON *accounts = cJSON_GetObjectItemCaseSensitive(root, "accounts");
    const cJSON *repos = cJSON_GetObjectItemCaseSensitive(root, "repos");
    const cJSON *repo;
    if (!cJSON_IsArray(accounts) || !cJSON_IsArray(repos)) {
        cJSON_Delete(root);
        return 0;
    }
    *complete = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "complete"));
    out->layer = read_layer(root);
    read_accounts(out, accounts);
    cJSON_ArrayForEach(repo, repos) {
        const cJSON *home;
        cJSON_ArrayForEach(home, cJSON_GetObjectItemCaseSensitive(repo, "homes")) {
            add_home(out, accounts, home);
        }
    }
    cJSON_Delete(root);
    return 1;
}

org_listing_status org_listing_read(const char *org, const char *root, org_listing *out) {
    const char *arguments[] = {"naula", "repos", org, "--json", root != NULL ? "--root" : NULL, root, NULL};
    process_output output;
    int code;
    int complete = 0;
    memset(out, 0, sizeof *out);
    string_list_init(&out->anonymous_accounts);
    code = process_run(arguments, NULL, &output);
    if (code == PROCESS_NOT_STARTED) {
        return ORG_NAULA_MISSING;
    }
    if ((code != 0 && code != 1) || !read_answer(output.data, out, &complete)) {
        process_output_free(&output);
        org_listing_free(out);
        string_list_init(&out->anonymous_accounts);
        return ORG_REFUSED;
    }
    process_output_free(&output);
    return code == 0 && complete ? ORG_LISTED : ORG_LISTED_IN_PART;
}

void org_listing_free(org_listing *listing) {
    size_t index;
    for (index = 0; index < listing->count; index++) {
        free(listing->items[index].host);
        free(listing->items[index].account);
        free(listing->items[index].name);
    }
    free(listing->items);
    listing->items = NULL;
    listing->count = 0;
    string_list_free(&listing->anonymous_accounts);
}

char *org_listing_reason(org_listing_status status, const char *org) {
    const char *why = status == ORG_NAULA_MISSING
                          ? "naula is not installed, and tarn reads no host itself"
                          : status == ORG_REFUSED ? "naula could not list it (run `naula repos <org>` to see why)"
                                                  : "naula could not read every account or repo of it";
    size_t length = strlen(org) + strlen(why) + 48;
    char *text = memory_allocate(length);
    snprintf(text, length, "tarn cannot list the org %s: %s", org, why);
    return text;
}

static int same_ignoring_case(const char *left, const char *right) {
    while (*left != '\0' && tolower((unsigned char)*left) == tolower((unsigned char)*right)) {
        left++;
        right++;
    }
    return *left == '\0' && *right == '\0';
}

static const tarn_layout_node *checkout_of(const tarn_layout *layout, const org_listed_repo *repo) {
    size_t index;
    for (index = 0; layout != NULL && index < layout->count; index++) {
        const tarn_layout_node *node = &layout->nodes[index];
        size_t remote;
        for (remote = 0; node->kind == LAYOUT_REPO && remote < node->remotes.count; remote++) {
            const tarn_remote *each = &node->remotes.items[remote];
            if (each->host != NULL && each->account != NULL && each->repo_name != NULL &&
                same_ignoring_case(each->host, repo->host) && same_ignoring_case(each->account, repo->account) &&
                same_ignoring_case(each->repo_name, repo->name)) {
                return node;
            }
        }
    }
    return NULL;
}

static char *read_in(const char *root, const char *folder, const char *relative) {
    char *base = path_join(root, folder);
    char *path = path_join(base, relative);
    char *content = NULL;
    size_t length = 0;
    if (directory_read_file(path, &content, &length) != 0) {
        content = NULL;
    }
    free(path);
    free(base);
    return content;
}

/** A repo tree's version and purpose from `docs/VERSION` and `docs/README.md`, an org tree's from its root. */
static void read_checkout(const char *root, const tarn_layout_node *node, snapshot_repo *repo) {
    char *version = read_in(root, node->path, "docs/VERSION");
    int org_tree = 0;
    char *readme;
    if (version == NULL) {
        version = read_in(root, node->path, "VERSION");
        org_tree = version != NULL && strncmp(version, "tarn ", 5) == 0;
    }
    repo->follows = version != NULL && strncmp(version, "tarn ", 5) == 0;
    readme = read_in(root, node->path, org_tree ? "README.md" : "docs/README.md");
    repo->purpose = readme != NULL ? tarn_written_purpose(readme, strlen(readme)) : NULL;
    if (repo->purpose != NULL) {
        text_strip_controls(repo->purpose);
    }
    free(readme);
    free(version);
}

void org_listing_to_snapshot(const org_listing *listing, const tarn_layout *layout, repos_snapshot *out) {
    size_t index;
    out->repos = memory_allocate((listing->count + 1) * sizeof *out->repos);
    out->count = 0;
    for (index = 0; index < listing->count; index++) {
        const org_listed_repo *listed = &listing->items[index];
        size_t length = strlen(listed->account) + strlen(listed->name) + 2;
        snapshot_repo *repo = &out->repos[out->count++];
        const tarn_layout_node *node = checkout_of(layout, listed);
        memset(repo, 0, sizeof *repo);
        repo->full_name = memory_allocate(length);
        snprintf(repo->full_name, length, "%s/%s", listed->account, listed->name);
        repo->owner_length = strlen(listed->account);
        repo->visibility = listed->visible == 1 ? VISIBILITY_PUBLIC : VISIBILITY_PRIVATE;
        repo->archived = listed->archived;
        if (node != NULL && !repo->archived) {
            read_checkout(layout->root, node, repo);
        }
    }
}
