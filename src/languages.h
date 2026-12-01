#ifndef TARN_LANGUAGES_H
#define TARN_LANGUAGES_H

/** The language a code file is written in, by its extension or name, or NULL for a file that is not code. */
const char *tarn_language_of(const char *path);

/** The one language whose writes and reads the sink table extracts. */
#define TARN_LANGUAGE_WITH_SINKS "CMake"

#endif
