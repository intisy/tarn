#include "git_batch.h"

#include "directory.h"
#include "memory.h"
#include "process.h"

#include <stdlib.h>
#include <string.h>

static void tree_push(git_tree *tree, const char *path, const char *object, int gitlink) {
    git_tree_entry *entry;
    tree->items = memory_resize(tree->items, (tree->count + 1) * sizeof *tree->items);
    entry = &tree->items[tree->count++];
    entry->path = memory_copy_string(path);
    memcpy(entry->object, object, GIT_COMMIT_LENGTH);
    entry->object[GIT_COMMIT_LENGTH] = '\0';
    memcpy(entry->blob, entry->object, GIT_COMMIT_LENGTH + 1);
    entry->gitlink = gitlink;
}

/** One `<mode> blob <id>\t<path>` or `<mode> commit <id>\t<path>` record; anything else is skipped. */
static void read_tree_record(git_tree *tree, const char *record) {
    const char *type = strchr(record, ' ');
    const char *tab = strchr(record, '\t');
    int blob = type != NULL && strncmp(type + 1, "blob ", 5) == 0;
    int commit = type != NULL && strncmp(type + 1, "commit ", 7) == 0;
    const char *object = type == NULL ? NULL : type + (blob ? 6 : 8);
    if (tab == NULL || !(blob || commit) || tab < object || (size_t)(tab - object) != GIT_COMMIT_LENGTH) {
        return;
    }
    tree_push(tree, tab + 1, object, commit);
}

int git_tree_read(const char *checkout, const char *commit, git_tree *tree) {
    const char *arguments[] = {"git", "-C", checkout, "ls-tree", "-r", "-z", "--full-tree", commit, NULL};
    process_output output;
    size_t offset = 0;
    tree->items = NULL;
    tree->count = 0;
    if (process_run(arguments, NULL, &output) != 0) {
        process_output_free(&output);
        return -1;
    }
    while (offset < output.length) {
        size_t length = strlen(output.data + offset);
        read_tree_record(tree, output.data + offset);
        offset += length + 1;
    }
    process_output_free(&output);
    return 0;
}

void git_tree_free(git_tree *tree) {
    size_t index;
    for (index = 0; index < tree->count; index++) {
        free(tree->items[index].path);
    }
    free(tree->items);
    tree->items = NULL;
    tree->count = 0;
}

static int write_batch_input(const string_list *blobs, const char *input_path) {
    size_t total = 0;
    size_t index;
    char *content;
    int written;
    for (index = 0; index < blobs->count; index++) {
        total += strlen(blobs->items[index]) + 1;
    }
    content = memory_allocate(total + 1);
    total = 0;
    for (index = 0; index < blobs->count; index++) {
        size_t length = strlen(blobs->items[index]);
        memcpy(content + total, blobs->items[index], length);
        content[total + length] = '\n';
        total += length + 1;
    }
    written = directory_replace_file(input_path, content, total);
    free(content);
    return written;
}

/** Parses `<id> blob <size>\n<content>\n` records; returns -1 on any other header, such as `<id> missing`. */
static int hand_out_blobs(const process_output *output, git_blob_reader reader, void *context) {
    size_t offset = 0;
    while (offset < output->length) {
        const char *header = output->data + offset;
        const char *end = memchr(header, '\n', output->length - offset);
        char blob[GIT_COMMIT_LENGTH + 1];
        size_t size;
        if (end == NULL || (size_t)(end - header) < GIT_COMMIT_LENGTH + 7 ||
            strncmp(header + GIT_COMMIT_LENGTH, " blob ", 6) != 0) {
            return -1;
        }
        memcpy(blob, header, GIT_COMMIT_LENGTH);
        blob[GIT_COMMIT_LENGTH] = '\0';
        size = (size_t)strtoull(header + GIT_COMMIT_LENGTH + 6, NULL, 10);
        offset = (size_t)(end - output->data) + 1;
        if (offset + size > output->length) {
            return -1;
        }
        reader(context, blob, output->data + offset, size);
        offset += size + 1;
    }
    return 0;
}

int git_blobs_read(const char *checkout, const string_list *blobs, const char *input_path, git_blob_reader reader,
                   void *context) {
    const char *arguments[] = {"git", "-C", checkout, "cat-file", "--batch", NULL};
    process_output output;
    int result;
    if (blobs->count == 0) {
        return 0;
    }
    if (write_batch_input(blobs, input_path) != 0) {
        return -1;
    }
    if (process_run(arguments, input_path, &output) != 0) {
        process_output_free(&output);
        return -1;
    }
    result = hand_out_blobs(&output, reader, context);
    process_output_free(&output);
    return result;
}
