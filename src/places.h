#ifndef TARN_PLACES_H
#define TARN_PLACES_H

typedef enum { TARN_SYSTEM_WINDOWS, TARN_SYSTEM_MACOS, TARN_SYSTEM_LINUX } tarn_system;

/** The system and the environment variables the places are computed from, injected so a test can give any of them. */
typedef struct {
    tarn_system system;
    const char *(*lookup)(const void *context, const char *name);
    const void *context;
} tarn_environment;

/** The folder holding the index and the folder holding the config file, both under tarn's own name. */
typedef struct {
    char *cache;
    char *state;
} tarn_place_paths;

/** The system this program was built for, reading the real environment. */
tarn_environment tarn_environment_of_process(void);
/**
 * Computes the cache and machine-state places by the S-51 rule (spisor's home layout spec, section 2): TARN_CACHE and
 * TARN_STATE win on every system. Returns 0, or -1 when the variable a place derives from is unset or empty.
 */
int tarn_places(const tarn_environment *environment, tarn_place_paths *paths);
void tarn_place_paths_free(tarn_place_paths *paths);
/**
 * The system's temporary folder, which a CI runner points at its own: TEMP, else TMP, on Windows; TMPDIR, else /tmp,
 * elsewhere. NULL when Windows gives neither.
 */
char *tarn_temporary_folder(const tarn_environment *environment);

#endif
