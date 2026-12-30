#ifndef TARN_DIRECTORY_H
#define TARN_DIRECTORY_H

#include <stddef.h>

typedef struct {
    char *name;
    int is_directory;
} directory_entry;

/**
 * A folder's entries without `.` and `..`, sorted by byte order of name, names exactly as stored on disk.
 * @implNote A link to a folder (a symlink, or a junction on Windows) is listed as a non-folder, so no walk follows
 * it into a cycle.
 */
typedef struct {
    directory_entry *entries;
    size_t count;
} directory_listing;

int directory_list(const char *path, directory_listing *out);
void directory_listing_free(directory_listing *listing);
const directory_entry *directory_find(const directory_listing *listing, const char *name);
int directory_is_directory(const char *path);
/** Whether a path is a folder and no link to one. */
int directory_is_plain_directory(const char *path);
int directory_read_file(const char *path, char **content, size_t *length);
/** Creates one folder whose parent exists; returns 0 when it was created. */
int directory_make(const char *path);
/**
 * Creates one folder only its owner may enter: mode 0700 on POSIX whatever the umask; on Windows the folder inherits
 * the owner-only access of the user's temporary folder. Returns 0 when it was created.
 */
int directory_make_private(const char *path);
/** Creates a file that must not exist yet and writes content to it; returns 0 when all of it was written. */
int directory_create_file(const char *path, const char *content, size_t length);
/** Creates a folder and every missing parent; returns 0 when the folder exists afterwards. */
int directory_make_all(const char *path);
/** Writes content to a file, replacing whatever it held; returns 0 when all of it was written. */
int directory_replace_file(const char *path, const char *content, size_t length);
/** Gives a file another name in its folder, in place of any file of that name; returns 0 when it was done. */
int directory_rename_file(const char *path, const char *new_path);
/** Removes a file; returns 0 when it is gone afterwards, whether or not it existed. */
int directory_remove_file(const char *path);
/** Removes an empty folder; returns 0 when it was removed. */
int directory_remove_folder(const char *path);
int directory_is_file(const char *path);
/** Whether a path is a regular file and no link to one; `size` is set to its bytes. */
int directory_is_plain_file(const char *path, unsigned long long *size);
/** The working directory as a new string the caller frees, or NULL when it cannot be read. */
char *directory_working(void);
/** The time a file was last written, in seconds since 1970, or 0 when it does not exist. */
long long directory_modified_time(const char *path);

#endif
