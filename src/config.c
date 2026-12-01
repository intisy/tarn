#include "config.h"

#include "directory.h"
#include "memory.h"
#include "path.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

static const char root_prefix[] = "root ";

int tarn_config_read_root(const char *state_folder, char **root) {
    char *path = path_join(state_folder, TARN_CONFIG_FILE);
    text_document document;
    size_t index;
    int found = -1;
    int loaded = text_document_load(path, &document);
    free(path);
    if (loaded != 0) {
        return -1;
    }
    for (index = 0; index < document.count && found != 0; index++) {
        const char *line = document.lines[index].text;
        if (text_starts_with(line, root_prefix) && line[sizeof root_prefix - 1] != '\0') {
            *root = memory_copy_string(line + sizeof root_prefix - 1);
            found = 0;
        }
    }
    text_document_free(&document);
    return found;
}

int tarn_config_write_root(const char *state_folder, const char *root) {
    char *path;
    char *content;
    size_t length = sizeof root_prefix - 1 + strlen(root) + 1;
    int written;
    if (directory_make_all(state_folder) != 0) {
        return -1;
    }
    path = path_join(state_folder, TARN_CONFIG_FILE);
    content = memory_allocate(length + 1);
    memcpy(content, root_prefix, sizeof root_prefix - 1);
    memcpy(content + sizeof root_prefix - 1, root, strlen(root));
    content[length - 1] = '\n';
    content[length] = '\0';
    written = directory_replace_file(path, content, length);
    free(content);
    free(path);
    return written;
}
