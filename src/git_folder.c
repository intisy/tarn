#include "git_folder.h"

#include "directory.h"
#include "memory.h"
#include "path.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

static const char gitdir_prefix[] = "gitdir: ";

static int is_absolute(const char *path) {
    return path[0] == '/' || path[0] == '\\' || (path[0] != '\0' && path[1] == ':');
}

static char *resolve_against(const char *base, const char *path) {
    return is_absolute(path) ? memory_copy_string(path) : path_join(base, path);
}

/** The first line of a small file, trimmed of its line ending, as a new string; NULL when unreadable or empty. */
static char *first_line(const char *path) {
    text_document document;
    char *line = NULL;
    if (text_document_load(path, &document) != 0) {
        return NULL;
    }
    if (document.count > 0 && document.lines[0].text[0] != '\0') {
        line = memory_copy_string(document.lines[0].text);
    }
    text_document_free(&document);
    return line;
}

static char *own_folder(const char *checkout) {
    char *dot_git = path_join(checkout, ".git");
    char *line;
    char *own = NULL;
    if (directory_is_directory(dot_git)) {
        return dot_git;
    }
    line = first_line(dot_git);
    if (line != NULL && text_starts_with(line, gitdir_prefix)) {
        own = resolve_against(checkout, line + sizeof gitdir_prefix - 1);
    }
    free(line);
    free(dot_git);
    return own;
}

static char *common_folder(const char *own) {
    char *commondir_file = path_join(own, "commondir");
    char *line = first_line(commondir_file);
    char *common = line != NULL ? resolve_against(own, line) : memory_copy_string(own);
    free(line);
    free(commondir_file);
    return common;
}

long long git_index_time(const char *checkout) {
    git_folders folders;
    char *index;
    long long seconds;
    if (git_folders_find(checkout, &folders) != 0) {
        return 0;
    }
    index = path_join(folders.own, "index");
    seconds = directory_modified_time(index);
    free(index);
    git_folders_free(&folders);
    return seconds;
}

int git_folders_find(const char *checkout, git_folders *folders) {
    folders->own = own_folder(checkout);
    folders->common = NULL;
    if (folders->own == NULL || !directory_is_directory(folders->own)) {
        git_folders_free(folders);
        return -1;
    }
    folders->common = common_folder(folders->own);
    return 0;
}

void git_folders_free(git_folders *folders) {
    free(folders->own);
    free(folders->common);
    folders->own = NULL;
    folders->common = NULL;
}
