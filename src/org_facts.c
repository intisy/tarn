#include "org_facts.h"

#include "layout.h"
#include "memory.h"
#include "org_listing.h"
#include "places.h"
#include "probe.h"
#include "remote.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *url;
    int result;
    int reported;
} probe_entry;

struct probe_cache {
    probe_entry *items;
    size_t count;
};

static const char skipped_rules[] =
    "public-names-private on names in the text and link-into-nonstandard were skipped and org-repos blocks were "
    "left as they are";

static char *repo_url(const char *host, const char *full_name) {
    size_t length = strlen(host) + strlen(full_name) + 10;
    char *url = memory_allocate(length);
    snprintf(url, length, "https://%s/%s", host, full_name);
    return url;
}

static int same_ignoring_case(const char *left, const char *right) {
    while (*left != '\0' && tolower((unsigned char)*left) == tolower((unsigned char)*right)) {
        left++;
        right++;
    }
    return *left == '\0' && *right == '\0';
}

int org_facts_probe(check_context *context, const char *host, const char *full_name, int *already_reported) {
    probe_cache *cache = context->probes;
    char *url = repo_url(host, full_name);
    size_t index;
    *already_reported = 0;
    for (index = 0; cache != NULL && index < cache->count; index++) {
        if (same_ignoring_case(cache->items[index].url, url)) {
            free(url);
            *already_reported = cache->items[index].reported;
            cache->items[index].reported = 1;
            return cache->items[index].result;
        }
    }
    if (cache == NULL || context->quiet_folder == NULL) {
        free(url);
        return ORG_FACTS_NOT_PROBED;
    }
    cache->items = memory_resize(cache->items, (cache->count + 1) * sizeof *cache->items);
    cache->items[cache->count].url = url;
    cache->items[cache->count].result = (int)probe_remote(url, context->quiet_folder);
    cache->items[cache->count].reported = 1;
    return cache->items[cache->count++].result;
}

/** The folder of the org the repo sits in under the root (its first segment there), as a new string, or NULL. */
static char *org_folder_under(const char *root, const char *repo) {
    size_t length = strlen(root);
    const char *rest;
    if (strncmp(repo, root, length) != 0 || (repo[length] != '/' && length > 0 && root[length - 1] != '/')) {
        return NULL;
    }
    rest = repo + length + (repo[length] == '/');
    return rest[0] == '\0' ? NULL : memory_copy_bytes(rest, strcspn(rest, "/"));
}

static char *find_root(const char *repo) {
    tarn_environment environment = tarn_environment_of_process();
    tarn_place_paths paths;
    char *root = NULL;
    if (tarn_places(&environment, &paths) != 0) {
        return NULL;
    }
    if (tarn_root_resolve(NULL, repo, paths.state, &root) != 0) {
        root = NULL;
    }
    tarn_place_paths_free(&paths);
    return root;
}

/** Whether the layout holds the repo at path, an absolute path below the layout's root, as one of its checkouts. */
static int places_repo(const tarn_layout *layout, const char *path) {
    size_t root_length = strlen(layout->root);
    const char *relative = path + root_length + (path[root_length] == '/');
    size_t index;
    for (index = 0; index < layout->count; index++) {
        const tarn_layout_node *node = &layout->nodes[index];
        size_t location;
        for (location = 0; node->kind == LAYOUT_REPO && location < node->locations.count; location++) {
            if (strcmp(node->locations.items[location], relative) == 0) {
                return 1;
            }
        }
    }
    return 0;
}

/**
 * The org folder a root holds the repo under, with that org's layout, so its repos' checkouts can be read; NULL when no
 * root holds the repo as one of its checkouts, as a test tree inside another repo is not.
 */
static char *placing_org(const char *repo, tarn_layout *layout, char **root) {
    char *org;
    *root = find_root(repo);
    org = *root != NULL ? org_folder_under(*root, repo) : NULL;
    if (org != NULL && tarn_layout_read_org(*root, org, layout) == 0) {
        if (places_repo(layout, repo)) {
            return org;
        }
        tarn_layout_free(layout);
    }
    free(org);
    free(*root);
    *root = NULL;
    return NULL;
}

static void list_org(check_context *context, const tarn_remote *primary, org_facts *facts) {
    char *repo = tarn_absolute_path(".", context->repo_root);
    tarn_layout layout;
    char *root = NULL;
    char *org = placing_org(repo, &layout, &root);
    org_listing listing;
    org_listing_status status;
    size_t index;
    if (org == NULL && primary != NULL && primary->account != NULL) {
        org = memory_copy_string(primary->account);
    }
    if (org == NULL) {
        report_add(context->out, SEVERITY_WARNED, "", 0, "org-unlisted",
                   "tarn cannot name the org of a repo with no remote outside a root, so %s", skipped_rules);
        free(repo);
        return;
    }
    status = org_listing_read(org, root, &listing);
    if (status == ORG_LISTED || status == ORG_LISTED_IN_PART) {
        org_listing_to_snapshot(&listing, root != NULL ? &layout : NULL, &facts->listed);
        context->snapshot = &facts->listed;
        context->layer = listing.layer;
        for (index = 0; index < listing.anonymous_accounts.count; index++) {
            report_add(context->out, SEVERITY_WARNED, "", 0, "org-listed-anonymously",
                       "naula listed the account %s with no credential, so a private repo of it is missing from the "
                       "org's list",
                       listing.anonymous_accounts.items[index]);
        }
    }
    if (status != ORG_LISTED) {
        char *reason = org_listing_reason(status, org);
        if (status == ORG_LISTED_IN_PART) {
            report_add(context->out, SEVERITY_WARNED, "", 0, "org-listed-in-part", "%s", reason);
        } else {
            report_add(context->out, SEVERITY_WARNED, "", 0, "org-unlisted", "%s, so %s", reason, skipped_rules);
        }
        free(reason);
    }
    org_listing_free(&listing);
    if (root != NULL) {
        tarn_layout_free(&layout);
    }
    free(org);
    free(root);
    free(repo);
}

static const snapshot_repo *listed_self(const check_context *context, const tarn_remote *primary) {
    char *full_name;
    const snapshot_repo *self;
    size_t length;
    if (context->snapshot == NULL || primary == NULL || primary->account == NULL || primary->repo_name == NULL) {
        return NULL;
    }
    length = strlen(primary->account) + strlen(primary->repo_name) + 2;
    full_name = memory_allocate(length);
    snprintf(full_name, length, "%s/%s", primary->account, primary->repo_name);
    self = snapshot_find(context->snapshot, full_name, strlen(full_name));
    free(full_name);
    return self;
}

/** The checked repo's visibility as a stranger finds it, from an anonymous probe of its primary remote's address. */
static const snapshot_repo *probed_self(check_context *context, const tarn_remote *primary, org_facts *facts) {
    size_t length;
    int reported;
    int result;
    if (primary == NULL || primary->host == NULL || primary->account == NULL || primary->repo_name == NULL) {
        return NULL;
    }
    length = strlen(primary->account) + strlen(primary->repo_name) + 2;
    facts->probed_self.full_name = memory_allocate(length);
    snprintf(facts->probed_self.full_name, length, "%s/%s", primary->account, primary->repo_name);
    facts->probed_self.owner_length = strlen(primary->account);
    result = org_facts_probe(context, primary->host, facts->probed_self.full_name, &reported);
    if (result != PROBE_ANSWERS && result != PROBE_SILENT) {
        report_add(context->out, SEVERITY_WARNED, "", 0, "visibility-unknown",
                   "an anonymous git ls-remote of %s gave no answer either way, so the rules for a public tree were "
                   "skipped",
                   facts->probed_self.full_name);
        return NULL;
    }
    facts->probed_self.visibility = result == PROBE_ANSWERS ? VISIBILITY_PUBLIC : VISIBILITY_PRIVATE;
    facts->probed_self.follows = 1;
    return &facts->probed_self;
}

void org_facts_start_probes(check_context *context, const char *quiet_folder, org_facts *facts) {
    if (quiet_folder == NULL) {
        return;
    }
    facts->probes = memory_allocate(sizeof *facts->probes);
    facts->probes->items = NULL;
    facts->probes->count = 0;
    context->probes = facts->probes;
    context->quiet_folder = quiet_folder;
}

static void gather(check_context *context, int quick, const char *quiet_folder, org_facts *facts) {
    tarn_remotes remotes;
    const tarn_remote *primary;
    if (quick) {
        report_add(context->out, SEVERITY_WARNED, "", 0, "org-unlisted", "--quick runs no program, so %s",
                   skipped_rules);
        return;
    }
    org_facts_start_probes(context, quiet_folder, facts);
    tarn_remotes_read(context->repo_root, &remotes);
    primary = tarn_remotes_primary(&remotes);
    list_org(context, primary, facts);
    context->self = listed_self(context, primary);
    if (context->self == NULL) {
        context->self = probed_self(context, primary, facts);
    }
    tarn_remotes_free(&remotes);
}

/** @implNote What the gathering found is told after every rule's findings, where the check has always put it. */
void org_facts_gather(check_context *context, int quick, const char *quiet_folder, org_facts *facts) {
    report *out = context->out;
    memset(facts, 0, sizeof *facts);
    report_init(&facts->notes);
    context->out = &facts->notes;
    gather(context, quick, quiet_folder, facts);
    context->out = out;
}

void org_facts_report(const org_facts *facts, report *out) {
    size_t index;
    for (index = 0; index < facts->notes.count; index++) {
        const report_entry *entry = &facts->notes.entries[index];
        report_add(out, entry->severity, entry->path, entry->line, entry->rule, "%s", entry->text);
    }
}

void org_facts_free(org_facts *facts) {
    report_free(&facts->notes);
    size_t index;
    if (facts->listed.repos != NULL) {
        snapshot_free(&facts->listed);
    }
    free(facts->probed_self.full_name);
    for (index = 0; facts->probes != NULL && index < facts->probes->count; index++) {
        free(facts->probes->items[index].url);
    }
    if (facts->probes != NULL) {
        free(facts->probes->items);
        free(facts->probes);
    }
    memset(facts, 0, sizeof *facts);
}
