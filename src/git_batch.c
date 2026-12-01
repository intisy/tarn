#include "git_batch.h"

#include "directory.h"
#include "memory.h"
#include "path.h"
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

typedef enum { RECORD_OTHER, RECORD_BLOB, RECORD_COMMIT, RECORD_TREE } record_type;

/** One `<mode> <type> <id>\t<path>` record: its type, with object and path pointing into it. */
static record_type split_tree_record(const char *record, const char **object, const char **path) {
    static const char *const names[] = {"blob ", "commit ", "tree "};
    static const record_type types[] = {RECORD_BLOB, RECORD_COMMIT, RECORD_TREE};
    const char *type = strchr(record, ' ');
    const char *tab = strchr(record, '\t');
    size_t index;
    for (index = 0; type != NULL && tab != NULL && index < 3; index++) {
        size_t length = strlen(names[index]);
        if (strncmp(type + 1, names[index], length) == 0 && tab > type + 1 + length &&
            (size_t)(tab - (type + 1 + length)) == GIT_COMMIT_LENGTH) {
            *object = type + 1 + length;
            *path = tab + 1;
            return types[index];
        }
    }
    return RECORD_OTHER;
}

static void tree_init(git_tree *tree) {
    tree->items = NULL;
    tree->count = 0;
    string_list_init(&tree->unreadable);
}

static int list_tree(const char *checkout, const char *object, int recursive, process_output *output) {
    const char *arguments[] = {"git", "-C", checkout, "ls-tree", "-z", "--full-tree", object, NULL, NULL};
    if (recursive) {
        arguments[6] = "-r";
        arguments[7] = object;
    }
    if (process_run(arguments, NULL, output) != 0) {
        process_output_free(output);
        return -1;
    }
    return 0;
}

/**
 * Lists one folder and walks into each subfolder in git's order, so the entries come out as `ls-tree -r` gives them;
 * returns -1 when the folder itself cannot be read, and records a subfolder that cannot be.
 */
static int walk_folder(const char *checkout, const char *object, const char *prefix, git_tree *tree) {
    process_output output;
    size_t offset = 0;
    if (list_tree(checkout, object, 0, &output) != 0) {
        return -1;
    }
    while (offset < output.length) {
        const char *record = output.data + offset;
        const char *id = NULL;
        const char *name = NULL;
        record_type type = split_tree_record(record, &id, &name);
        offset += strlen(record) + 1;
        if (type != RECORD_OTHER) {
            char *path = path_join(prefix, name);
            char *subtree = memory_copy_bytes(id, GIT_COMMIT_LENGTH);
            if (type != RECORD_TREE) {
                tree_push(tree, path, id, type == RECORD_COMMIT);
            } else if (walk_folder(checkout, subtree, path, tree) != 0) {
                string_list_push(&tree->unreadable, subtree);
            }
            free(subtree);
            free(path);
        }
    }
    process_output_free(&output);
    return 0;
}

int git_tree_read(const char *checkout, const char *commit, git_tree *tree) {
    process_output output;
    size_t offset = 0;
    tree_init(tree);
    if (list_tree(checkout, commit, 1, &output) != 0) {
        return walk_folder(checkout, commit, "", tree);
    }
    while (offset < output.length) {
        const char *record = output.data + offset;
        const char *object = NULL;
        const char *path = NULL;
        record_type type = split_tree_record(record, &object, &path);
        if (type == RECORD_BLOB || type == RECORD_COMMIT) {
            tree_push(tree, path, object, type == RECORD_COMMIT);
        }
        offset += strlen(record) + 1;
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
    string_list_free(&tree->unreadable);
    tree->items = NULL;
    tree->count = 0;
}

static int write_batch_input(const string_list *blobs, size_t first, const char *input_path) {
    size_t total = 0;
    size_t index;
    char *content;
    int written;
    for (index = first; index < blobs->count; index++) {
        total += strlen(blobs->items[index]) + 1;
    }
    content = memory_allocate(total + 1);
    total = 0;
    for (index = first; index < blobs->count; index++) {
        size_t length = strlen(blobs->items[index]);
        memcpy(content + total, blobs->items[index], length);
        content[total + length] = '\n';
        total += length + 1;
    }
    written = directory_replace_file(input_path, content, total);
    free(content);
    return written;
}

/** Whether a header line, without its line end, is `<id> missing`: git found nothing it could read under the id. */
static int is_missing(const char *header, size_t length) {
    static const char missing[] = " missing";
    return length == GIT_COMMIT_LENGTH + sizeof missing - 1 && memcmp(header + GIT_COMMIT_LENGTH, missing,
                                                                       sizeof missing - 1) == 0;
}

/**
 * Parses `<id> blob <size>\n<content>\n` and `<id> missing\n` records in the order of blobs from first; returns how
 * many it took, stopping at a record cut short or of another form.
 */
static size_t hand_out_blobs(const process_output *output, const string_list *blobs, size_t first,
                             git_blob_reader reader, void *context, string_list *unreadable) {
    size_t offset = 0;
    size_t taken = 0;
    while (offset < output->length && first + taken < blobs->count) {
        const char *header = output->data + offset;
        const char *end = memchr(header, '\n', output->length - offset);
        char blob[GIT_COMMIT_LENGTH + 1];
        size_t size;
        if (end != NULL && is_missing(header, (size_t)(end - header))) {
            string_list_push(unreadable, blobs->items[first + taken]);
            offset = (size_t)(end - output->data) + 1;
            taken++;
            continue;
        }
        if (end == NULL || (size_t)(end - header) < GIT_COMMIT_LENGTH + 7 ||
            strncmp(header + GIT_COMMIT_LENGTH, " blob ", 6) != 0) {
            break;
        }
        memcpy(blob, header, GIT_COMMIT_LENGTH);
        blob[GIT_COMMIT_LENGTH] = '\0';
        size = (size_t)strtoull(header + GIT_COMMIT_LENGTH + 6, NULL, 10);
        offset = (size_t)(end - output->data) + 1;
        if (offset + size > output->length) {
            break;
        }
        reader(context, blob, output->data + offset, size);
        offset += size + 1;
        taken++;
    }
    return taken;
}

int git_blobs_read(const char *checkout, const string_list *blobs, const char *input_path, git_blob_reader reader,
                   void *context, string_list *unreadable) {
    const char *arguments[] = {"git", "-C", checkout, "cat-file", "--batch", NULL};
    size_t first = 0;
    int silent_stops = 0;
    while (first < blobs->count) {
        process_output output;
        size_t taken;
        if (write_batch_input(blobs, first, input_path) != 0) {
            return -1;
        }
        if (process_run(arguments, input_path, &output) == PROCESS_NOT_STARTED) {
            process_output_free(&output);
            return -1;
        }
        taken = hand_out_blobs(&output, blobs, first, reader, context, unreadable);
        process_output_free(&output);
        first += taken;
        if (first < blobs->count) {
            silent_stops = taken == 0 ? silent_stops + 1 : 0;
            if (silent_stops == 2) {
                return -1;
            }
            string_list_push(unreadable, blobs->items[first]);
            first++;
        }
    }
    return 0;
}
