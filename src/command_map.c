#include "command.h"
#include "memory.h"
#include "reading.h"

#include <stdlib.h>
#include <string.h>

static const char usage[] = "usage: tarn map [<org>] [--json] [--all | --org <org> | --repo <repo>] "
                            "[--branch development|default]\n";

typedef struct {
    char *key;
    char *parent;
    char *kind;
    int is_repo;
    int printed;
    /** For a repo the hosts list and no checkout holds: its account and name there, else NULL. */
    char *account;
    char *host_name;
} map_node;

typedef struct {
    map_node *items;
    size_t count;
} map_nodes;

static void push_node(map_nodes *nodes, const char *key, const char *parent, const char *kind, int is_repo) {
    map_node *node;
    nodes->items = memory_resize(nodes->items, (nodes->count + 1) * sizeof *nodes->items);
    node = &nodes->items[nodes->count++];
    node->key = memory_copy_string(key);
    node->parent = parent != NULL ? memory_copy_string(parent) : NULL;
    node->kind = memory_copy_string(kind);
    node->is_repo = is_repo;
    node->printed = 0;
    node->account = NULL;
    node->host_name = NULL;
}

/**
 * The node of a key among the repos or among the orgs, sub-orgs and groups: a superproject's own checkout shares its
 * key with the org it makes, as `scad` does, so a key alone names two nodes.
 */
static map_node *find_node(map_nodes *nodes, const char *key, int is_repo) {
    size_t index;
    for (index = 0; key != NULL && index < nodes->count; index++) {
        if (nodes->items[index].is_repo == is_repo && strcmp(nodes->items[index].key, key) == 0) {
            return &nodes->items[index];
        }
    }
    return NULL;
}

/** Adds the org, sub-org or group key and every one above it that is not in nodes yet. */
static void add_org_chain(read_context *context, map_nodes *nodes, const char *key) {
    sqlite3_stmt *query = read_prepare(context, "SELECT kind, parent FROM org WHERE key = ?");
    char *current = key != NULL ? memory_copy_string(key) : NULL;
    while (current != NULL && find_node(nodes, current, 0) == NULL) {
        char *parent = NULL;
        sqlite3_reset(query);
        sqlite3_bind_text(query, 1, current, -1, SQLITE_STATIC);
        if (sqlite3_step(query) == SQLITE_ROW) {
            const unsigned char *found_parent = sqlite3_column_text(query, 1);
            parent = found_parent != NULL ? memory_copy_string((const char *)found_parent) : NULL;
            push_node(nodes, current, parent, (const char *)sqlite3_column_text(query, 0), 0);
        }
        free(current);
        current = parent;
    }
    free(current);
    sqlite3_finalize(query);
}

/**
 * Each repo the hosts list that no checkout holds, placed under the org or sub-org most checkouts of its account
 * belong to, when that org is in scope; a key a checkout already has is left to the checkout.
 */
static void collect_not_on_disk(read_context *context, map_nodes *nodes) {
    sqlite3_stmt *query = read_prepare(
        context, "SELECT h.account, h.name, (SELECT r.org FROM repo r WHERE lower(r.account) = lower(h.account) AND NOT "
                 "r.vendored AND r.org IS NOT NULL GROUP BY r.org ORDER BY count(*) DESC, r.org LIMIT 1) AS owner FROM "
                 "host_repo h WHERE NOT EXISTS (SELECT 1 FROM repo r WHERE r.host = h.host AND lower(r.account) = "
                 "lower(h.account) AND lower(r.remote_name) = lower(h.name)) ORDER BY h.account, h.name");
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *owner = (const char *)sqlite3_column_text(query, 2);
        char *key;
        if (owner == NULL || find_node(nodes, owner, 0) == NULL) {
            continue;
        }
        key = sqlite3_mprintf("%s/%s", owner, (const char *)sqlite3_column_text(query, 1));
        if (find_node(nodes, key, 1) == NULL) {
            map_node *node;
            push_node(nodes, key, owner, "repo", 1);
            node = &nodes->items[nodes->count - 1];
            node->account = memory_copy_string((const char *)sqlite3_column_text(query, 0));
            node->host_name = memory_copy_string((const char *)sqlite3_column_text(query, 1));
        }
        sqlite3_free(key);
    }
    sqlite3_finalize(query);
}

static void collect_nodes(read_context *context, map_nodes *nodes) {
    sqlite3_stmt *query = read_prepare(context, "SELECT r.key, r.parent FROM repo r JOIN scope_read s ON s.repo = "
                                                "r.key ORDER BY r.key");
    nodes->items = NULL;
    nodes->count = 0;
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *parent = (const char *)sqlite3_column_text(query, 1);
        push_node(nodes, (const char *)sqlite3_column_text(query, 0), parent, "repo", 1);
        add_org_chain(context, nodes, parent);
    }
    sqlite3_finalize(query);
    collect_not_on_disk(context, nodes);
}

static void free_nodes(map_nodes *nodes) {
    size_t index;
    for (index = 0; index < nodes->count; index++) {
        free(nodes->items[index].key);
        free(nodes->items[index].parent);
        free(nodes->items[index].kind);
        free(nodes->items[index].account);
        free(nodes->items[index].host_name);
    }
    free(nodes->items);
}

static void add_org_item(read_context *context, const map_node *node, int depth) {
    sqlite3_stmt *query = read_prepare(context, "SELECT reason FROM org WHERE key = ?");
    answer_item *item = answer_add_item(&context->answer, node->kind, depth);
    answer_add_text(item, "key", node->key, ANSWER_SHOW_VALUE);
    sqlite3_bind_text(query, 1, node->key, -1, SQLITE_STATIC);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *reason = (const char *)sqlite3_column_text(query, 0);
        char *text = memory_allocate(strlen(reason) + 4);
        sprintf(text, "by %s", reason);
        answer_add_shown(item, "reason", reason, text);
        free(text);
    }
    sqlite3_finalize(query);
}

static long long open_task_count(read_context *context, const char *key) {
    sqlite3_stmt *query = read_tasks_naming(context, key, 1);
    long long count = 0;
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        count++;
    }
    sqlite3_finalize(query);
    return count;
}

static void add_counted_marker(answer_item *item, const char *name, long long count, const char *one,
                               const char *many) {
    char text[96];
    if (count > 0) {
        snprintf(text, sizeof text, "%lld %s", count, count == 1 ? one : many);
        answer_add_shown_number(item, name, count, text);
    }
}

static void add_repo_markers(read_context *context, answer_item *item, sqlite3_stmt *row, const char *key) {
    const char *follows = (const char *)sqlite3_column_text(row, 1);
    const char *differs = (const char *)sqlite3_column_text(row, 3);
    if (follows != NULL) {
        char text[64];
        snprintf(text, sizeof text, "follows tarn %s", follows);
        answer_add_shown(item, "follows_tarn", follows, text);
    }
    if (sqlite3_column_int(row, 2)) {
        answer_add_shown_number(item, "dirty", 1, "dirty");
    }
    add_counted_marker(item, "ahead", sqlite3_column_int64(row, 5), "local commit ahead", "local commits ahead");
    if (differs != NULL) {
        char *text = memory_allocate(strlen(differs) + 20);
        sprintf(text, "account differs: %s", differs);
        answer_add_shown(item, "account_differs", differs, text);
        free(text);
    }
    if (sqlite3_column_type(row, 4) == SQLITE_NULL) {
        answer_add_shown_number(item, "no_remote", 1, "no remote");
    }
    add_counted_marker(item, "open_tasks", open_task_count(context, key), "open task", "open tasks");
    if (sqlite3_column_int(row, 8)) {
        answer_add_shown_number(item, "archived", 1, "archived on the host");
    }
    add_counted_marker(item, "objects_unreadable", sqlite3_column_int64(row, 9), "object unreadable",
                       "objects unreadable");
}

/** A vendored repo shows only its remote, since nothing of it is read; any other its purpose and markers. */
static void add_repo_fields(read_context *context, answer_item *item, sqlite3_stmt *row, const char *key) {
    if (sqlite3_column_int(row, 6)) {
        answer_add_shown_number(item, "vendored", 1, "vendored");
        answer_add_text(item, "remote_url", (const char *)sqlite3_column_text(row, 4), ANSWER_SHOW_VALUE);
        return;
    }
    read_add_purpose(item, "purpose", (const char *)sqlite3_column_text(row, 0));
    add_repo_markers(context, item, row, key);
    if (sqlite3_column_int(row, 7)) {
        answer_add_shown_number(item, "empty", 1, "empty");
    }
}

static void add_repo_item(read_context *context, const map_node *node, int depth) {
    sqlite3_stmt *row = read_prepare(context,
                                     "SELECT r.purpose, r.follows_tarn, r.dirty, r.account_differs, r.remote_url, "
                                     "b.ahead, r.vendored, r.empty, EXISTS (SELECT 1 FROM host_repo h WHERE h.host = "
                                     "r.host AND lower(h.account) = lower(r.account) AND lower(h.name) = "
                                     "lower(r.remote_name) AND h.archived), (SELECT count(DISTINCT u.object) FROM "
                                     "unreadable u WHERE u.repo = r.key) FROM repo r JOIN scope_read s ON s.repo = "
                                     "r.key LEFT JOIN branch_read b ON b.repo = r.key AND b.role = s.role WHERE r.key = "
                                     "?");
    answer_item *item = answer_add_item(&context->answer, "repo", depth);
    answer_add_text(item, "key", node->key, ANSWER_SHOW_VALUE);
    sqlite3_bind_text(row, 1, node->key, -1, SQLITE_STATIC);
    if (row != NULL && sqlite3_step(row) == SQLITE_ROW) {
        add_repo_fields(context, item, row, node->key);
    }
    sqlite3_finalize(row);
}

/** A repo only the hosts know: its purpose when the hosts gave one, and where it is not. */
static void add_listed_item(read_context *context, const map_node *node, int depth) {
    sqlite3_stmt *row = read_prepare(context, "SELECT purpose, archived, private, follows_tarn FROM host_repo WHERE "
                                              "account = ? AND name = ?");
    answer_item *item = answer_add_item(&context->answer, "repo", depth);
    answer_add_text(item, "key", node->key, ANSWER_SHOW_VALUE);
    sqlite3_bind_text(row, 1, node->account, -1, SQLITE_STATIC);
    sqlite3_bind_text(row, 2, node->host_name, -1, SQLITE_STATIC);
    if (row != NULL && sqlite3_step(row) == SQLITE_ROW) {
        const char *follows = (const char *)sqlite3_column_text(row, 3);
        read_add_purpose(item, "purpose", (const char *)sqlite3_column_text(row, 0));
        if (follows != NULL) {
            char text[64];
            snprintf(text, sizeof text, "follows tarn %s", follows);
            answer_add_shown(item, "follows_tarn", follows, text);
        }
        answer_add_shown_number(item, "not_on_disk", 1, "not on disk");
        if (sqlite3_column_int(row, 1)) {
            answer_add_shown_number(item, "archived", 1, "archived on the host");
        }
        if (sqlite3_column_int(row, 2)) {
            answer_add_shown_number(item, "private", 1, "private");
        }
    }
    sqlite3_finalize(row);
}

static void add_subtree(read_context *context, map_nodes *nodes, map_node *node, int depth) {
    size_t index;
    node->printed = 1;
    if (node->is_repo && node->account != NULL) {
        add_listed_item(context, node, depth);
        return;
    }
    if (node->is_repo) {
        add_repo_item(context, node, depth);
        return;
    }
    add_org_item(context, node, depth);
    for (index = 0; index < nodes->count; index++) {
        map_node *child = &nodes->items[index];
        if (!child->printed && child != node && child->parent != NULL && strcmp(child->parent, node->key) == 0) {
            add_subtree(context, nodes, child, depth + 1);
        }
    }
}

/** By key, an org before the superproject checkout that shares its key. */
static int compare_nodes(const void *left, const void *right) {
    const map_node *first = left;
    const map_node *second = right;
    int order = strcmp(first->key, second->key);
    return order != 0 ? order : first->is_repo - second->is_repo;
}

int command_map_run(int argument_count, char **arguments) {
    read_options options;
    read_context context;
    map_nodes nodes;
    size_t index;
    int result;
    if (!read_parse_options(argument_count, arguments, usage, 0, &options)) {
        return EXIT_BAD_USAGE;
    }
    if (options.word_count > 1 || (options.word_count == 1 && (options.org != NULL || options.all ||
                                                               options.repo != NULL))) {
        fputs(usage, stderr);
        free((void *)options.words);
        return EXIT_BAD_USAGE;
    }
    if (options.word_count == 1) {
        options.org = options.words[0];
    }
    result = read_open(&context, "map", &options);
    if (result != 0) {
        read_close(&context);
        return result;
    }
    collect_nodes(&context, &nodes);
    qsort(nodes.items, nodes.count, sizeof *nodes.items, compare_nodes);
    for (index = 0; index < nodes.count; index++) {
        if (!nodes.items[index].printed && find_node(&nodes, nodes.items[index].parent, 0) == NULL) {
            add_subtree(&context, &nodes, &nodes.items[index], 0);
        }
    }
    free_nodes(&nodes);
    read_finish(&context, stdout);
    return 0;
}
