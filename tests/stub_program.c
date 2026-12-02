/*
 * A stand-in program the process tests copy where a lookup must or must not find it. It appends its argument list to
 * TARN_STUB_PROGRAM_LOG, then acts out its arguments in order: `--sleep` waits a minute, `--say <NAME>` prints
 * `<NAME>=<value>` or `<NAME> unset`, and `--to-error <text>` writes the text to standard error.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

static void append_file(const char *path, const char *text, size_t length) {
    FILE *file = path != NULL ? fopen(path, "ab") : NULL;
    if (file != NULL) {
        fwrite(text, 1, length, file);
        fclose(file);
    }
}

static void wait_a_minute(void) {
#ifdef _WIN32
    Sleep(60000);
#else
    sleep(60);
#endif
}

static void say(const char *name) {
    const char *value = getenv(name);
    if (value == NULL) {
        printf("%s unset\n", name);
    } else {
        printf("%s=%s\n", name, value);
    }
}

int main(int argument_count, char **arguments) {
    int index;
    for (index = 1; index < argument_count; index++) {
        append_file(getenv("TARN_STUB_PROGRAM_LOG"), arguments[index], strlen(arguments[index]));
        append_file(getenv("TARN_STUB_PROGRAM_LOG"), index + 1 < argument_count ? "|" : "\n", 1);
    }
    if (argument_count == 1) {
        append_file(getenv("TARN_STUB_PROGRAM_LOG"), "\n", 1);
    }
    for (index = 1; index < argument_count; index++) {
        if (strcmp(arguments[index], "--sleep") == 0) {
            fflush(stdout);
            wait_a_minute();
        } else if (strcmp(arguments[index], "--say") == 0 && index + 1 < argument_count) {
            say(arguments[++index]);
        } else if (strcmp(arguments[index], "--to-error") == 0 && index + 1 < argument_count) {
            fprintf(stderr, "%s\n", arguments[++index]);
        }
    }
    return 0;
}
