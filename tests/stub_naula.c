/*
 * A stand-in for naula that the org listing cases put first on PATH: it appends its argument list to
 * TARN_STUB_NAULA_LOG, prints the file TARN_STUB_NAULA_ANSWER names, and exits with TARN_STUB_NAULA_EXIT (0 when unset).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argument_count, char **arguments) {
    const char *log_path = getenv("TARN_STUB_NAULA_LOG");
    const char *answer_path = getenv("TARN_STUB_NAULA_ANSWER");
    const char *exit_text = getenv("TARN_STUB_NAULA_EXIT");
    FILE *log = log_path != NULL ? fopen(log_path, "ab") : NULL;
    FILE *answer = answer_path != NULL ? fopen(answer_path, "rb") : NULL;
    char chunk[4096];
    size_t read;
    int index;
    for (index = 1; log != NULL && index < argument_count; index++) {
        fprintf(log, "%s%s", arguments[index], index + 1 < argument_count ? "|" : "\n");
    }
    if (log != NULL) {
        fclose(log);
    }
    while (answer != NULL && (read = fread(chunk, 1, sizeof chunk, answer)) > 0) {
        fwrite(chunk, 1, read, stdout);
    }
    if (answer != NULL) {
        fclose(answer);
    }
    return exit_text != NULL ? atoi(exit_text) : 0;
}
