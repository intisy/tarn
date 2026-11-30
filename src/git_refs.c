#include "git_refs.h"

#include "directory.h"
#include "memory.h"
#include "path.h"
#include "text.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define SYMBOLIC_DEPTH 5

static const char symbolic_prefix[] = "ref: ";

static int is_commit_id(const char *text) {
    size_t index;
    for (index = 0; index < GIT_COMMIT_LENGTH; index++) {
        if (!isxdigit((unsigned char)text[index])) {
            return 0;
        }
    }
    return text[GIT_COMMIT_LENGTH] == '\0' || isspace((unsigned char)text[GIT_COMMIT_LENGTH]);
}

/** HEAD and the other per-checkout refs live in the checkout's own folder; every `refs/` one in the common folder. */
static char *loose_ref_path(const git_folders *folders, const char *ref) {
    return path_join(text_starts_with(ref, "refs/") ? folders->common : folders->own, ref);
}

static char *first_line_of(const char *path) {
    text_document document;
    char *line = NULL;
    if (text_document_load(path, &document) != 0) {
        return NULL;
    }
    if (document.count > 0) {
        line = memory_copy_string(document.lines[0].text);
    }
    text_document_free(&document);
    return line;
}

static int packed_ref(const git_folders *folders, const char *ref, char commit[GIT_COMMIT_LENGTH + 1]) {
    char *path = path_join(folders->common, "packed-refs");
    text_document document;
    size_t index;
    size_t ref_length = strlen(ref);
    int found = -1;
    int loaded = text_document_load(path, &document);
    free(path);
    if (loaded != 0) {
        return -1;
    }
    for (index = 0; index < document.count && found != 0; index++) {
        const char *line = document.lines[index].text;
        if (is_commit_id(line) && line[GIT_COMMIT_LENGTH] == ' ' &&
            strncmp(line + GIT_COMMIT_LENGTH + 1, ref, ref_length) == 0 &&
            line[GIT_COMMIT_LENGTH + 1 + ref_length] == '\0') {
            memcpy(commit, line, GIT_COMMIT_LENGTH);
            commit[GIT_COMMIT_LENGTH] = '\0';
            found = 0;
        }
    }
    text_document_free(&document);
    return found;
}

static char *loose_ref_line(const git_folders *folders, const char *ref) {
    char *path = loose_ref_path(folders, ref);
    char *line = first_line_of(path);
    free(path);
    return line;
}

int git_ref_resolve(const git_folders *folders, const char *ref, char commit[GIT_COMMIT_LENGTH + 1]) {
    char *current = memory_copy_string(ref);
    int found = -1;
    int depth;
    for (depth = 0; depth < SYMBOLIC_DEPTH; depth++) {
        char *line = loose_ref_line(folders, current);
        if (line != NULL && text_starts_with(line, symbolic_prefix)) {
            free(current);
            current = memory_copy_string(line + sizeof symbolic_prefix - 1);
            free(line);
            continue;
        }
        if (line != NULL && is_commit_id(line)) {
            memcpy(commit, line, GIT_COMMIT_LENGTH);
            commit[GIT_COMMIT_LENGTH] = '\0';
            found = 0;
        } else {
            found = packed_ref(folders, current, commit);
        }
        free(line);
        break;
    }
    free(current);
    return found;
}

char *git_ref_symbolic_target(const git_folders *folders, const char *ref) {
    char *line = loose_ref_line(folders, ref);
    char *target = NULL;
    if (line != NULL && text_starts_with(line, symbolic_prefix)) {
        target = memory_copy_string(line + sizeof symbolic_prefix - 1);
    }
    free(line);
    return target;
}

long long git_last_fetch_time(const git_folders *folders) {
    char *own = path_join(folders->own, "FETCH_HEAD");
    char *common = path_join(folders->common, "FETCH_HEAD");
    long long seconds = directory_modified_time(own);
    if (seconds == 0) {
        seconds = directory_modified_time(common);
    }
    free(own);
    free(common);
    return seconds;
}
