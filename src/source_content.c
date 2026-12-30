#include "source_content.h"

#include "memory.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

/** U+202A to U+202E and U+2066 to U+2069. */
static int is_direction_mark(const char *character, size_t length) {
    unsigned char last = (unsigned char)character[length - 1];
    if (length != 3 || (unsigned char)character[0] != 0xE2) {
        return 0;
    }
    return ((unsigned char)character[1] == 0x80 && last >= 0xAA && last <= 0xAE) ||
           ((unsigned char)character[1] == 0x81 && last >= 0xA6 && last <= 0xA9);
}

static int is_control(const char *character, size_t length) {
    unsigned char first = (unsigned char)character[0];
    if (length == 1) {
        return (first < 0x20 && first != '\n' && first != '\t') || first == 0x7F;
    }
    return length == 2 && first == 0xC2 && (unsigned char)character[1] < 0xA0;
}

static size_t skip_byte_order_mark(const char *bytes, size_t length) {
    return length >= 3 && memcmp(bytes, "\xef\xbb\xbf", 3) == 0 ? 3 : 0;
}

char *source_content_normalize(const char *bytes, size_t length, size_t *normalized_length, size_t *bad_line) {
    char *text = memory_allocate(length + 1);
    size_t position = skip_byte_order_mark(bytes, length);
    size_t written = 0;
    *bad_line = 1;
    while (position < length) {
        size_t consumed;
        if (bytes[position] == '\0' || !text_read_utf8(bytes + position, length - position, &consumed)) {
            free(text);
            return NULL;
        }
        if (bytes[position] == '\r' && position + 1 < length && bytes[position + 1] == '\n') {
            position++;
            continue;
        }
        if (is_control(bytes + position, consumed) || is_direction_mark(bytes + position, consumed)) {
            text[written++] = ' ';
        } else {
            memcpy(text + written, bytes + position, consumed);
            written += consumed;
        }
        *bad_line += bytes[position] == '\n';
        position += consumed;
    }
    text[written] = '\0';
    *normalized_length = written;
    return text;
}
