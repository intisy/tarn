#ifndef TARN_LANGUAGES_H
#define TARN_LANGUAGES_H

/** The language a code file is written in, by its extension or name, or NULL for a file that is not code. */
const char *tarn_language_of(const char *path);

#include <stddef.h>

/** How many file suffixes the language table knows. */
size_t tarn_language_suffix_count(void);
/** The suffix at index, from 0 to tarn_language_suffix_count() - 1, with its language in language. */
const char *tarn_language_suffix(size_t index, const char **language);

/** The one language whose writes and reads the sink table extracts. */
#define TARN_LANGUAGE_WITH_SINKS "CMake"

#endif
