#ifndef TARN_TEXT_BUILDER_H
#define TARN_TEXT_BUILDER_H

#include <stddef.h>

/** A text that grows at its end; starts zeroed, and `text` is NULL until something was appended. */
typedef struct {
    char *text;
    size_t length;
    size_t capacity;
} text_builder;

void text_builder_append(text_builder *builder, const char *bytes, size_t length);
void text_builder_append_text(text_builder *builder, const char *text);
void text_builder_append_character(text_builder *builder, char character);
void text_builder_append_repeated(text_builder *builder, char character, size_t count);
/** Hands the text over as a string the caller frees, never NULL, and leaves the builder empty. */
char *text_builder_take(text_builder *builder);
void text_builder_free(text_builder *builder);

#endif
