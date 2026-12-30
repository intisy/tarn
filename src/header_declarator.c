#include "header_declarator.h"

#include "header_reader.h"
#include "memory.h"

#include <string.h>

static const char *const type_words[] = {"void",  "char",     "short",    "int",      "long",     "float",
                                         "double", "signed",   "unsigned", "_Bool",    "bool",     "_Complex",
                                         "const",  "volatile", "restrict", "_Atomic",  "struct",   "union",
                                         "enum",   "register", "static",   "__inline", "__inline__"};
static const char *const words_before_a_type[] = {"extern", "static",   "inline",   "const",   "volatile",
                                                  "typedef", "__inline", "register", "_Atomic", "__inline__",
                                                  "_Noreturn", "_Thread_local", "restrict"};

void header_statement_add(header_statement *statement, size_t place) {
    statement->places = memory_make_room(statement->places, statement->count, &statement->capacity,
                                         sizeof *statement->places);
    statement->places[statement->count++] = place;
}

const lexer_token *header_statement_token(const header_statement *statement, size_t index) {
    return header_token_at(statement->tokens, statement->places[index]);
}

int header_statement_is(const header_statement *statement, size_t index, const char *text) {
    return index < statement->count && header_token_is(statement->tokens, statement->places[index], text);
}

static int is_identifier(const header_statement *statement, size_t index) {
    return header_statement_token(statement, index)->kind == TOKEN_IDENTIFIER;
}

static int is_opening(const header_statement *statement, size_t index) {
    return header_statement_is(statement, index, "(") || header_statement_is(statement, index, "[") ||
           header_statement_is(statement, index, "{");
}

size_t header_statement_step(const header_statement *statement, size_t index) {
    size_t partner = statement->tokens->items[statement->places[index]].partner;
    size_t low = index + 1;
    size_t high = statement->count;
    if (!is_opening(statement, index)) {
        return index + 1;
    }
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (statement->places[middle] <= partner) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

size_t header_statement_find(const header_statement *statement, size_t first, size_t end, const char *text) {
    while (first < end && !header_statement_is(statement, first, text)) {
        first = header_statement_step(statement, first);
    }
    return first < end ? first : end;
}

static int is_one_of(const lexer_token *token, const char *const *words, size_t count) {
    size_t index;
    for (index = 0; index < count; index++) {
        if (lexer_token_is(token, words[index])) {
            return 1;
        }
    }
    return 0;
}

static int is_type_word(const lexer_token *token) {
    return is_one_of(token, type_words, sizeof type_words / sizeof type_words[0]);
}

int header_is_type_word(const lexer_token *token) {
    return is_type_word(token) || is_one_of(token, words_before_a_type,
                                            sizeof words_before_a_type / sizeof words_before_a_type[0]);
}

/** Whether no type can have been named in [first, end) yet, where only words such as `extern` stand. */
static int is_before_type(const header_statement *statement, size_t first, size_t end) {
    for (; first < end; first++) {
        if (!is_one_of(header_statement_token(statement, first), words_before_a_type,
                       sizeof words_before_a_type / sizeof words_before_a_type[0])) {
            return 0;
        }
    }
    return 1;
}

static int is_tag(const header_statement *statement, size_t first, size_t index) {
    return index > first && (header_statement_is(statement, index - 1, "struct") ||
                             header_statement_is(statement, index - 1, "union") ||
                             header_statement_is(statement, index - 1, "enum"));
}

/** The last word of [first, end) that can be a name, or REFERENCE_NONE. */
static size_t find_plain_name(const header_statement *statement, size_t first, size_t end, int has_type) {
    size_t index;
    size_t name = REFERENCE_NONE;
    for (index = first; index < end; index = header_statement_step(statement, index)) {
        if (is_identifier(statement, index)) {
            name = index;
        }
    }
    if (name == REFERENCE_NONE || is_type_word(header_statement_token(statement, name)) ||
        is_tag(statement, first, name) || (has_type && is_before_type(statement, first, name))) {
        return REFERENCE_NONE;
    }
    return name;
}

/** Whether the declarator goes on inside the group at `opening`, as in `(*name)(int)` and `(name)(int)`. */
static int holds_declarator(const header_statement *statement, size_t opening, size_t end) {
    size_t after = header_statement_step(statement, opening);
    int is_followed = after < end && header_statement_is(statement, after, "(");
    int is_pointer =
        header_statement_is(statement, opening + 1, "*") || header_statement_is(statement, opening + 1, "^");
    return is_followed || (is_pointer && (after >= end || header_statement_is(statement, after, "[")));
}

static header_declarator read_inside(const header_statement *statement, size_t opening, size_t end) {
    size_t after = header_statement_step(statement, opening);
    size_t first = opening + 1;
    int is_pointer = header_statement_find(statement, first, after - 1, "*") < after - 1 ||
                     header_statement_find(statement, first, after - 1, "^") < after - 1;
    header_declarator inner = header_declarator_read(statement, first, after - 1, 0);
    if (inner.parameters == REFERENCE_NONE && after < end && header_statement_is(statement, after, "(")) {
        inner.parameters = after;
        inner.is_function = !is_pointer;
    }
    return inner;
}

/** Where the declarator proper ends: before an initializer or the width of a bit field. */
static size_t declarator_end(const header_statement *statement, size_t first, size_t end) {
    size_t before_value = header_statement_find(statement, first, end, "=");
    return header_statement_find(statement, first, before_value, ":");
}

header_declarator header_declarator_read(const header_statement *statement, size_t first, size_t end, int has_type) {
    header_declarator result = {REFERENCE_NONE, REFERENCE_NONE, 0};
    size_t opening;
    size_t start = first;
    end = declarator_end(statement, first, end);
    for (opening = header_statement_find(statement, first, end, "("); opening < end;
         opening = header_statement_find(statement, header_statement_step(statement, opening), end, "(")) {
        if (holds_declarator(statement, opening, end)) {
            return read_inside(statement, opening, end);
        }
        if (opening == start || !is_identifier(statement, opening - 1)) {
            continue;
        }
        if (has_type && is_before_type(statement, start, opening - 1)) {
            has_type = 0;
            start = header_statement_step(statement, opening);
            continue;
        }
        result.name = find_plain_name(statement, start, opening, has_type);
        result.parameters = opening;
        result.is_function = 1;
        return result;
    }
    result.name = find_plain_name(statement, start, end, has_type);
    return result;
}

/** Whether a list that doubles its room each time is full at `count`: at nothing and at each power of two. */
static int is_full_at(size_t count) {
    return (count & (count - 1)) == 0;
}

int header_add_parameter(reference_entry *entry, source_text name, header_fault *fault) {
    if (entry->parameter_count == HEADER_MAXIMUM_LIST) {
        return header_fail(fault, name.line, "a list holds more than %u names", HEADER_MAXIMUM_LIST);
    }
    if (is_full_at(entry->parameter_count)) {
        size_t capacity = entry->parameter_count == 0 ? 1 : entry->parameter_count * 2;
        entry->parameters = memory_resize(entry->parameters, capacity * sizeof *entry->parameters);
    }
    entry->parameters[entry->parameter_count++] = name;
    return 1;
}

static int is_ellipsis(const header_statement *statement, size_t first, size_t end) {
    return end - first == 3 && header_statement_is(statement, first, ".");
}

static int read_parameter(const header_statement *statement, size_t first, size_t end, reference_entry *entry,
                          header_fault *fault) {
    header_declarator declarator;
    source_text name;
    if (is_ellipsis(statement, first, end)) {
        entry->is_variadic = 1;
        return 1;
    }
    declarator = header_declarator_read(statement, first, end, 1);
    if (declarator.name != REFERENCE_NONE) {
        size_t place = statement->places[declarator.name];
        name = header_token_range(statement->tokens, place, place);
    } else {
        name = header_token_range(statement->tokens, statement->places[first], statement->places[first]);
        name.length = 0;
    }
    return header_add_parameter(entry, name, fault);
}

parameters_result header_parameters_read(const header_statement *statement, size_t opening, reference_entry *entry,
                                         header_fault *fault) {
    size_t end = header_statement_step(statement, opening) - 1;
    size_t first = opening + 1;
    if (end - first == 1 && header_statement_is(statement, first, "void")) {
        return PARAMETERS_READ;
    }
    if (header_statement_is(statement, first, "(") && header_statement_step(statement, first) == end) {
        return PARAMETERS_HIDDEN;
    }
    while (first < end) {
        size_t comma = header_statement_find(statement, first, end, ",");
        if (comma > first && !read_parameter(statement, first, comma, entry, fault)) {
            return PARAMETERS_REFUSED;
        }
        first = comma + 1;
    }
    return PARAMETERS_READ;
}
