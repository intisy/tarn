#include "text_builder.h"

#include "memory.h"

#include <stdlib.h>
#include <string.h>

void text_builder_append(text_builder *builder, const char *bytes, size_t length) {
    if (builder->length + length + 1 > builder->capacity) {
        builder->capacity = (builder->length + length + 1) * 2;
        builder->text = memory_resize(builder->text, builder->capacity);
    }
    if (length > 0) {
        memcpy(builder->text + builder->length, bytes, length);
    }
    builder->length += length;
    builder->text[builder->length] = '\0';
}

void text_builder_append_text(text_builder *builder, const char *text) {
    text_builder_append(builder, text, strlen(text));
}

void text_builder_append_character(text_builder *builder, char character) {
    text_builder_append(builder, &character, 1);
}

void text_builder_append_repeated(text_builder *builder, char character, size_t count) {
    for (; count > 0; count--) {
        text_builder_append_character(builder, character);
    }
}

char *text_builder_take(text_builder *builder) {
    char *text;
    text_builder_append(builder, "", 0);
    text = builder->text;
    memset(builder, 0, sizeof *builder);
    return text;
}

void text_builder_free(text_builder *builder) {
    free(builder->text);
    memset(builder, 0, sizeof *builder);
}
