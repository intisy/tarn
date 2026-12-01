#include "emit.h"
#include "extractor.h"
#include "memory.h"
#include "string_list.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

/** One `key: value` line of a workflow, its list item and its mapping parent; a line inside a block scalar is none. */
typedef struct {
    size_t indent;
    char *key;
    char *value;
    size_t line;
    size_t parent;
    size_t item;
} yaml_entry;

typedef struct {
    yaml_entry *items;
    size_t count;
} yaml_entries;

#define NO_PARENT ((size_t)-1)

static int claims(const char *path) {
    size_t length = strlen(path);
    const char *name = path + strlen(".github/workflows/");
    return text_starts_with(path, ".github/workflows/") && strchr(name, '/') == NULL &&
           ((length > 4 && strcmp(path + length - 4, ".yml") == 0) ||
            (length > 5 && strcmp(path + length - 5, ".yaml") == 0));
}

/** The line without a trailing comment, a carriage return or trailing blanks; quotes protect a `#`. */
static size_t content_length(const char *line, size_t length) {
    size_t index;
    char quote = '\0';
    for (index = 0; index < length; index++) {
        char character = line[index];
        if (quote != '\0') {
            quote = character == quote ? '\0' : quote;
        } else if (character == '"' || character == '\'') {
            quote = character;
        } else if (character == '#' && (index == 0 || line[index - 1] == ' ' || line[index - 1] == '\t')) {
            break;
        }
    }
    while (index > 0 && (line[index - 1] == ' ' || line[index - 1] == '\t' || line[index - 1] == '\r')) {
        index--;
    }
    return index;
}

static char *unquoted(const char *text, size_t length) {
    if (length >= 2 && (text[0] == '"' || text[0] == '\'') && text[length - 1] == text[0]) {
        return memory_copy_bytes(text + 1, length - 2);
    }
    return memory_copy_bytes(text, length);
}

/** The key of a mapping line `key:` or `key: value`, its length, or 0 when the line is not one. */
static size_t key_length(const char *text, size_t length) {
    size_t index;
    for (index = 0; index < length; index++) {
        char character = text[index];
        if (character == ':' && (index + 1 == length || text[index + 1] == ' ')) {
            return index;
        }
        if (character == ' ' || character == '"' || character == '\'' || character == '{' || character == '[') {
            return 0;
        }
    }
    return 0;
}

static size_t parent_of(const yaml_entries *entries, size_t indent) {
    size_t index = entries->count;
    while (index > 0) {
        index--;
        if (entries->items[index].indent < indent) {
            return index;
        }
    }
    return NO_PARENT;
}

/** The list item of an entry: a new one after `- `, else that of the last entry at its indent under its parent. */
static size_t item_of(const yaml_entries *entries, size_t indent, size_t parent, int dashed, size_t *counter) {
    size_t index = entries->count;
    if (dashed) {
        return ++*counter;
    }
    while (index > 0) {
        index--;
        if (entries->items[index].indent == indent && entries->items[index].parent == parent) {
            return entries->items[index].item;
        }
        if (entries->items[index].indent < indent) {
            break;
        }
    }
    return 0;
}

static int is_block_scalar(const char *value) {
    return value[0] == '|' || value[0] == '>';
}

static void add_entry(yaml_entries *entries, size_t indent, const char *text, size_t length, size_t line, int dashed,
                      size_t *counter) {
    size_t key = key_length(text, length);
    size_t value_start = key + 1;
    yaml_entry *entry;
    if (key == 0) {
        return;
    }
    while (value_start < length && text[value_start] == ' ') {
        value_start++;
    }
    entries->items = memory_resize(entries->items, (entries->count + 1) * sizeof *entries->items);
    entry = &entries->items[entries->count];
    entry->indent = indent;
    entry->key = unquoted(text, key);
    entry->value = unquoted(text + value_start, length > value_start ? length - value_start : 0);
    entry->line = line;
    entry->parent = parent_of(entries, indent);
    entry->item = item_of(entries, indent, entry->parent, dashed, counter);
    entries->count++;
}

/** Reads every mapping line, skipping block scalars' bodies, lists of plain values and anything else. */
static void read_entries(const tarn_source *source, yaml_entries *entries) {
    const char *at = source->content;
    const char *end = source->content + source->length;
    size_t line = 1;
    size_t counter = 0;
    size_t block_indent = NO_PARENT;
    entries->items = NULL;
    entries->count = 0;
    if (source->length >= 3 && memcmp(at, "\xef\xbb\xbf", 3) == 0) {
        at += 3;
    }
    for (; at < end; line++) {
        const char *line_end = memchr(at, '\n', (size_t)(end - at));
        size_t length = line_end != NULL ? (size_t)(line_end - at) : (size_t)(end - at);
        size_t indent = 0;
        size_t content;
        int dashed = 0;
        while (indent < length && at[indent] == ' ') {
            indent++;
        }
        content = content_length(at, length);
        if (content > indent && block_indent != NO_PARENT && indent <= block_indent) {
            block_indent = NO_PARENT;
        }
        if (content > indent && block_indent == NO_PARENT) {
            while (content > indent + 1 && at[indent] == '-' && at[indent + 1] == ' ') {
                dashed = 1;
                indent += 2;
                while (indent < content && at[indent] == ' ') {
                    indent++;
                }
            }
            add_entry(entries, indent, at + indent, content - indent, line, dashed, &counter);
            if (entries->count > 0 && entries->items[entries->count - 1].line == line &&
                is_block_scalar(entries->items[entries->count - 1].value)) {
                block_indent = indent;
            }
        }
        at = line_end != NULL ? line_end + 1 : end;
    }
}

static void free_entries(yaml_entries *entries) {
    size_t index;
    for (index = 0; index < entries->count; index++) {
        free(entries->items[index].key);
        free(entries->items[index].value);
    }
    free(entries->items);
}

static int is_expression(const char *value) {
    return strstr(value, "${{") != NULL;
}

static void append_input(char **inputs, const yaml_entry *entry) {
    const char *value = is_block_scalar(entry->value) ? "..." : entry->value;
    size_t length = *inputs != NULL ? strlen(*inputs) : 0;
    *inputs = memory_resize(*inputs, length + strlen(entry->key) + strlen(value) + 4);
    if (length == 0) {
        (*inputs)[0] = '\0';
    } else {
        strcat(*inputs, ", ");
    }
    strcat(*inputs, entry->key);
    strcat(*inputs, "=");
    strcat(*inputs, value);
}

/** The `with:` inputs beside a `uses:` entry as `key=value, ...`, NULL for none; a flow mapping is unread. */
static char *inputs_beside(const yaml_entries *entries, size_t uses, tarn_emit *emit) {
    const yaml_entry *call = &entries->items[uses];
    char *inputs = NULL;
    size_t index;
    for (index = 0; index < entries->count; index++) {
        const yaml_entry *with = &entries->items[index];
        size_t child;
        if (with->parent != call->parent || with->item != call->item || with->indent != call->indent ||
            strcmp(with->key, "with") != 0) {
            continue;
        }
        if (with->value[0] != '\0') {
            tarn_emit_unread(emit);
            continue;
        }
        for (child = index + 1; child < entries->count; child++) {
            if (entries->items[child].parent == index) {
                append_input(&inputs, &entries->items[child]);
            }
        }
    }
    return inputs;
}

static void emit_call(const yaml_entries *entries, size_t uses, tarn_emit *emit) {
    const yaml_entry *entry = &entries->items[uses];
    const char *value = entry->value;
    const char *at_sign;
    char *workflow;
    char *ref;
    char *inputs;
    const char *values[3];
    if (is_expression(value)) {
        tarn_emit_unread(emit);
        return;
    }
    if (strstr(value, ".github/workflows/") == NULL) {
        return;
    }
    if (text_starts_with(value, "./")) {
        value += 2;
    }
    at_sign = strrchr(value, '@');
    workflow = at_sign != NULL ? memory_copy_bytes(value, (size_t)(at_sign - value)) : memory_copy_string(value);
    ref = at_sign != NULL ? memory_copy_string(at_sign + 1) : NULL;
    inputs = inputs_beside(entries, uses, emit);
    values[0] = workflow;
    values[1] = ref;
    values[2] = inputs;
    tarn_emit_fact(emit, "calls-workflow", entry->line, values);
    free(workflow);
    free(ref);
    free(inputs);
}

static int is_name_character(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == '_' || character == '-';
}

static void emit_variable(const char *name, const char *passed_to, size_t line, string_list *emitted,
                          tarn_emit *emit) {
    const char *values[2];
    if (string_list_contains(emitted, name)) {
        return;
    }
    string_list_push(emitted, name);
    values[0] = name;
    values[1] = passed_to;
    tarn_emit_fact(emit, "reads-env", line, values);
}

/** Each `secrets.<name>` and `vars.<name>` inside a `${{ ... }}` expression of a value, as the name alone. */
static void emit_expression_names(const char *value, const char *passed_to, size_t line, string_list *emitted,
                                  tarn_emit *emit) {
    static const char *const contexts[] = {"secrets.", "vars."};
    const char *open = strstr(value, "${{");
    while (open != NULL) {
        const char *close = strstr(open, "}}");
        const char *end = close != NULL ? close : open + strlen(open);
        const char *at;
        for (at = open + 3; at < end; at++) {
            size_t index;
            for (index = 0; index < sizeof contexts / sizeof *contexts; index++) {
                size_t length = strlen(contexts[index]);
                if ((size_t)(end - at) > length && strncmp(at, contexts[index], length) == 0 &&
                    !is_name_character(at[-1]) && at[-1] != '.') {
                    const char *name = at + length;
                    size_t name_length = 0;
                    while (name + name_length < end && is_name_character(name[name_length])) {
                        name_length++;
                    }
                    if (name_length > 0) {
                        char *copy = memory_copy_bytes(name, name_length);
                        emit_variable(copy, passed_to, line, emitted, emit);
                        free(copy);
                    }
                }
            }
        }
        open = close != NULL ? strstr(close, "${{") : NULL;
    }
}

/**
 * A mapping that hands values on, `env:`, `with:` or a reusable call's `secrets:`: each `${{ secrets.X }}` or
 * `${{ vars.X }}` in its values is read as X, and an `env:` key is a variable too; each is recorded with the workflow
 * or action the same job or step `uses:`, which the values are passed to. A `secrets: inherit` names nothing;
 * an inline `env:` mapping is counted as unread.
 */
/**
 * The `uses:` beside a mapping, in the same job or step, as written without a leading `./`: the reusable workflow or
 * the action its values are passed to, or NULL.
 */
static const char *uses_beside(const yaml_entries *entries, size_t map) {
    const yaml_entry *mapping = &entries->items[map];
    size_t index;
    for (index = 0; index < entries->count; index++) {
        const yaml_entry *entry = &entries->items[index];
        if (index != map && entry->parent == mapping->parent && entry->item == mapping->item &&
            entry->indent == mapping->indent && strcmp(entry->key, "uses") == 0 && entry->value[0] != '\0') {
            return text_starts_with(entry->value, "./") ? entry->value + 2 : entry->value;
        }
    }
    return NULL;
}

static void emit_passed_names(const yaml_entries *entries, size_t map, tarn_emit *emit) {
    int is_environment = strcmp(entries->items[map].key, "env") == 0;
    const char *passed_to = uses_beside(entries, map);
    size_t child;
    if (entries->items[map].value[0] != '\0') {
        if (is_environment) {
            tarn_emit_unread(emit);
        }
        return;
    }
    for (child = map + 1; child < entries->count; child++) {
        const yaml_entry *entry = &entries->items[child];
        string_list emitted;
        if (entry->parent != map) {
            continue;
        }
        string_list_init(&emitted);
        if (is_environment) {
            emit_variable(entry->key, passed_to, entry->line, &emitted, emit);
        }
        emit_expression_names(entry->value, passed_to, entry->line, &emitted, emit);
        string_list_free(&emitted);
    }
}

static int extract(const tarn_source *source, tarn_emit *emit) {
    yaml_entries entries;
    size_t index;
    read_entries(source, &entries);
    for (index = 0; index < entries.count; index++) {
        if (strcmp(entries.items[index].key, "uses") == 0) {
            emit_call(&entries, index, emit);
        } else if (strcmp(entries.items[index].key, "env") == 0 || strcmp(entries.items[index].key, "with") == 0 ||
                   strcmp(entries.items[index].key, "secrets") == 0) {
            emit_passed_names(&entries, index, emit);
        }
    }
    free_entries(&entries);
    return 0;
}

const tarn_extractor tarn_extractor_workflow = {"workflow", claims, extract, TARN_READS_FILE_ONLY};
