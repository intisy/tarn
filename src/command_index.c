#include "answer.h"
#include "command.h"
#include "directory.h"
#include "indexer.h"
#include "layout.h"
#include "memory.h"
#include "path.h"
#include "places.h"
#include "store.h"

#include <stdlib.h>
#include <string.h>

static const char usage[] = "usage: tarn index [--fetch] [--root <folder>] [--branch local|remote] [--repo <folder or "
                            "repo>] [--json]\n"
                            "--root is remembered for every later command; --repo indexes the one repo holding a "
                            "folder, or named by its key.\n";

typedef struct {
    int fetch;
    int json;
    tarn_branch_mode branches;
    const char *root;
    const char *repo;
} index_command;

static int parse_index_command(int argument_count, char **arguments, index_command *parsed) {
    int index;
    memset(parsed, 0, sizeof *parsed);
    parsed->branches = TARN_BRANCHES_REMOTE;
    for (index = 1; index < argument_count; index++) {
        const char *argument = arguments[index];
        int has_value = command_has_value(index, argument_count);
        if (strcmp(argument, "--fetch") == 0) {
            parsed->fetch = 1;
        } else if (strcmp(argument, "--json") == 0) {
            parsed->json = 1;
        } else if (strcmp(argument, "--root") == 0 && has_value) {
            parsed->root = arguments[++index];
        } else if (strcmp(argument, "--repo") == 0 && has_value) {
            parsed->repo = arguments[++index];
        } else if (strcmp(argument, "--branch") == 0 && has_value && strcmp(arguments[index + 1], "local") == 0) {
            parsed->branches = TARN_BRANCHES_LOCAL;
            index++;
        } else if (strcmp(argument, "--branch") == 0 && has_value && strcmp(arguments[index + 1], "remote") == 0) {
            index++;
        } else {
            return 0;
        }
    }
    return 1;
}

static int location_holds(const char *location, const char *relative) {
    size_t length = strlen(location);
    return strncmp(relative, location, length) == 0 && (relative[length] == '\0' || relative[length] == '/');
}

/** The key of the repo a folder lies in, or the key given, as the layout holds it; NULL when it holds neither. */
static const char *repo_named(const tarn_layout *layout, const char *working, const char *named) {
    char *absolute = tarn_absolute_path(working, named);
    size_t root_length = strlen(layout->root);
    const char *relative = NULL;
    const char *found = NULL;
    size_t index;
    if (directory_is_directory(absolute) && strncmp(absolute, layout->root, root_length) == 0 &&
        (absolute[root_length] == '/' || absolute[root_length] == '\0')) {
        relative = absolute[root_length] == '/' ? absolute + root_length + 1 : absolute + root_length;
    }
    for (index = 0; found == NULL && index < layout->count; index++) {
        const tarn_layout_node *node = &layout->nodes[index];
        size_t location;
        if (node->kind != LAYOUT_REPO) {
            continue;
        }
        if (strcmp(tarn_node_key(node), named) == 0) {
            found = tarn_node_key(node);
        }
        for (location = 0; relative != NULL && found == NULL && location < node->locations.count; location++) {
            if (location_holds(node->locations.items[location], relative)) {
                found = tarn_node_key(node);
            }
        }
    }
    free(absolute);
    return found;
}

static void write_summary(const index_command *parsed, const char *root, const tarn_index_summary *summary) {
    if (parsed->json) {
        fputs("{\"command\": \"index\", \"root\": ", stdout);
        answer_write_json_string(root, stdout);
        printf(", \"repos_read\": %zu, \"repos_unchanged\": %zu, \"repos_failed\": %zu, \"blobs_read\": %zu}\n",
               summary->repos_read, summary->repos_unchanged, summary->repos_failed, summary->blobs_read);
        return;
    }
    printf("indexed %s: %zu repos read, %zu unchanged, %zu failed, %zu blobs read\n", root, summary->repos_read,
           summary->repos_unchanged, summary->repos_failed, summary->blobs_read);
}

static int index_root(const index_command *parsed, const tarn_place_paths *places, const char *working,
                      const char *root) {
    tarn_layout layout;
    tarn_store *store;
    tarn_index_options options;
    tarn_index_summary summary;
    char *store_path = path_join(places->cache, TARN_STORE_FILE);
    int result;
    if (tarn_layout_read(root, &layout) != 0) {
        fprintf(stderr, "tarn: the root %s cannot be read\n", root);
        free(store_path);
        return EXIT_BAD_USAGE;
    }
    options.fetch = parsed->fetch;
    options.branches = parsed->branches;
    options.work_folder = places->cache;
    options.only_repo = parsed->repo != NULL ? repo_named(&layout, working, parsed->repo) : NULL;
    if (parsed->repo != NULL && options.only_repo == NULL) {
        fprintf(stderr, "tarn: %s is no repo under %s\n", parsed->repo, root);
        result = EXIT_BAD_USAGE;
    } else if (tarn_store_open(store_path, &store) != 0) {
        fprintf(stderr, "tarn: the index %s cannot be opened\n", store_path);
        result = EXIT_REFUSED;
    } else {
        tarn_store_set_meta(store, "branches", parsed->branches == TARN_BRANCHES_LOCAL ? "local" : "remote");
        result = tarn_index_root(store, &layout, &options, &summary) == 0 ? 0 : EXIT_REFUSED;
        tarn_store_close(store);
        if (result == 0) {
            write_summary(parsed, root, &summary);
        } else {
            fputs("tarn: the index refused a write\n", stderr);
        }
    }
    tarn_layout_free(&layout);
    free(store_path);
    return result;
}

int command_index_run(int argument_count, char **arguments) {
    index_command parsed;
    tarn_environment environment = tarn_environment_of_process();
    tarn_place_paths places;
    char *working;
    char *root = NULL;
    int result;
    if (!parse_index_command(argument_count, arguments, &parsed)) {
        fputs(usage, stderr);
        return EXIT_BAD_USAGE;
    }
    if (tarn_places(&environment, &places) != 0) {
        fputs("tarn: the cache and state places cannot be found; set TARN_CACHE and TARN_STATE\n", stderr);
        return EXIT_REFUSED;
    }
    working = directory_working();
    if (working == NULL || tarn_root_resolve(parsed.root, working, places.state, &root) != 0) {
        fprintf(stderr, "tarn: %s\n%s",
                parsed.root != NULL ? "the root given is not a folder" : "no root is remembered or found; give --root",
                usage);
        result = EXIT_BAD_USAGE;
    } else {
        char *absolute_working = tarn_absolute_path(working, working);
        result = index_root(&parsed, &places, absolute_working, root);
        free(absolute_working);
    }
    free(root);
    free(working);
    tarn_place_paths_free(&places);
    return result;
}
