#include "layout.h"

#include "config.h"
#include "directory.h"
#include "git_log.h"
#include "memory.h"
#include "path.h"
#include "text.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/** A node a walk found to lead to no checkout, or a repo merged into another location; removed before returning. */
#define LAYOUT_DROPPED ((tarn_layout_kind)-1)

typedef struct {
    tarn_layout *layout;
    size_t capacity;
} layout_builder;

static size_t add_node(layout_builder *builder, tarn_layout_kind kind, tarn_layout_reason reason, const char *path,
                       size_t parent) {
    tarn_layout *layout = builder->layout;
    tarn_layout_node *node;
    if (layout->count == builder->capacity) {
        builder->capacity = builder->capacity == 0 ? 64 : builder->capacity * 2;
        layout->nodes = memory_resize(layout->nodes, builder->capacity * sizeof *layout->nodes);
    }
    node = &layout->nodes[layout->count];
    memset(node, 0, sizeof *node);
    node->kind = kind;
    node->reason = reason;
    node->path = memory_copy_string(path);
    node->name = memory_copy_string(path_base_name(path));
    node->parent = parent;
    node->owner = LAYOUT_NO_PARENT;
    string_list_init(&node->locations);
    return layout->count++;
}

static char *on_disk(const layout_builder *builder, const char *relative) {
    return path_join(builder->layout->root, relative);
}

int tarn_is_checkout(const char *folder) {
    char *dot_git = path_join(folder, ".git");
    int found = directory_is_directory(dot_git) || directory_is_file(dot_git);
    free(dot_git);
    return found;
}

/** Whether a folder on the way to path, the last part not counted, is named `vendor`. */
static int under_vendor_folder(const char *relative) {
    const char *start = relative;
    const char *slash;
    while ((slash = strchr(start, '/')) != NULL) {
        if (slash - start == 6 && strncmp(start, "vendor", 6) == 0) {
            return 1;
        }
        start = slash + 1;
    }
    return 0;
}

static size_t add_repo(layout_builder *builder, const char *relative, size_t parent) {
    size_t index = add_node(builder, LAYOUT_REPO, LAYOUT_BY_CHECKOUT, relative, parent);
    char *folder = on_disk(builder, relative);
    builder->layout->nodes[index].vendored = under_vendor_folder(relative);
    tarn_remotes_read(folder, &builder->layout->nodes[index].remotes);
    string_list_push(&builder->layout->nodes[index].locations, relative);
    free(folder);
    return index;
}

static int is_walkable_folder(const directory_entry *entry) {
    return entry->is_directory && entry->name[0] != '.';
}

static int leads_to_a_checkout(const tarn_layout *layout, size_t folder) {
    size_t index;
    for (index = folder + 1; index < layout->count; index++) {
        if (layout->nodes[index].kind == LAYOUT_REPO) {
            size_t ancestor = layout->nodes[index].parent;
            while (ancestor != LAYOUT_NO_PARENT && ancestor != folder) {
                ancestor = layout->nodes[ancestor].parent;
            }
            if (ancestor == folder) {
                return 1;
            }
        }
    }
    return 0;
}

static int reads_strict_tarn_version(const char *version_path) {
    text_document document;
    const char *line;
    int strict = 0;
    if (text_document_load(version_path, &document) != 0) {
        return 0;
    }
    line = document.count > 0 ? document.lines[0].text : "";
    if (text_starts_with(line, "tarn ") && line[5] != '\0') {
        const char *digit = line + 5;
        while (isdigit((unsigned char)*digit)) {
            digit++;
        }
        strict = *digit == '\0';
    }
    text_document_free(&document);
    return strict;
}

static int holds_org_docs_tree(const layout_builder *builder, size_t folder) {
    const tarn_layout *layout = builder->layout;
    size_t index;
    for (index = folder + 1; index < layout->count; index++) {
        const tarn_layout_node *node = &layout->nodes[index];
        if (node->kind == LAYOUT_REPO && node->parent == folder) {
            char *version = path_join(node->path, "VERSION");
            char *version_on_disk = on_disk(builder, version);
            int strict = reads_strict_tarn_version(version_on_disk);
            free(version_on_disk);
            free(version);
            if (strict) {
                return 1;
            }
        }
    }
    return 0;
}

static int is_below(const tarn_layout *layout, size_t node, size_t folder) {
    size_t ancestor = layout->nodes[node].parent;
    while (ancestor != LAYOUT_NO_PARENT && ancestor != folder) {
        ancestor = layout->nodes[ancestor].parent;
    }
    return ancestor == folder;
}

static int named_after_an_account(const tarn_layout *layout, size_t folder) {
    size_t index;
    for (index = folder + 1; index < layout->count; index++) {
        const tarn_layout_node *node = &layout->nodes[index];
        const tarn_remote *remote = tarn_remotes_primary(&node->remotes);
        if (node->kind == LAYOUT_REPO && remote != NULL && is_below(layout, index, folder) &&
            text_equal_ignoring_case(remote->account, layout->nodes[folder].name)) {
            return 1;
        }
    }
    return 0;
}

static void classify_folder(layout_builder *builder, size_t folder) {
    tarn_layout_node *node = &builder->layout->nodes[folder];
    if (!leads_to_a_checkout(builder->layout, folder)) {
        node->kind = LAYOUT_DROPPED;
    } else if (node->kind != LAYOUT_GROUP) {
        return;
    } else if (holds_org_docs_tree(builder, folder)) {
        node->kind = LAYOUT_SUB_ORG;
        node->reason = LAYOUT_BY_DOCS_TREE;
    } else if (named_after_an_account(builder->layout, folder)) {
        node->kind = LAYOUT_SUB_ORG;
        node->reason = LAYOUT_BY_ACCOUNT_NAME;
    }
}

static void walk_grouping(layout_builder *builder, size_t parent, const char *relative) {
    char *folder = on_disk(builder, relative);
    directory_listing listing;
    size_t index;
    int listed = directory_list(folder, &listing);
    free(folder);
    if (listed != 0) {
        return;
    }
    for (index = 0; index < listing.count; index++) {
        const directory_entry *entry = &listing.entries[index];
        char *child;
        char *child_on_disk;
        if (!is_walkable_folder(entry)) {
            continue;
        }
        child = path_join(relative, entry->name);
        child_on_disk = on_disk(builder, child);
        if (tarn_is_checkout(child_on_disk)) {
            add_repo(builder, child, parent);
        } else {
            size_t group = add_node(builder, LAYOUT_GROUP, LAYOUT_BY_GROUP, child, parent);
            walk_grouping(builder, group, child);
            classify_folder(builder, group);
        }
        free(child_on_disk);
        free(child);
    }
    directory_listing_free(&listing);
}

static int has_repo_after(const tarn_layout *layout, size_t first) {
    size_t index;
    for (index = first + 1; index < layout->count; index++) {
        if (layout->nodes[index].kind == LAYOUT_REPO) {
            return 1;
        }
    }
    return 0;
}

/**
 * A checkout directly under the root is an org when it holds further checkouts (a superproject such as `scad`), with
 * its own checkout one of its repos; otherwise it is a root repo, which belongs to no org.
 */
static void read_root_checkout(layout_builder *builder, const char *name) {
    size_t org = add_node(builder, LAYOUT_ORG, LAYOUT_BY_FAMILY, name, LAYOUT_NO_PARENT);
    size_t repo = add_repo(builder, name, org);
    walk_grouping(builder, org, name);
    if (!has_repo_after(builder->layout, repo)) {
        builder->layout->nodes[org].kind = LAYOUT_DROPPED;
        builder->layout->nodes[repo].parent = LAYOUT_NO_PARENT;
    }
}

/** Reads every org under the root, or only the one named only when it is not NULL. */
static void read_root(layout_builder *builder, const directory_listing *listing, const char *only) {
    size_t index;
    for (index = 0; index < listing->count; index++) {
        const directory_entry *entry = &listing->entries[index];
        char *child_on_disk;
        if (!is_walkable_folder(entry) || (only != NULL && strcmp(entry->name, only) != 0)) {
            continue;
        }
        child_on_disk = on_disk(builder, entry->name);
        if (tarn_is_checkout(child_on_disk)) {
            read_root_checkout(builder, entry->name);
        } else {
            size_t org = add_node(builder, LAYOUT_ORG, LAYOUT_BY_FAMILY, entry->name, LAYOUT_NO_PARENT);
            walk_grouping(builder, org, entry->name);
            classify_folder(builder, org);
        }
        free(child_on_disk);
    }
}

static void assign_owners(tarn_layout *layout) {
    size_t index;
    for (index = 0; index < layout->count; index++) {
        size_t ancestor = layout->nodes[index].parent;
        while (ancestor != LAYOUT_NO_PARENT && layout->nodes[ancestor].kind != LAYOUT_ORG &&
               layout->nodes[ancestor].kind != LAYOUT_SUB_ORG) {
            ancestor = layout->nodes[ancestor].parent;
        }
        layout->nodes[index].owner = ancestor;
    }
}

/** A repo's account, NULL for a vendored repo, whose account is someone else's by design. */
static const char *repo_account(const tarn_layout_node *node) {
    const tarn_remote *remote = tarn_remotes_primary(&node->remotes);
    return !node->vendored && remote != NULL && remote->account[0] != '\0' ? remote->account : NULL;
}

/** The account more than half of an owner's own repos use, or NULL when none has a strict majority. */
static const char *majority_account(const tarn_layout *layout, size_t owner) {
    size_t index;
    size_t total = 0;
    for (index = 0; index < layout->count; index++) {
        if (layout->nodes[index].kind == LAYOUT_REPO && layout->nodes[index].owner == owner &&
            !layout->nodes[index].vendored) {
            total++;
        }
    }
    for (index = 0; index < layout->count; index++) {
        const char *account = layout->nodes[index].kind == LAYOUT_REPO && layout->nodes[index].owner == owner
                                  ? repo_account(&layout->nodes[index])
                                  : NULL;
        size_t same = 0;
        size_t other;
        if (account == NULL) {
            continue;
        }
        for (other = 0; other < layout->count; other++) {
            const char *other_account = layout->nodes[other].kind == LAYOUT_REPO &&
                                                layout->nodes[other].owner == owner
                                            ? repo_account(&layout->nodes[other])
                                            : NULL;
            same += other_account != NULL && text_equal_ignoring_case(account, other_account);
        }
        if (2 * same > total) {
            return account;
        }
    }
    return NULL;
}

static const char *owner_account(const tarn_layout *layout, size_t owner) {
    if (owner == LAYOUT_NO_PARENT) {
        return NULL;
    }
    if (layout->nodes[owner].reason == LAYOUT_BY_ACCOUNT_NAME) {
        return layout->nodes[owner].name;
    }
    return majority_account(layout, owner);
}

static void mark_account_differs(tarn_layout *layout) {
    size_t index;
    for (index = 0; index < layout->count; index++) {
        tarn_layout_node *node = &layout->nodes[index];
        const char *account = node->kind == LAYOUT_REPO ? repo_account(node) : NULL;
        const char *expected = account != NULL ? owner_account(layout, node->owner) : NULL;
        if (expected != NULL && !text_equal_ignoring_case(account, expected)) {
            node->account_differs = memory_copy_string(account);
        }
    }
}

static char *remote_identity(const tarn_layout_node *node) {
    const tarn_remote *remote = tarn_remotes_primary(&node->remotes);
    char *identity;
    char *character;
    size_t length;
    if (remote == NULL) {
        return memory_copy_string("");
    }
    length = strlen(remote->host) + strlen(remote->account) + strlen(remote->repo_name) + 3;
    identity = memory_allocate(length);
    strcpy(identity, remote->host);
    strcat(identity, "/");
    strcat(identity, remote->account);
    strcat(identity, "/");
    strcat(identity, remote->repo_name);
    for (character = identity; *character != '\0'; character++) {
        *character = (char)tolower((unsigned char)*character);
    }
    return identity;
}

static void merge_into(tarn_layout *layout, size_t kept, size_t duplicate) {
    string_list_push(&layout->nodes[kept].locations, layout->nodes[duplicate].path);
    layout->nodes[duplicate].kind = LAYOUT_DROPPED;
}

static void merge_same_repos(layout_builder *builder) {
    tarn_layout *layout = builder->layout;
    char **identities = memory_allocate((layout->count + 1) * sizeof *identities);
    char **roots = memory_allocate((layout->count + 1) * sizeof *roots);
    size_t index;
    size_t other;
    for (index = 0; index < layout->count; index++) {
        identities[index] = layout->nodes[index].kind == LAYOUT_REPO ? remote_identity(&layout->nodes[index]) : NULL;
        roots[index] = NULL;
    }
    for (index = 0; index < layout->count; index++) {
        for (other = index + 1; identities[index] != NULL && other < layout->count; other++) {
            if (identities[other] == NULL || layout->nodes[other].kind != LAYOUT_REPO ||
                strcmp(identities[index], identities[other]) != 0) {
                continue;
            }
            if (roots[index] == NULL) {
                char *checkout = on_disk(builder, layout->nodes[index].path);
                roots[index] = git_root_commit(checkout);
                free(checkout);
            }
            if (roots[other] == NULL) {
                char *checkout = on_disk(builder, layout->nodes[other].path);
                roots[other] = git_root_commit(checkout);
                free(checkout);
            }
            if (roots[index] != NULL && roots[other] != NULL && strcmp(roots[index], roots[other]) == 0) {
                merge_into(layout, index, other);
            }
        }
    }
    for (index = 0; index < layout->count; index++) {
        free(identities[index]);
        free(roots[index]);
    }
    free(identities);
    free(roots);
}

static void free_node(tarn_layout_node *node) {
    free(node->path);
    free(node->name);
    tarn_remotes_free(&node->remotes);
    string_list_free(&node->locations);
    free(node->account_differs);
}

static size_t kept_ancestor(const tarn_layout *layout, const size_t *new_index, size_t parent) {
    while (parent != LAYOUT_NO_PARENT && layout->nodes[parent].kind == LAYOUT_DROPPED) {
        parent = layout->nodes[parent].parent;
    }
    return parent == LAYOUT_NO_PARENT ? LAYOUT_NO_PARENT : new_index[parent];
}

static void compact(tarn_layout *layout) {
    size_t *new_index = memory_allocate((layout->count + 1) * sizeof *new_index);
    size_t index;
    size_t kept = 0;
    for (index = 0; index < layout->count; index++) {
        new_index[index] = layout->nodes[index].kind == LAYOUT_DROPPED ? LAYOUT_NO_PARENT : kept++;
    }
    for (index = 0; index < layout->count; index++) {
        tarn_layout_node node = layout->nodes[index];
        if (node.kind == LAYOUT_DROPPED) {
            free_node(&layout->nodes[index]);
            continue;
        }
        node.parent = kept_ancestor(layout, new_index, node.parent);
        node.owner = kept_ancestor(layout, new_index, node.owner);
        layout->nodes[new_index[index]] = node;
    }
    layout->count = kept;
    free(new_index);
}

static int read_layout(const char *root, const char *only, tarn_layout *layout) {
    layout_builder builder;
    directory_listing listing;
    layout->root = memory_copy_string(root);
    layout->nodes = NULL;
    layout->count = 0;
    if (directory_list(root, &listing) != 0) {
        tarn_layout_free(layout);
        return -1;
    }
    builder.layout = layout;
    builder.capacity = 0;
    read_root(&builder, &listing, only);
    directory_listing_free(&listing);
    merge_same_repos(&builder);
    compact(layout);
    assign_owners(layout);
    mark_account_differs(layout);
    return 0;
}

int tarn_layout_read(const char *root, tarn_layout *layout) {
    return read_layout(root, NULL, layout);
}

int tarn_layout_read_org(const char *root, const char *org, tarn_layout *layout) {
    return read_layout(root, org, layout);
}

void tarn_layout_free(tarn_layout *layout) {
    size_t index;
    for (index = 0; index < layout->count; index++) {
        free_node(&layout->nodes[index]);
    }
    free(layout->nodes);
    free(layout->root);
    layout->nodes = NULL;
    layout->root = NULL;
    layout->count = 0;
}

const char *tarn_layout_kind_name(tarn_layout_kind kind) {
    switch (kind) {
    case LAYOUT_ORG:
        return "org";
    case LAYOUT_SUB_ORG:
        return "sub-org";
    case LAYOUT_GROUP:
        return "group";
    default:
        return "repo";
    }
}

const char *tarn_layout_reason_name(tarn_layout_reason reason) {
    switch (reason) {
    case LAYOUT_BY_FAMILY:
        return "family";
    case LAYOUT_BY_DOCS_TREE:
        return "docs-tree";
    case LAYOUT_BY_ACCOUNT_NAME:
        return "account-name";
    case LAYOUT_BY_GROUP:
        return "group";
    default:
        return "checkout";
    }
}

static void append_text(char **line, const char *text) {
    size_t length = strlen(*line);
    *line = memory_resize(*line, length + strlen(text) + 1);
    strcpy(*line + length, text);
}

static char *describe_node(const tarn_layout_node *node, size_t depth) {
    char *line = memory_allocate(2 * depth + 1);
    size_t index;
    memset(line, ' ', 2 * depth);
    line[2 * depth] = '\0';
    append_text(&line, tarn_layout_kind_name(node->kind));
    append_text(&line, " ");
    append_text(&line, node->path[0] == '\0' ? node->name : node->path);
    if (node->kind != LAYOUT_REPO) {
        append_text(&line, " (");
        append_text(&line, tarn_layout_reason_name(node->reason));
        append_text(&line, ")");
        return line;
    }
    if (tarn_remotes_primary(&node->remotes) == NULL) {
        append_text(&line, " [no remote]");
    }
    if (node->vendored) {
        append_text(&line, " [vendored]");
    }
    if (node->account_differs != NULL) {
        append_text(&line, " [account differs: ");
        append_text(&line, node->account_differs);
        append_text(&line, "]");
    }
    for (index = 1; index < node->locations.count; index++) {
        append_text(&line, " [also at ");
        append_text(&line, node->locations.items[index]);
        append_text(&line, "]");
    }
    return line;
}

static void describe_children(const tarn_layout *layout, size_t parent, size_t depth, string_list *lines) {
    size_t index;
    for (index = 0; index < layout->count; index++) {
        if (layout->nodes[index].parent == parent) {
            char *line = describe_node(&layout->nodes[index], depth);
            string_list_push(lines, line);
            free(line);
            describe_children(layout, index, depth + 1, lines);
        }
    }
}

void tarn_layout_describe(const tarn_layout *layout, string_list *lines) {
    describe_children(layout, LAYOUT_NO_PARENT, 0, lines);
}

static int is_absolute(const char *path) {
    return path[0] == '/' || path[0] == '\\' || (isalpha((unsigned char)path[0]) && path[1] == ':');
}

static void push_part(string_list *parts, const char *start, size_t length) {
    char *part;
    if (length == 0 || (length == 1 && start[0] == '.')) {
        return;
    }
    if (length == 2 && start[0] == '.' && start[1] == '.') {
        if (parts->count > 0) {
            free(parts->items[--parts->count]);
        }
        return;
    }
    part = memory_copy_bytes(start, length);
    string_list_push(parts, part);
    free(part);
}

char *tarn_absolute_path(const char *base, const char *path) {
    char *whole = is_absolute(path) ? memory_copy_string(path) : path_join(base, path);
    char *prefix;
    char *result;
    const char *cursor;
    string_list parts;
    size_t index;
    string_list_init(&parts);
    cursor = whole;
    if (isalpha((unsigned char)whole[0]) && whole[1] == ':') {
        prefix = memory_copy_bytes(whole, 2);
        cursor = whole + 2;
    } else {
        prefix = memory_copy_string("");
    }
    while (*cursor != '\0') {
        size_t length = strcspn(cursor, "/\\");
        push_part(&parts, cursor, length);
        cursor += length + (cursor[length] != '\0');
    }
    result = memory_copy_string(prefix);
    for (index = 0; index < parts.count; index++) {
        append_text(&result, "/");
        append_text(&result, parts.items[index]);
    }
    if (parts.count == 0) {
        append_text(&result, "/");
    }
    string_list_free(&parts);
    free(prefix);
    free(whole);
    return result;
}

static int is_inside_checkout(const char *folder) {
    char *current = memory_copy_string(folder);
    int inside = 0;
    for (;;) {
        char *parent = path_parent(current);
        if (tarn_is_checkout(current)) {
            inside = 1;
        }
        if (inside || parent[0] == '\0' || strcmp(parent, current) == 0) {
            free(parent);
            break;
        }
        free(current);
        current = parent;
    }
    free(current);
    return inside;
}

static int holds_checkouts(const char *folder, int depth) {
    directory_listing listing;
    size_t index;
    int found = 0;
    if (depth == 0 || directory_list(folder, &listing) != 0) {
        return 0;
    }
    for (index = 0; index < listing.count && !found; index++) {
        if (is_walkable_folder(&listing.entries[index])) {
            char *child = path_join(folder, listing.entries[index].name);
            found = tarn_is_checkout(child) || holds_checkouts(child, depth - 1);
            free(child);
        }
    }
    directory_listing_free(&listing);
    return found;
}

#define ROOT_SEARCH_DEPTH 3

static int has_grouping_child_holding_checkouts(const char *folder) {
    directory_listing listing;
    size_t index;
    int found = 0;
    if (directory_list(folder, &listing) != 0) {
        return 0;
    }
    for (index = 0; index < listing.count && !found; index++) {
        if (is_walkable_folder(&listing.entries[index])) {
            char *child = path_join(folder, listing.entries[index].name);
            found = !tarn_is_checkout(child) && holds_checkouts(child, ROOT_SEARCH_DEPTH);
            free(child);
        }
    }
    directory_listing_free(&listing);
    return found;
}

static char *find_root_upward(const char *working_directory) {
    char *current = memory_copy_string(working_directory);
    for (;;) {
        char *parent;
        if (!is_inside_checkout(current) && has_grouping_child_holding_checkouts(current)) {
            return current;
        }
        parent = path_parent(current);
        if (parent[0] == '\0' || strcmp(parent, current) == 0 || text_ends_with(current, ":")) {
            free(parent);
            free(current);
            return NULL;
        }
        free(current);
        current = parent;
    }
}

int tarn_root_resolve(const char *given, const char *working_directory, const char *state_folder, char **root) {
    if (given != NULL) {
        *root = tarn_absolute_path(working_directory, given);
        if (!directory_is_directory(*root)) {
            free(*root);
            *root = NULL;
            return -1;
        }
        tarn_config_write_root(state_folder, *root);
        return 0;
    }
    if (tarn_config_read_root(state_folder, root) == 0) {
        return 0;
    }
    *root = find_root_upward(working_directory);
    return *root != NULL ? 0 : -1;
}
