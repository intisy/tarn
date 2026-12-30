#ifndef TARN_SOURCE_CONTENT_H
#define TARN_SOURCE_CONTENT_H

#include <stddef.h>

/** U+FFFD, what stands for a byte that is NUL or not UTF-8. */
#define SOURCE_CONTENT_BROKEN "\xef\xbf\xbd"

/**
 * Text from outside as the reference reads it, the same whatever system wrote it: without a byte order mark, every line
 * end `\n`, and a space for each control character and each mark that turns the direction of the text around it, since
 * those can make a page read otherwise than its source. SOURCE_CONTENT_BROKEN stands for each byte that is no text.
 */
char *source_content_normalize(const char *bytes, size_t length, size_t *normalized_length);
/** Whether a text holds SOURCE_CONTENT_BROKEN, so that it cannot be shown as it was written. */
int source_content_is_broken(const char *text, size_t length);

#endif
