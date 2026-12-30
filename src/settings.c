#include "settings.h"

#include "cJSON.h"
#include "directory.h"
#include "path.h"

#include <stdlib.h>
#include <string.h>

/** The most bytes the settings may hold. */
#define SETTINGS_MAXIMUM_BYTES (1024u * 1024u)

static int refuse(report *out, const char *rule, const char *text) {
    report_add(out, SEVERITY_REFUSED, SETTINGS_FILE, 0, rule, "%s", text);
    return 0;
}

static char *read_settings(const char *repo_root, size_t *length) {
    char *path = path_on_disk(repo_root, SETTINGS_FILE);
    char *content = NULL;
    unsigned long long size;
    if (!path_is_plain_file(repo_root, SETTINGS_FILE, &size) || size > SETTINGS_MAXIMUM_BYTES ||
        directory_read_file(path, &content, length) != 0) {
        content = NULL;
    }
    free(path);
    return content;
}

static size_t line_of(const char *content, const char *position) {
    size_t line = 1;
    for (; content < position; content++) {
        line += *content == '\n';
    }
    return line;
}

static cJSON *parse_settings(const char *content, size_t length, report *out) {
    const char *end = NULL;
    cJSON *settings = cJSON_ParseWithLengthOpts(content, length + 1, &end, 1);
    if (settings == NULL) {
        report_add(out, SEVERITY_REFUSED, SETTINGS_FILE, line_of(content, end == NULL ? content : end),
                   "settings-unreadable", "it is not JSON");
    }
    return settings;
}

static int is_plain_character(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || (character != '\0' && strchr("._+-/", character) != NULL);
}

/** Whether a part of a path ends in a dot, which Windows takes away. */
static int is_part_cut(const char *path, size_t index) {
    return path[index] == '.' && (path[index + 1] == '/' || path[index + 1] == '\0');
}

/** Whether a path leads down from the root and can stand in a link as it is. */
static int is_plain_path(const char *path) {
    char *normalized;
    int is_plain;
    size_t index;
    for (index = 0; path[index] != '\0'; index++) {
        if (!is_plain_character(path[index]) || is_part_cut(path, index)) {
            return 0;
        }
    }
    normalized = path_normalize(path);
    is_plain = path[0] != '\0' && normalized != NULL && strcmp(normalized, path) == 0;
    free(normalized);
    return is_plain;
}

static int is_file_list(const cJSON *surface) {
    const cJSON *item;
    if (!cJSON_IsArray(surface) || surface->child == NULL) {
        return 0;
    }
    cJSON_ArrayForEach(item, surface) {
        if (!cJSON_IsString(item)) {
            return 0;
        }
    }
    return 1;
}

static int read_surface(const cJSON *surface, report *out, string_list *paths) {
    const cJSON *item;
    size_t index = 0;
    int is_usable = 1;
    if (!is_file_list(surface)) {
        return refuse(out, "surface-missing", "\"surface\" is no list of files");
    }
    cJSON_ArrayForEach(item, surface) {
        if (is_plain_path(item->valuestring)) {
            string_list_push(paths, item->valuestring);
        } else {
            report_add(out, SEVERITY_REFUSED, SETTINGS_FILE, 0, "surface-path",
                       "surface[%zu] is no plain path from the repo's root", index);
            is_usable = 0;
        }
        index++;
    }
    return is_usable;
}

int settings_read_surface(const char *repo_root, report *out, string_list *surface) {
    size_t length = 0;
    char *content = read_settings(repo_root, &length);
    cJSON *settings;
    int is_usable;
    if (content == NULL) {
        return refuse(out, "settings-unreadable", "the file cannot be read");
    }
    settings = parse_settings(content, length, out);
    is_usable = settings != NULL &&
                read_surface(cJSON_GetObjectItemCaseSensitive(settings, "surface"), out, surface);
    cJSON_Delete(settings);
    free(content);
    return is_usable;
}
