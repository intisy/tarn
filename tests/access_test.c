#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "check.h"
#include "memory.h"
#include "path.h"
#include "report.h"
#include "test_assert.h"
#include "test_git.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

/** The user id of nobody, which a root test drops to so that file modes bind it as they bind any other user. */
#define NOBODY_USER_ID 65534

/**
 * What keeps one path from being read, listed or written while the check runs.
 * @implNote Windows holds a handle whose share mode refuses the access, since an administrator ignores a read-only mode
 * bit on a folder; POSIX clears the mode bits, and a root test first drops to nobody, whom the bits bind.
 */
typedef struct {
#ifdef _WIN32
    HANDLE handle;
#else
    char *path;
    int mode;
#endif
} denial;

#ifdef _WIN32
static wchar_t *widen_path(const char *path) {
    int length = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    wchar_t *wide = memory_allocate((size_t)length * sizeof *wide);
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, length);
    return wide;
}
#endif

typedef enum { DENY_READING, DENY_WRITING } denied_access;

static void deny(const char *path, denied_access access, denial *out) {
#ifdef _WIN32
    wchar_t *wide = widen_path(path);
    DWORD share = access == DENY_WRITING ? FILE_SHARE_READ : 0;
    out->handle = CreateFileW(wide, GENERIC_READ, share, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    EXPECT_TRUE(out->handle != INVALID_HANDLE_VALUE);
    free(wide);
#else
    struct stat status;
    EXPECT_TRUE(stat(path, &status) == 0);
    out->path = memory_copy_string(path);
    out->mode = (int)(status.st_mode & 07777);
    EXPECT_TRUE(chmod(path, access == DENY_WRITING ? 0444 : 0) == 0);
    if (geteuid() == 0) {
        EXPECT_TRUE(setuid(NOBODY_USER_ID) == 0);
    }
#endif
}

/** Gives the access back, so the next run can remove the work folder; a test that dropped to nobody leaves it to root. */
static void allow(denial *held) {
#ifdef _WIN32
    if (held->handle != INVALID_HANDLE_VALUE) {
        CloseHandle(held->handle);
    }
#else
    if (chmod(held->path, (mode_t)held->mode) != 0 && geteuid() != NOBODY_USER_ID) {
        fprintf(stderr, "could not give the access to %s back\n", held->path);
        test_failures++;
    }
    free(held->path);
#endif
}

static char *make_tree(const char *work_folder) {
    char *tree = path_join(work_folder, "tree");
    write_file(tree, "docs/VERSION", "tarn 2\n");
    write_file(tree, "docs/README.md", "A fixture docs tree.\n\n- [guide.md](guide.md) - the guide\n"
                                       "- [locked/](locked/) - a folder\n- [source/](source/) - the mirror\n");
    write_file(tree, "docs/guide.md", "# Guide\n\nHow it works.\n");
    write_file(tree, "docs/locked/README.md", "A folder.\n");
    write_file(tree, "docs/source/README.md", "The repo root.\n\n- [src/](src/) - the code\n");
    write_file(tree, "docs/source/src/README.md",
               "The code.\n\n<!-- generated: source-children -->\n<!-- end generated -->\n");
    write_file(tree, "src/a.c", "int a;\n");
    return tree;
}

/** The findings of rule alone, one `<path>:<line>` a line. */
static char *findings_of(const char *tree, int write, const char *rule) {
    check_options options;
    report out;
    char *kept = memory_copy_string("");
    size_t length = 0;
    size_t index;
    memset(&options, 0, sizeof options);
    options.write = write;
    report_init(&out);
    EXPECT_TRUE(check_tree(tree, &options, &out) == CHECK_DONE);
    for (index = 0; index < out.count; index++) {
        const report_entry *entry = &out.entries[index];
        if (strcmp(entry->rule, rule) == 0) {
            kept = memory_resize(kept, length + strlen(entry->path) + 32);
            length += (size_t)sprintf(kept + length, "%s:%zu\n", entry->path, entry->line);
        }
    }
    report_free(&out);
    return kept;
}

static void expect_denied(const char *work_folder, const char *relative, denied_access access, int write,
                          const char *rule, const char *expected) {
    char *tree = make_tree(work_folder);
    char *path = path_join(tree, relative);
    denial held;
    char *actual;
    deny(path, access, &held);
    actual = findings_of(tree, write, rule);
    allow(&held);
    EXPECT_TEXT(actual, expected);
    free(actual);
    free(path);
    free(tree);
}

static void unreadable_file_refused(const char *work_folder) {
    expect_denied(work_folder, "docs/guide.md", DENY_READING, 0, "file-unreadable", "docs/guide.md:0\n");
}

static void unreadable_folder_refused(const char *work_folder) {
    expect_denied(work_folder, "docs/locked", DENY_READING, 0, "folder-unreadable", "docs/locked:0\n");
}

static void unwritable_file_refused(const char *work_folder) {
    expect_denied(work_folder, "docs/source/src/README.md", DENY_WRITING, 1, "file-unwritable",
                  "docs/source/src/README.md:0\n");
}

int main(int argument_count, char **arguments) {
    static const test_case cases[] = {
        {"unreadable-file-refused", unreadable_file_refused},
        {"unreadable-folder-refused", unreadable_folder_refused},
        {"unwritable-file-refused", unwritable_file_refused},
    };
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
