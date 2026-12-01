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

static char *single_text(tarn_store *store, const char *sql, const char *value) {
    sqlite3_stmt *query = NULL;
    char *text = NULL;
    if (sqlite3_prepare_v2(tarn_store_database(store), sql, -1, &query, NULL) != SQLITE_OK) {
        return NULL;
    }
    sqlite3_bind_text(query, 1, value, -1, SQLITE_STATIC);
    if (sqlite3_step(query) == SQLITE_ROW && sqlite3_column_text(query, 0) != NULL) {
        text = memory_copy_string((const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
    return text;
}

/** The repo whose location holds the folder relative to the root, the deepest one when locations nest. */
static char *repo_holding(tarn_store *store, const char *relative) {
    sqlite3_stmt *query = NULL;
    char *found = NULL;
    size_t found_length = 0;
    if (sqlite3_prepare_v2(tarn_store_database(store), "SELECT repo, path FROM location", -1, &query, NULL) !=
        SQLITE_OK) {
        return NULL;
    }
    while (sqlite3_step(query) == SQLITE_ROW) {
        const char *location = (const char *)sqlite3_column_text(query, 1);
        if (location_holds(location, relative) && strlen(location) >= found_length) {
            free(found);
            found = memory_copy_string((const char *)sqlite3_column_text(query, 0));
            found_length = strlen(location);
        }
    }
    sqlite3_finalize(query);
    return found;
}

/**
 * The key of the repo a folder lies in, or of the key given, as the index already knows it: `index --repo` never walks
 * the root, which keeps the session hook inside its five seconds on a tree of hundreds of repos.
 */
static char *known_repo(tarn_store *store, const char *root, const char *working, const char *named) {
    char *absolute = tarn_absolute_path(working, named);
    size_t root_length = strlen(root);
    char *found = single_text(store, "SELECT key FROM repo WHERE key = ?", named);
    if (found == NULL && strncmp(absolute, root, root_length) == 0 &&
        (absolute[root_length] == '/' || absolute[root_length] == '\0')) {
        found = repo_holding(store, absolute[root_length] == '/' ? absolute + root_length + 1 : "");
    }
    free(absolute);
    return found;
}

static void write_summary(const index_command *parsed, const char *root, const tarn_index_summary *summary) {
    if (parsed->json) {
        fputs("{\"command\": \"index\", \"root\": ", stdout);
        answer_write_json_string(root, stdout);
        printf(", \"repos_read\": %zu, \"repos_unchanged\": %zu, \"repos_failed\": %zu, \"repos_empty\": %zu, "
               "\"repos_vendored\": %zu, \"blobs_read\": %zu}\n",
               summary->repos_read, summary->repos_unchanged, summary->repos_failed, summary->repos_empty,
               summary->repos_vendored, summary->blobs_read);
        return;
    }
    printf("indexed %s: %zu repos read, %zu unchanged, %zu failed, %zu empty, %zu vendored, %zu blobs read\n", root,
           summary->repos_read, summary->repos_unchanged, summary->repos_failed, summary->repos_empty,
           summary->repos_vendored, summary->blobs_read);
}

static void fill_options(const index_command *parsed, const tarn_place_paths *places, tarn_index_options *options) {
    options->fetch = parsed->fetch;
    options->branches = parsed->branches;
    options->work_folder = places->cache;
}

static int index_root(const index_command *parsed, const tarn_place_paths *places, tarn_store *store,
                      const char *root) {
    tarn_layout layout;
    tarn_index_options options;
    tarn_index_summary summary;
    int result;
    if (tarn_layout_read(root, &layout) != 0) {
        fprintf(stderr, "tarn: the root %s cannot be read\n", root);
        return EXIT_BAD_USAGE;
    }
    fill_options(parsed, places, &options);
    tarn_store_set_meta(store, "branches", parsed->branches == TARN_BRANCHES_LOCAL ? "local" : "remote");
    result = tarn_index_root(store, &layout, &options, &summary) == 0 ? 0 : EXIT_REFUSED;
    if (result == 0) {
        write_summary(parsed, root, &summary);
    } else {
        fputs("tarn: the index refused a write\n", stderr);
    }
    tarn_layout_free(&layout);
    return result;
}

static int index_one_repo(const index_command *parsed, const tarn_place_paths *places, tarn_store *store,
                          const char *working) {
    char *root = tarn_store_meta(store, "root");
    char *repo = root != NULL ? known_repo(store, root, working, parsed->repo) : NULL;
    tarn_index_options options;
    tarn_index_summary summary;
    int result = EXIT_BAD_USAGE;
    if (repo == NULL) {
        fprintf(stderr, "tarn: the index knows no repo %s; run tarn index to read the root again\n", parsed->repo);
    } else {
        fill_options(parsed, places, &options);
        memset(&summary, 0, sizeof summary);
        result = tarn_index_known_repo(store, root, repo, &options, &summary) == 0 ? 0 : EXIT_REFUSED;
        if (result == 0) {
            write_summary(parsed, root, &summary);
        } else {
            fprintf(stderr, "tarn: %s could not be read\n", repo);
        }
    }
    free(repo);
    free(root);
    return result;
}

static int open_index(const tarn_place_paths *places, tarn_store **store) {
    char *store_path = path_join(places->cache, TARN_STORE_FILE);
    int opened = tarn_store_open(store_path, store);
    if (opened != 0) {
        fprintf(stderr, "tarn: the index %s cannot be opened\n", store_path);
    }
    free(store_path);
    return opened;
}

static int run_index(const index_command *parsed, const tarn_place_paths *places, const char *working) {
    tarn_store *store;
    char *root = NULL;
    int result;
    if (parsed->repo == NULL && tarn_root_resolve(parsed->root, working, places->state, &root) != 0) {
        fprintf(stderr, "tarn: %s\n%s",
                parsed->root != NULL ? "the root given is not a folder" : "no root is remembered or found; give --root",
                usage);
        return EXIT_BAD_USAGE;
    }
    if (open_index(places, &store) != 0) {
        free(root);
        return EXIT_REFUSED;
    }
    result = parsed->repo != NULL ? index_one_repo(parsed, places, store, working)
                                  : index_root(parsed, places, store, root);
    tarn_store_close(store);
    free(root);
    return result;
}

int command_index_run(int argument_count, char **arguments) {
    index_command parsed;
    tarn_environment environment = tarn_environment_of_process();
    tarn_place_paths places;
    char *working;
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
    if (working == NULL) {
        fputs("tarn: the working directory cannot be read\n", stderr);
        result = EXIT_REFUSED;
    } else {
        char *absolute_working = tarn_absolute_path(working, working);
        result = run_index(&parsed, &places, absolute_working);
        free(absolute_working);
    }
    free(working);
    tarn_place_paths_free(&places);
    return result;
}
