#include "reference_build.h"

#include "directory.h"
#include "header_reader.h"
#include "memory.h"
#include "path.h"
#include "reference_page.h"
#include "reference_text.h"
#include "settings.h"
#include "text.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define REFERENCE_FOLDER "reference"

/** The page of one path in small letters, as a disk that ignores case tells pages apart. */
typedef struct {
    char *page;
    size_t index;
} folded_page;

static folded_page fold_page(const char *path, size_t index) {
    folded_page folded = {NULL, 0};
    size_t position;
    folded.page = reference_page_path(path);
    folded.index = index;
    for (position = 0; folded.page[position] != '\0'; position++) {
        folded.page[position] = (char)tolower((unsigned char)folded.page[position]);
    }
    return folded;
}

static int compare_pages(const void *left, const void *right) {
    const folded_page *first = left;
    const folded_page *second = right;
    int order = strcmp(first->page, second->page);
    return order != 0 ? order : (first->index > second->index) - (first->index < second->index);
}

/** Refuses each path whose page is the index's or that of a path before it, on a disk that ignores case. */
static int check_pages(const string_list *paths, report *out) {
    folded_page *pages = memory_allocate((paths->count + 1) * sizeof *pages);
    size_t index;
    int is_usable = 1;
    pages[0] = fold_page(REFERENCE_INDEX_PAGE, 0);
    for (index = 0; index < paths->count; index++) {
        pages[index + 1] = fold_page(paths->items[index], index + 1);
    }
    qsort(pages, paths->count + 1, sizeof *pages, compare_pages);
    for (index = 1; index <= paths->count; index++) {
        const folded_page *before = &pages[index - 1];
        if (strcmp(before->page, pages[index].page) == 0) {
            report_add(out, SEVERITY_REFUSED, SETTINGS_FILE, 0, "surface-path", "surface[%zu] makes the same page as %s",
                       pages[index].index - 1, before->index == 0 ? "the index" : paths->items[before->index - 1]);
            is_usable = 0;
        }
    }
    for (index = 0; index <= paths->count; index++) {
        free(pages[index].page);
    }
    free(pages);
    return is_usable;
}

static int check_paths(const string_list *paths, report *out) {
    size_t index;
    int is_usable = 1;
    for (index = 0; index < paths->count; index++) {
        if (!text_ends_with(paths->items[index], ".h")) {
            report_add(out, SEVERITY_REFUSED, SETTINGS_FILE, 0, "surface-path",
                       "%s is no C header, the one language read so far", paths->items[index]);
            is_usable = 0;
        }
    }
    return check_pages(paths, out) && is_usable;
}

/** The bytes of a file of the repo that no link leads to and whose name is written as on disk, or NULL. */
static char *read_public_file(const char *repo_root, const char *path, size_t *length, report *out) {
    char *on_disk = path_on_disk(repo_root, path);
    char *content = NULL;
    unsigned long long size = 0;
    int is_there = path_is_plain_file(repo_root, path, &size);
    if (is_there && size > HEADER_MAXIMUM_BYTES) {
        report_add(out, SEVERITY_REFUSED, path, 0, "header-unreadable", "the file holds more than %u bytes",
                   HEADER_MAXIMUM_BYTES);
    } else if (!is_there || directory_read_file(on_disk, &content, length) != 0) {
        report_add(out, SEVERITY_REFUSED, path, 0, "surface-missing", "the file is not there, or a link leads to it");
        content = NULL;
    }
    free(on_disk);
    return content;
}

static int read_file(const char *repo_root, const char *path, report *out, reference_file *file) {
    size_t length = 0;
    char *content = read_public_file(repo_root, path, &length, out);
    int is_read;
    if (content == NULL) {
        memset(file, 0, sizeof *file);
        return 0;
    }
    is_read = header_read(path, content, length, out, file);
    free(content);
    return is_read;
}

static int check_count(const string_list *paths, report *out) {
    if (paths->count > SURFACE_MAXIMUM_FILES) {
        report_add(out, SEVERITY_REFUSED, SETTINGS_FILE, 0, "surface-too-large", "\"surface\" names more than %u files",
                   SURFACE_MAXIMUM_FILES);
    }
    return paths->count <= SURFACE_MAXIMUM_FILES;
}

/** Refuses the file with which a whole grows past its limit. */
static int check_size(const char *path, const char *whole, size_t size, size_t limit, report *out) {
    if (size > limit) {
        report_add(out, SEVERITY_REFUSED, path, 0, "surface-too-large", "with it the %s holds more than %zu bytes",
                   whole, limit);
    }
    return size <= limit;
}

int reference_surface_read(const char *repo_root, report *out, reference_surface *surface) {
    string_list paths;
    size_t size = 0;
    int is_read;
    memset(surface, 0, sizeof *surface);
    string_list_init(&paths);
    is_read = settings_read_surface(repo_root, out, &paths) && check_count(&paths, out) && check_paths(&paths, out);
    if (is_read) {
        surface->files = memory_allocate(paths.count * sizeof *surface->files);
        for (; surface->count < paths.count && size <= SURFACE_MAXIMUM_BYTES; surface->count++) {
            reference_file *file = &surface->files[surface->count];
            is_read = read_file(repo_root, paths.items[surface->count], out, file) && is_read;
            size += file->length;
            is_read = check_size(paths.items[surface->count], "surface", size, SURFACE_MAXIMUM_BYTES, out) && is_read;
        }
    }
    string_list_free(&paths);
    return is_read;
}

void reference_surface_free(reference_surface *surface) {
    size_t index;
    for (index = 0; index < surface->count; index++) {
        reference_file_free(&surface->files[index]);
    }
    free(surface->files);
    memset(surface, 0, sizeof *surface);
}

/** Makes each folder above a path that is missing below `root`; returns 0 when one of them is a link or no folder. */
static int make_folders(const char *root, const char *relative) {
    const char *slash = strchr(relative, '/');
    int is_made = 1;
    for (; slash != NULL && is_made; slash = strchr(slash + 1, '/')) {
        char *part = memory_copy_bytes(relative, (size_t)(slash - relative));
        char *folder = path_join(root, part);
        is_made = directory_is_plain_directory(folder) || directory_make(folder) == 0;
        free(folder);
        free(part);
    }
    return is_made;
}

/** Writes a file beside `path` and gives it that name, so that a link there or a second name of it is left alone. */
static int replace_beside(const char *path, const char *content) {
    text_builder beside = {0};
    unsigned long long size;
    int is_written;
    text_builder_append_text(&beside, path);
    text_builder_append(&beside, ".new", sizeof ".new");
    is_written = (directory_is_plain_file(path, &size) || !directory_is_file(path)) &&
                 directory_remove_file(beside.text) == 0 &&
                 directory_create_file(beside.text, content, strlen(content)) == 0;
    if (is_written && directory_rename_file(beside.text, path) != 0) {
        directory_remove_file(beside.text);
        is_written = 0;
    }
    text_builder_free(&beside);
    return is_written;
}

static int write_page(const char *output, const char *page, const char *content, report *out) {
    char *relative = path_join(REFERENCE_FOLDER, page);
    char *path = path_join(output, relative);
    int is_written = make_folders(output, relative) && replace_beside(path, content);
    if (!is_written) {
        report_add(out, SEVERITY_REFUSED, page, 0, "page-unwritable", "the page cannot be written");
    }
    free(path);
    free(relative);
    return is_written;
}

/** Makes every page, the index last; returns 0 when one could not be made. */
static int make_pages(const reference_surface *surface, char **pages, report *out) {
    reference_names names;
    size_t index;
    size_t size = 0;
    int is_made = 1;
    reference_names_collect(surface->files, surface->count, &names);
    for (index = 0; index < surface->count && size <= SURFACE_MAXIMUM_PAGE_BYTES; index++) {
        const char *path = surface->files[index].path;
        pages[index] = reference_write_page(surface->files, index, &names, out);
        size += pages[index] == NULL ? 0 : strlen(pages[index]);
        is_made = is_made && pages[index] != NULL;
        is_made = check_size(path, "reference", size, SURFACE_MAXIMUM_PAGE_BYTES, out) && is_made;
    }
    if (is_made) {
        pages[surface->count] = reference_write_index(surface->files, surface->count, &names);
    }
    reference_names_free(&names);
    return is_made;
}

int reference_surface_write(const reference_surface *surface, const char *output, report *out) {
    char **pages = memory_allocate((surface->count + 1) * sizeof *pages);
    int is_written;
    size_t index;
    memset(pages, 0, (surface->count + 1) * sizeof *pages);
    is_written = make_pages(surface, pages, out);
    if (is_written && directory_make_all(output) != 0) {
        report_add(out, SEVERITY_REFUSED, output, 0, "page-unwritable", "the folder cannot be made");
        is_written = 0;
    }
    for (index = 0; index < surface->count && is_written; index++) {
        char *page = reference_page_path(surface->files[index].path);
        is_written = write_page(output, page, pages[index], out);
        free(page);
    }
    is_written = is_written && write_page(output, REFERENCE_INDEX_PAGE, pages[surface->count], out);
    for (index = 0; index <= surface->count; index++) {
        free(pages[index]);
    }
    free(pages);
    return is_written;
}
