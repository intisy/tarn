#include "reference_build.h"

#include "directory.h"
#include "header_reader.h"
#include "memory.h"
#include "path.h"
#include "reference_page.h"
#include "reference_text.h"
#include "settings.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

#define REFERENCE_FOLDER "reference"

/** Refuses the path at `index` when its page is the index's or that of a path before it, on a disk that ignores case. */
static int check_page(const string_list *paths, size_t index, report *out) {
    char *page = reference_page_path(paths->items[index]);
    const char *other = text_equal_ignoring_case(page, REFERENCE_INDEX_PAGE) ? "the index" : NULL;
    size_t earlier;
    for (earlier = 0; earlier < index && other == NULL; earlier++) {
        char *earlier_page = reference_page_path(paths->items[earlier]);
        other = text_equal_ignoring_case(page, earlier_page) ? paths->items[earlier] : NULL;
        free(earlier_page);
    }
    free(page);
    if (other != NULL) {
        report_add(out, SEVERITY_REFUSED, SETTINGS_FILE, 0, "surface-path", "surface[%zu] makes the same page as %s",
                   index, other);
    }
    return other == NULL;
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
        is_usable = check_page(paths, index, out) && is_usable;
    }
    return is_usable;
}

/** The bytes of a file of the repo that no link leads to and whose name is written as on disk, or NULL. */
static char *read_public_file(const char *repo_root, const char *path, size_t *length) {
    char *on_disk = path_on_disk(repo_root, path);
    char *content = NULL;
    unsigned long long size;
    if (path_lookup_exact(repo_root, path) != PATH_FILE || !directory_is_plain_file(on_disk, &size) ||
        directory_read_file(on_disk, &content, length) != 0) {
        content = NULL;
    }
    free(on_disk);
    return content;
}

static int read_file(const char *repo_root, const char *path, report *out, reference_file *file) {
    size_t length = 0;
    char *content = read_public_file(repo_root, path, &length);
    int is_read;
    if (content == NULL) {
        memset(file, 0, sizeof *file);
        report_add(out, SEVERITY_REFUSED, path, 0, "surface-missing", "the file is not there, or a link leads to it");
        return 0;
    }
    is_read = header_read(path, content, length, out, file);
    free(content);
    return is_read;
}

int reference_surface_read(const char *repo_root, report *out, reference_surface *surface) {
    string_list paths;
    int is_read;
    memset(surface, 0, sizeof *surface);
    string_list_init(&paths);
    is_read = settings_read_surface(repo_root, out, &paths) && check_paths(&paths, out);
    if (is_read) {
        surface->files = memory_allocate(paths.count * sizeof *surface->files);
        for (; surface->count < paths.count; surface->count++) {
            reference_file *file = &surface->files[surface->count];
            is_read = read_file(repo_root, paths.items[surface->count], out, file) && is_read;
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

static int write_page(const char *folder, const char *page, const char *content, report *out) {
    char *path = path_join(folder, page);
    char *parent = path_parent(path);
    int is_written =
        directory_make_all(parent) == 0 && directory_replace_file(path, content, strlen(content)) == 0;
    if (!is_written) {
        report_add(out, SEVERITY_REFUSED, page, 0, "page-unwritable", "the page cannot be written");
    }
    free(parent);
    free(path);
    return is_written;
}

/** Makes every page, the index last; returns 0 when one could not be made. */
static int make_pages(const reference_surface *surface, char **pages, report *out) {
    reference_names names;
    size_t index;
    int is_made = 1;
    reference_names_collect(surface->files, surface->count, &names);
    for (index = 0; index < surface->count; index++) {
        pages[index] = reference_write_page(surface->files, index, &names, out);
        is_made = is_made && pages[index] != NULL;
    }
    pages[surface->count] = reference_write_index(surface->files, surface->count, &names);
    reference_names_free(&names);
    return is_made;
}

int reference_surface_write(const reference_surface *surface, const char *output, report *out) {
    char *folder = path_join(output, REFERENCE_FOLDER);
    char **pages = memory_allocate((surface->count + 1) * sizeof *pages);
    int is_written = make_pages(surface, pages, out);
    size_t index;
    for (index = 0; index < surface->count && is_written; index++) {
        char *page = reference_page_path(surface->files[index].path);
        is_written = write_page(folder, page, pages[index], out);
        free(page);
    }
    is_written = is_written && write_page(folder, REFERENCE_INDEX_PAGE, pages[surface->count], out);
    for (index = 0; index <= surface->count; index++) {
        free(pages[index]);
    }
    free(pages);
    free(folder);
    return is_written;
}
