#ifndef TARN_MEMORY_H
#define TARN_MEMORY_H

#include <stddef.h>

/** Every allocation in tarn goes through these; each aborts rather than returning NULL. */
void *memory_allocate(size_t size);
void *memory_resize(void *block, size_t size);
/** Makes room for one more item after `count` of them, doubling `capacity` when it is reached; returns the items. */
void *memory_make_room(void *items, size_t count, size_t *capacity, size_t item_size);
char *memory_copy_string(const char *text);
char *memory_copy_bytes(const char *bytes, size_t length);

#endif
