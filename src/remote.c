#include "remote.h"

#include "git_folder.h"
#include "memory.h"
#include "path.h"
#include "text.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static const char *skip_space(const char *text) {
    while (*text == ' ' || *text == '\t') {
        text++;
    }
    return text;
}

static char *trimmed_copy(const char *start, size_t length) {
    while (length > 0 && (start[length - 1] == ' ' || start[length - 1] == '\t')) {
        length--;
    }
    return memory_copy_bytes(start, length);
}

/** The quoted name of a `[remote "<name>"]` header as a new string, or NULL for any other line. */
static char *remote_section_name(const char *line) {
    const char *text = skip_space(line);
    const char *quote;
    const char *end;
    if (*text != '[') {
        return NULL;
    }
    text = skip_space(text + 1);
    if (strncmp(text, "remote", 6) != 0 && strncmp(text, "Remote", 6) != 0) {
        return NULL;
    }
    quote = strchr(text, '"');
    end = quote != NULL ? strchr(quote + 1, '"') : NULL;
    return end != NULL ? memory_copy_bytes(quote + 1, (size_t)(end - quote - 1)) : NULL;
}

/** The value of a `url = <value>` line as a new string, or NULL for any other line. */
static char *url_value(const char *line) {
    const char *text = skip_space(line);
    const char *equals;
    if (strncmp(text, "url", 3) != 0 || (text[3] != ' ' && text[3] != '\t' && text[3] != '=')) {
        return NULL;
    }
    equals = strchr(text, '=');
    if (equals == NULL) {
        return NULL;
    }
    text = skip_space(equals + 1);
    return trimmed_copy(text, strlen(text));
}

/** A URL without the `user[:password]@` of `scheme://user@host/`, which can carry a token and is never stored. */
static char *without_userinfo(const char *url) {
    const char *scheme_end = strstr(url, "://");
    const char *start = scheme_end != NULL ? scheme_end + 3 : NULL;
    const char *slash = start != NULL ? strchr(start, '/') : NULL;
    const char *at = start != NULL ? strchr(start, '@') : NULL;
    char *kept;
    if (at == NULL || (slash != NULL && at > slash)) {
        return memory_copy_string(url);
    }
    kept = memory_allocate(strlen(url) + 1);
    memcpy(kept, url, (size_t)(start - url));
    strcpy(kept + (start - url), at + 1);
    return kept;
}

static void remotes_push(tarn_remotes *remotes, const char *name, const char *url) {
    tarn_remote *added;
    remotes->items = memory_resize(remotes->items, (remotes->count + 1) * sizeof *remotes->items);
    added = &remotes->items[remotes->count++];
    added->name = memory_copy_string(name);
    added->url = without_userinfo(url);
    tarn_remote_split_url(added->url, added);
}

static void read_config(const char *config_path, tarn_remotes *remotes) {
    text_document document;
    char *section = NULL;
    size_t index;
    if (text_document_load(config_path, &document) != 0) {
        return;
    }
    for (index = 0; index < document.count; index++) {
        const char *line = document.lines[index].text;
        char *value;
        if (skip_space(line)[0] == '[') {
            free(section);
            section = remote_section_name(line);
        } else if (section != NULL && (value = url_value(line)) != NULL) {
            remotes_push(remotes, section, value);
            free(value);
        }
    }
    free(section);
    text_document_free(&document);
}

void tarn_remotes_read(const char *checkout, tarn_remotes *remotes) {
    git_folders folders;
    remotes->items = NULL;
    remotes->count = 0;
    if (git_folders_find(checkout, &folders) == 0) {
        char *config = path_join(folders.common, "config");
        read_config(config, remotes);
        free(config);
        git_folders_free(&folders);
    }
}

const tarn_remote *tarn_remotes_primary(const tarn_remotes *remotes) {
    size_t index;
    for (index = 0; index < remotes->count; index++) {
        if (strcmp(remotes->items[index].name, "origin") == 0) {
            return &remotes->items[index];
        }
    }
    return remotes->count > 0 ? &remotes->items[0] : NULL;
}

void tarn_remotes_free(tarn_remotes *remotes) {
    size_t index;
    for (index = 0; index < remotes->count; index++) {
        free(remotes->items[index].name);
        free(remotes->items[index].url);
        free(remotes->items[index].host);
        free(remotes->items[index].account);
        free(remotes->items[index].repo_name);
    }
    free(remotes->items);
    remotes->items = NULL;
    remotes->count = 0;
}

/** Where the path of a URL starts, its host copied out: after `scheme://[user@]host/` or `user@host:`. */
static const char *split_host(const char *url, char **host) {
    const char *scheme_end = strstr(url, "://");
    const char *start = scheme_end != NULL ? scheme_end + 3 : url;
    const char *at = strchr(start, '@');
    const char *separator;
    if (at != NULL && (strchr(start, '/') == NULL || at < strchr(start, '/'))) {
        start = at + 1;
    }
    separator = scheme_end != NULL ? strchr(start, '/') : strchr(start, ':');
    if (separator == NULL || (scheme_end == NULL && at == NULL)) {
        *host = memory_copy_string("");
        return url;
    }
    *host = memory_copy_bytes(start, (size_t)(separator - start));
    return separator + 1;
}

static char *lowercase(char *text) {
    char *character;
    for (character = text; *character != '\0'; character++) {
        *character = (char)tolower((unsigned char)*character);
    }
    return text;
}

static char *without_git_suffix(const char *name) {
    size_t length = strlen(name);
    if (length > 4 && strcmp(name + length - 4, ".git") == 0) {
        length -= 4;
    }
    return memory_copy_bytes(name, length);
}

void tarn_remote_split_url(const char *url, tarn_remote *remote) {
    const char *path = split_host(url, &remote->host);
    const char *last_slash;
    const char *first_slash;
    size_t path_length = strlen(path);
    char *trimmed;
    while (path_length > 0 && (path[path_length - 1] == '/' || path[path_length - 1] == '\\')) {
        path_length--;
    }
    trimmed = memory_copy_bytes(path, path_length);
    lowercase(remote->host);
    last_slash = strrchr(trimmed, '/');
    first_slash = strchr(trimmed, '/');
    remote->repo_name = without_git_suffix(last_slash != NULL ? last_slash + 1 : trimmed);
    remote->account = remote->host[0] != '\0' && first_slash != NULL
                          ? memory_copy_bytes(trimmed, (size_t)(first_slash - trimmed))
                          : memory_copy_string("");
    free(trimmed);
}
