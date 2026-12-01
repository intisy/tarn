#include "places.h"

#include "memory.h"
#include "path.h"

#include <stdlib.h>
#include <string.h>

static const char *variable(const tarn_environment *environment, const char *name) {
    const char *value = environment->lookup(environment->context, name);
    return value != NULL && value[0] != '\0' ? value : NULL;
}

static char *under(const char *base, const char *relative) {
    return base == NULL ? NULL : path_join(base, relative);
}

static char *cache_by_system(const tarn_environment *environment) {
    const char *home = variable(environment, "HOME");
    const char *xdg_cache = variable(environment, "XDG_CACHE_HOME");
    switch (environment->system) {
    case TARN_SYSTEM_WINDOWS:
        return under(variable(environment, "LOCALAPPDATA"), "tarn/cache");
    case TARN_SYSTEM_MACOS:
        return under(home, "Library/Caches/tarn");
    default:
        return xdg_cache != NULL ? under(xdg_cache, "tarn") : under(home, ".cache/tarn");
    }
}

static char *state_by_system(const tarn_environment *environment) {
    const char *home = variable(environment, "HOME");
    const char *xdg_state = variable(environment, "XDG_STATE_HOME");
    switch (environment->system) {
    case TARN_SYSTEM_WINDOWS:
        return under(variable(environment, "LOCALAPPDATA"), "tarn");
    case TARN_SYSTEM_MACOS:
        return under(home, "Library/Application Support/tarn");
    default:
        return xdg_state != NULL ? under(xdg_state, "tarn") : under(home, ".local/state/tarn");
    }
}

static char *place_or_override(const tarn_environment *environment, const char *override,
                               char *(*by_system)(const tarn_environment *)) {
    const char *given = variable(environment, override);
    return given != NULL ? memory_copy_string(given) : by_system(environment);
}

int tarn_places(const tarn_environment *environment, tarn_place_paths *paths) {
    paths->cache = place_or_override(environment, "TARN_CACHE", cache_by_system);
    paths->state = place_or_override(environment, "TARN_STATE", state_by_system);
    if (paths->cache == NULL || paths->state == NULL) {
        tarn_place_paths_free(paths);
        return -1;
    }
    return 0;
}

char *tarn_temporary_folder(const tarn_environment *environment) {
    const char *folder;
    if (environment->system == TARN_SYSTEM_WINDOWS) {
        folder = variable(environment, "TEMP");
        folder = folder != NULL ? folder : variable(environment, "TMP");
        return folder != NULL ? memory_copy_string(folder) : NULL;
    }
    folder = variable(environment, "TMPDIR");
    return memory_copy_string(folder != NULL ? folder : "/tmp");
}

void tarn_place_paths_free(tarn_place_paths *paths) {
    free(paths->cache);
    free(paths->state);
    paths->cache = NULL;
    paths->state = NULL;
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define REMEMBERED_VARIABLES 16

typedef struct {
    char name[32];
    char *value;
} remembered_variable;

static char *utf8_variable(const char *name) {
    wchar_t wide_name[32];
    DWORD length;
    wchar_t *wide_value;
    char *value;
    int narrow_length;
    if (MultiByteToWideChar(CP_UTF8, 0, name, -1, wide_name, 32) == 0) {
        return NULL;
    }
    length = GetEnvironmentVariableW(wide_name, NULL, 0);
    if (length == 0) {
        return NULL;
    }
    wide_value = memory_allocate(length * sizeof *wide_value);
    GetEnvironmentVariableW(wide_name, wide_value, length);
    narrow_length = WideCharToMultiByte(CP_UTF8, 0, wide_value, -1, NULL, 0, NULL, NULL);
    value = memory_allocate((size_t)narrow_length);
    WideCharToMultiByte(CP_UTF8, 0, wide_value, -1, value, narrow_length, NULL, NULL);
    free(wide_value);
    return value;
}

/**
 * @implNote getenv answers in the ANSI code page, which cannot hold every user name, so each variable is read as UTF-16
 * and kept as UTF-8 for the life of the process.
 */
static const char *process_variable(const void *context, const char *name) {
    static remembered_variable remembered[REMEMBERED_VARIABLES];
    static size_t remembered_count = 0;
    size_t index;
    (void)context;
    for (index = 0; index < remembered_count; index++) {
        if (strcmp(remembered[index].name, name) == 0) {
            return remembered[index].value;
        }
    }
    if (remembered_count == REMEMBERED_VARIABLES || strlen(name) >= sizeof remembered[0].name) {
        return NULL;
    }
    strcpy(remembered[remembered_count].name, name);
    remembered[remembered_count].value = utf8_variable(name);
    return remembered[remembered_count++].value;
}
#else
static const char *process_variable(const void *context, const char *name) {
    (void)context;
    return getenv(name);
}
#endif

tarn_environment tarn_environment_of_process(void) {
    tarn_environment environment;
#if defined(_WIN32)
    environment.system = TARN_SYSTEM_WINDOWS;
#elif defined(__APPLE__)
    environment.system = TARN_SYSTEM_MACOS;
#else
    environment.system = TARN_SYSTEM_LINUX;
#endif
    environment.lookup = process_variable;
    environment.context = NULL;
    return environment;
}
