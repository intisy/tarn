#ifndef TARN_REFERENCE_BUILD_H
#define TARN_REFERENCE_BUILD_H

#include "reference.h"
#include "report.h"

/** The most files a surface may name, and the most bytes they, and the pages made of them, may hold together. */
#define SURFACE_MAXIMUM_FILES 4096u
#define SURFACE_MAXIMUM_BYTES (64u * 1024u * 1024u)
#define SURFACE_MAXIMUM_PAGE_BYTES (256u * 1024u * 1024u)

/** The public surface of one repo, read. */
typedef struct {
    reference_file *files;
    size_t count;
} reference_surface;

/**
 * Reads every file the repo's settings name, a link in the file system never followed. Returns 1 when all were read;
 * each fault is refused in the report. The surface is to be freed on either answer.
 */
int reference_surface_read(const char *repo_root, report *out, reference_surface *surface);
void reference_surface_free(reference_surface *surface);
/**
 * Writes the pages into `reference/` below a folder, replacing those there and removing none. Every page is made before
 * the first is written. Returns 0 when one could not be made or written, with the reason in the report.
 */
int reference_surface_write(const reference_surface *surface, const char *output, report *out);

#endif
