#ifndef TARN_SOURCE_CONTENT_H
#define TARN_SOURCE_CONTENT_H

#include <stddef.h>

/**
 * Text from outside as the reference reads it, the same whatever system wrote it: without a byte order mark, every line
 * end `\n`, and a space for each control character and each mark that turns the direction of the text around it, since
 * those can make a page read otherwise than its source. Returns NULL with the line at fault when a byte is NUL or not
 * UTF-8.
 */
char *source_content_normalize(const char *bytes, size_t length, size_t *normalized_length, size_t *bad_line);

#endif
