#include "emit.h"
#include "extract_helpers.h"
#include "extractor.h"
#include "memory.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

/** One `[submodule "<name>"]` section: the line it starts on, and its `path` and `url`. */
typedef struct {
    size_t line;
    char *path;
    char *url;
} submodule;

static int claims(const char *path) {
    return strcmp(path, ".gitmodules") == 0;
}

static char *trimmed(const char *text, size_t length) {
    while (length > 0 && (text[0] == ' ' || text[0] == '\t')) {
        text++;
        length--;
    }
    while (length > 0 && (text[length - 1] == ' ' || text[length - 1] == '\t' || text[length - 1] == '\r')) {
        length--;
    }
    return memory_copy_bytes(text, length);
}

static void emit_submodule(const tarn_source *source, const submodule *section, tarn_emit *emit) {
    const char *commit;
    char *target;
    const char *values[5];
    if (section->path == NULL || section->url == NULL) {
        if (section->line > 0) {
            tarn_emit_unread(emit);
        }
        return;
    }
    commit = source->gitlink(source->tree, section->path);
    target = extract_repo_target(section->url);
    values[0] = target != NULL ? target : section->url;
    values[1] = commit;
    values[2] = section->path;
    values[3] = commit == NULL ? "no gitlink at its path" : NULL;
    values[4] = "exact";
    tarn_emit_fact(emit, "pins", section->line, values);
    free(target);
}

static void reset(submodule *section, size_t line) {
    free(section->path);
    free(section->url);
    section->path = NULL;
    section->url = NULL;
    section->line = line;
}

/** Reads `.gitmodules` as git config: a pin per section, its commit the gitlink the tree records at its path. */
static int extract(const tarn_source *source, tarn_emit *emit) {
    const char *at = source->content;
    const char *end = source->content + source->length;
    size_t line = 1;
    submodule section = {0, NULL, NULL};
    if (source->length >= 3 && memcmp(at, "\xef\xbb\xbf", 3) == 0) {
        at += 3;
    }
    for (; at < end; line++) {
        const char *line_end = memchr(at, '\n', (size_t)(end - at));
        size_t length = line_end != NULL ? (size_t)(line_end - at) : (size_t)(end - at);
        char *text = trimmed(at, length);
        const char *equals = strchr(text, '=');
        if (text_starts_with(text, "[submodule")) {
            emit_submodule(source, &section, emit);
            reset(&section, line);
        } else if (text[0] == '[') {
            emit_submodule(source, &section, emit);
            reset(&section, 0);
        } else if (equals != NULL && section.line > 0) {
            char *name = trimmed(text, (size_t)(equals - text));
            char *value = trimmed(equals + 1, strlen(equals + 1));
            if (strcmp(name, "path") == 0) {
                free(section.path);
                section.path = value;
            } else if (strcmp(name, "url") == 0) {
                free(section.url);
                section.url = value;
            } else {
                free(value);
            }
            free(name);
        }
        free(text);
        at = line_end != NULL ? line_end + 1 : end;
    }
    emit_submodule(source, &section, emit);
    reset(&section, 0);
    return 0;
}

const tarn_extractor tarn_extractor_submodules = {"submodules", claims, extract, TARN_READS_GITLINKS};
