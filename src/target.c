#include "target.h"

#include "command.h"
#include "memory.h"
#include "text.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static char *single_text(read_context *context, const char *sql, const char *first, const char *second) {
    sqlite3_stmt *query = read_prepare(context, sql);
    char *text = NULL;
    sqlite3_bind_text(query, 1, first, -1, SQLITE_STATIC);
    if (second != NULL) {
        sqlite3_bind_text(query, 2, second, -1, SQLITE_STATIC);
    }
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW && sqlite3_column_text(query, 0) != NULL) {
        text = memory_copy_string((const char *)sqlite3_column_text(query, 0));
    }
    sqlite3_finalize(query);
    return text;
}

char *tarn_target_role(read_context *context, const char *repo) {
    return single_text(context, "SELECT role FROM scope_read WHERE repo = ?", repo, NULL);
}

char *tarn_target_location(read_context *context, const char *repo) {
    return single_text(context, "SELECT min(path) FROM location WHERE repo = ?", repo, NULL);
}

static int key_in(read_context *context, const char *table, const char *key) {
    char *sql = sqlite3_mprintf("SELECT key FROM \"%w\" WHERE key = ?", table);
    char *found = single_text(context, sql, key, NULL);
    sqlite3_free(sql);
    free(found);
    return found != NULL;
}

static char *longest_repo_prefix(read_context *context, const char *name) {
    char *prefix = memory_copy_string(name);
    for (;;) {
        char *slash;
        if (key_in(context, "repo", prefix)) {
            return prefix;
        }
        slash = strrchr(prefix, '/');
        if (slash == NULL) {
            free(prefix);
            return NULL;
        }
        *slash = '\0';
    }
}

/** A heading as GitHub anchors it: lower case, spaces as hyphens, other punctuation dropped. */
static char *anchor_of(const char *title) {
    char *anchor = memory_allocate(strlen(title) + 1);
    size_t length = 0;
    const unsigned char *character;
    for (character = (const unsigned char *)title; *character != '\0'; character++) {
        if (*character == ' ') {
            anchor[length++] = '-';
        } else if (isalnum(*character) || *character == '-' || *character == '_' || *character >= 0x80) {
            anchor[length++] = (char)tolower(*character);
        }
    }
    anchor[length] = '\0';
    return anchor;
}

static int find_section(read_context *context, const char *repo, const char *role, tarn_target *target,
                        const char *selector) {
    sqlite3_stmt *query = read_prepare(context, "SELECT line, title FROM section WHERE repo = ? AND role = ? AND "
                                                "file = ? ORDER BY CAST(line AS INTEGER)");
    long long wanted_line = selector[0] == ':' ? strtoll(selector + 1, NULL, 10) : 0;
    int found = 0;
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, role, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, target->path, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        long long line = sqlite3_column_int64(query, 0);
        const char *title = (const char *)sqlite3_column_text(query, 1);
        int matches;
        if (selector[0] == ':') {
            matches = line <= wanted_line;
        } else {
            char *anchor = anchor_of(title);
            matches = text_equal_ignoring_case(title, selector + 1) || strcmp(anchor, selector + 1) == 0;
            free(anchor);
        }
        if (matches) {
            free(target->title);
            target->title = memory_copy_string(title);
            target->line = line;
            found = 1;
            if (selector[0] == '#') {
                break;
            }
        }
    }
    sqlite3_finalize(query);
    return found;
}

static int is_folder(read_context *context, const char *repo, const char *role, const char *path) {
    sqlite3_stmt *query = read_prepare(context, "SELECT 1 FROM file WHERE repo = ?1 AND role = ?2 AND substr(path, 1, "
                                                "length(?3) + 1) = ?3 || '/' UNION ALL SELECT 1 FROM link WHERE repo = "
                                                "?1 AND role = ?2 AND relation = 'explains' AND target = ?3 LIMIT 1");
    int folder;
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, role, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, path, -1, SQLITE_STATIC);
    folder = query != NULL && sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    return folder;
}

static int resolve_in_repo(read_context *context, const char *path, const char *selector, tarn_target *target) {
    char *role = tarn_target_role(context, target->key);
    sqlite3_stmt *query;
    int result = 0;
    if (role == NULL) {
        fprintf(stderr, "tarn: %s is not in scope or was never read\n", target->key);
        return EXIT_REFUSED;
    }
    target->path = memory_copy_string(path);
    query = read_prepare(context, "SELECT 1 FROM file WHERE repo = ? AND role = ? AND path = ?");
    sqlite3_bind_text(query, 1, target->key, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 2, role, -1, SQLITE_STATIC);
    sqlite3_bind_text(query, 3, path, -1, SQLITE_STATIC);
    target->kind = query != NULL && sqlite3_step(query) == SQLITE_ROW ? TARGET_FILE : TARGET_REPO;
    sqlite3_finalize(query);
    if (target->kind == TARGET_FILE && selector[0] != '\0') {
        target->kind = TARGET_SECTION;
        if (!find_section(context, target->key, role, target, selector)) {
            fprintf(stderr, "tarn: %s/%s has no section %s\n", target->key, path, selector);
            result = EXIT_REFUSED;
        }
    } else if (target->kind != TARGET_FILE && is_folder(context, target->key, role, path)) {
        target->kind = TARGET_FOLDER;
    } else if (target->kind != TARGET_FILE) {
        fprintf(stderr, "tarn: %s holds no indexed file or folder %s\n", target->key, path);
        result = EXIT_REFUSED;
    }
    free(role);
    return result;
}

int tarn_target_resolve(read_context *context, const char *name, tarn_target *target) {
    size_t length = strcspn(name, "#:");
    char *base = memory_copy_bytes(name, length);
    const char *selector = name + length;
    char *repo = longest_repo_prefix(context, base);
    string_list candidates;
    int result = 0;
    memset(target, 0, sizeof *target);
    if (repo == NULL && !key_in(context, "org", base)) {
        repo = read_find_key(context, "repo", base, &candidates);
        string_list_free(&candidates);
    }
    if (repo != NULL) {
        target->key = repo;
        target->kind = TARGET_REPO;
        if (strlen(repo) < length && strncmp(base, repo, strlen(repo)) == 0) {
            result = resolve_in_repo(context, base + strlen(repo) + 1, selector, target);
        } else {
            char *role = tarn_target_role(context, repo);
            if (role == NULL) {
                fprintf(stderr, "tarn: %s is not in scope or was never read\n", repo);
                result = EXIT_REFUSED;
            }
            free(role);
        }
    } else if ((target->key = read_find_key(context, "org", base, &candidates)) != NULL) {
        target->kind = TARGET_ORG;
        string_list_free(&candidates);
    } else {
        size_t index;
        fprintf(stderr, candidates.count == 0 ? "tarn: the index holds nothing named %s\n"
                                              : "tarn: %s names more than one org; give one of:\n",
                base);
        for (index = 0; index < candidates.count; index++) {
            fprintf(stderr, "  %s\n", candidates.items[index]);
        }
        string_list_free(&candidates);
        result = EXIT_REFUSED;
    }
    free(base);
    return result;
}

void tarn_target_free(tarn_target *target) {
    free(target->key);
    free(target->path);
    free(target->title);
    memset(target, 0, sizeof *target);
}
