#include "answer.h"
#include "test_assert.h"

#include <stdio.h>
#include <stdlib.h>

static char *json_of(const char *text) {
    FILE *out = tmpfile();
    char *written = calloc(1, 256);
    size_t length;
    if (out == NULL || written == NULL) {
        test_failures++;
        if (out != NULL) {
            fclose(out);
        }
        return written;
    }
    answer_write_json_string(text, out);
    rewind(out);
    length = fread(written, 1, 255, out);
    written[length] = '\0';
    fclose(out);
    return written;
}

/** A byte that is not UTF-8, such as Latin-1 in a file's name, must not make the whole answer unreadable as JSON. */
static void json_replaces_invalid_utf8(const char *work_folder) {
    char *written = json_of("a\xff" "b\xc3" "c\xe2\x82" "\xc3\xbc");
    (void)work_folder;
    EXPECT_TEXT(written, "\"a\xef\xbf\xbd" "b\xef\xbf\xbd" "c\xef\xbf\xbd" "\xc3\xbc\"");
    free(written);
}

static void json_keeps_valid_utf8(const char *work_folder) {
    char *written = json_of("\xc3\xbc" "ber \xe2\x82\xac \xf0\x9f\x98\x80");
    (void)work_folder;
    EXPECT_TEXT(written, "\"\xc3\xbc" "ber \xe2\x82\xac \xf0\x9f\x98\x80\"");
    free(written);
}

static const test_case cases[] = {
    {"json-replaces-invalid-utf8", json_replaces_invalid_utf8},
    {"json-keeps-valid-utf8", json_keeps_valid_utf8},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
