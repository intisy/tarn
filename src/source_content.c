#include "source_content.h"

#include "text.h"
#include "text_builder.h"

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

/** How many bytes the character at the start takes; `*is_broken` when they are none, which NUL is not either. */
static size_t read_character(const char *bytes, size_t length, int *is_broken) {
    size_t consumed = 1;
    *is_broken = bytes[0] == '\0' || !text_read_utf8(bytes, length, &consumed);
    return *is_broken ? 1 : consumed;
}

char *source_content_normalize(const char *bytes, size_t length, size_t *normalized_length) {
    text_builder text = {0};
    size_t position = skip_byte_order_mark(bytes, length);
    while (position < length) {
        const char *character = bytes + position;
        int is_broken;
        size_t consumed = read_character(character, length - position, &is_broken);
        position += consumed;
        if (is_broken) {
            text_builder_append_text(&text, SOURCE_CONTENT_BROKEN);
        } else if (character[0] == '\r' && position < length && bytes[position] == '\n') {
            continue;
        } else if (is_control(character, consumed) || is_direction_mark(character, consumed)) {
            text_builder_append_character(&text, ' ');
        } else {
            text_builder_append(&text, character, consumed);
        }
    }
    *normalized_length = text.length;
    return text_builder_take(&text);
}

int source_content_is_broken(const char *text, size_t length) {
    static const char broken[] = SOURCE_CONTENT_BROKEN;
    const char *end = text + length;
    while ((text = memchr(text, broken[0], (size_t)(end - text))) != NULL) {
        if (end - text >= (ptrdiff_t)(sizeof broken - 1) && memcmp(text, broken, sizeof broken - 1) == 0) {
            return 1;
        }
        text++;
    }
    return 0;
}
