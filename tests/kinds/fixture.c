#include "emit.h"
#include "extractor.h"

#include <string.h>

static int claims(const char *path) {
    size_t length = strlen(path);
    return length > 8 && strcmp(path + length - 8, ".fixture") == 0;
}

static int extract(const tarn_source *source, tarn_emit *emit) {
    size_t start = 0;
    size_t line = 1;
    size_t index;
    for (index = 0; index <= source->length; index++) {
        if (index == source->length || source->content[index] == '\n') {
            char word[64];
            const char *values[1];
            size_t end = index > start && source->content[index - 1] == '\r' ? index - 1 : index;
            size_t length = end - start < sizeof word - 1 ? end - start : sizeof word - 1;
            memcpy(word, source->content + start, length);
            word[length] = '\0';
            values[0] = word;
            if (length > 0) {
                tarn_emit_fact(emit, "fixture-kind", line, values);
            }
            start = index + 1;
            line++;
        }
    }
    return 0;
}

const tarn_extractor tarn_extractor_fixture = {"fixture", claims, extract, TARN_READS_FILE_ONLY};
