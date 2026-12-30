#include "header_declarator.h"

#include "header_reader.h"
#include "memory.h"

#include <string.h>

static const char *const type_words[] = {"void",  "char",     "short",    "int",      "long",     "float",
                                         "double", "signed",   "unsigned", "_Bool",    "bool",     "_Complex",
                                         "const",  "volatile", "restrict", "_Atomic",  "struct",   "union",
                                         "enum",   "register", "static",   "__inline", "__inline__",
                                         "__int8", "__int16",  "__int32",  "__int64",  "__int128",
                                         "__signed__"};
static const char *const words_before_a_type[] = {"extern", "static",   "inline",   "const",   "volatile",
                                                  "typedef", "__inline", "register", "_Atomic", "__inline__",
                                                  "_Noreturn", "_Thread_local", "restrict", "__const", "__volatile__",
                                                  "__restrict", "__restrict__"};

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

int header_is_aggregate_word(const header_statement *statement, size_t index) {
    return header_statement_is(statement, index, "struct") || header_statement_is(statement, index, "union") ||
           header_statement_is(statement, index, "enum");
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

static int is_word_before_type(const lexer_token *token) {
    return is_one_of(token, words_before_a_type, sizeof words_before_a_type / sizeof words_before_a_type[0]);
}

int header_is_type_word(const lexer_token *token) {
    return is_type_word(token) || is_word_before_type(token);
}

/** Whether no type can have been named in [first, end) yet, where only words such as `extern` stand. */
static int is_before_type(const header_statement *statement, size_t first, size_t end) {
    for (; first < end; first++) {
        if (!is_word_before_type(header_statement_token(statement, first))) {
            return 0;
        }
    }
    return 1;
}

static int is_pointer_mark(const header_statement *statement, size_t index) {
    return header_statement_is(statement, index, "*") || header_statement_is(statement, index, "^");
}

/**
 * The last word of [first, end) that can be a name, a macro with brackets passed over, or REFERENCE_NONE. `doubtful` is
 * set when the word before it could be the name as well: that already follows a type.
 */
static size_t find_plain_name(const header_statement *statement, size_t first, size_t end, int has_type,
                              int *doubtful) {
    size_t index;
    size_t name = REFERENCE_NONE;
    size_t words = has_type ? 0 : 1;
    *doubtful = 0;
    for (index = first; index < end; index = header_statement_step(statement, index)) {
        if (is_pointer_mark(statement, index)) {
            name = REFERENCE_NONE;
            words = 1;
        } else if (is_identifier(statement, index) &&
                   (index + 1 == end || !header_statement_is(statement, index + 1, "("))) {
            int is_qualifier = is_word_before_type(header_statement_token(statement, index));
            int is_type = !is_qualifier && (is_type_word(header_statement_token(statement, index)) ||
                                            (index > first && header_is_aggregate_word(statement, index - 1)));
            int is_plain = !is_type && !is_qualifier;
            name = is_plain ? index : is_type ? REFERENCE_NONE : name;
            words = is_type ? 1 : words + is_plain;
            *doubtful = words > 2;
        }
    }
    return has_type && words < 2 ? REFERENCE_NONE : name;
}

/** What brackets hold, read as parameters; the one that says most last. */
typedef enum { LIST_NO_PARAMETERS, LIST_PLAIN, LIST_TYPED, LIST_NAMED } list_reading;

/** Whether [first, end) is one group in brackets, as what a macro such as `PARAMS((int a))` takes. */
static int is_one_group(const header_statement *statement, size_t first, size_t end) {
    return header_statement_is(statement, first, "(") && header_statement_step(statement, first) == end;
}

static int is_size_word(const header_statement *statement, size_t index) {
    return header_statement_is(statement, index, "sizeof") || header_statement_is(statement, index, "_Alignof") ||
           header_statement_is(statement, index, "alignof");
}

/** Reads [first, end) as one parameter: words, pointers and brackets that a word opens, or `...`. */
static list_reading read_as_parameter(const header_statement *statement, size_t first, size_t end) {
    list_reading reading = LIST_PLAIN;
    size_t index;
    int ignored;
    if (header_statement_is(statement, first, ".")) {
        return LIST_NAMED;
    }
    if (is_one_group(statement, first, end)) {
        return LIST_PLAIN;
    }
    if (first == end || !is_identifier(statement, first) || is_size_word(statement, first)) {
        return LIST_NO_PARAMETERS;
    }
    for (index = first; index < end; index = header_statement_step(statement, index)) {
        int is_pointer = is_pointer_mark(statement, index) ||
                         (is_opening(statement, index) && is_pointer_mark(statement, index + 1));
        if (!is_identifier(statement, index) && !is_opening(statement, index) && !is_pointer) {
            return LIST_NO_PARAMETERS;
        }
        if (is_pointer || header_is_type_word(header_statement_token(statement, index))) {
            reading = LIST_TYPED;
        }
    }
    return find_plain_name(statement, first, end, 1, &ignored) != REFERENCE_NONE ? LIST_NAMED : reading;
}

static int is_void_list(const header_statement *statement, size_t opening) {
    return header_statement_is(statement, opening + 1, "void") && header_statement_is(statement, opening + 2, ")");
}

/** What the brackets at an index hold, as the parameter that says most does; empty ones are those of a function. */
static list_reading read_list(const header_statement *statement, size_t opening) {
    size_t end = header_statement_step(statement, opening) - 1;
    size_t first = opening + 1;
    list_reading reading = first == end ? LIST_TYPED : LIST_PLAIN;
    while (first < end) {
        size_t comma = header_statement_find(statement, first, end, ",");
        list_reading parameter = read_as_parameter(statement, first, comma);
        if (parameter == LIST_NO_PARAMETERS) {
            return LIST_NO_PARAMETERS;
        }
        reading = parameter > reading ? parameter : reading;
        first = comma + 1;
    }
    return reading;
}

/** Whether the declarator goes on inside the group at `opening`, as in `(*name)(int)` and `(name)(int)`. */
static int holds_declarator(const header_statement *statement, size_t opening, size_t end) {
    size_t after = header_statement_step(statement, opening);
    int is_followed = after < end && header_statement_is(statement, after, "(");
    return is_followed || (is_pointer_mark(statement, opening + 1) &&
                           (after >= end || header_statement_is(statement, after, "[")));
}

/** Whether a macro may have taken the one word at `opening` as in `EXPORT(pond)(p)`, where nothing says no. */
static int is_name_doubtful(const header_statement *statement, size_t opening, size_t after) {
    list_reading reading = read_list(statement, after);
    int follows_word = opening > 0 && is_identifier(statement, opening - 1) &&
                       !header_is_type_word(header_statement_token(statement, opening - 1));
    return reading == LIST_NO_PARAMETERS || (reading == LIST_PLAIN && follows_word && after - opening == 3);
}

/** Reads the declarator in the group at `opening`. Before a parameter list its last word is the name. */
static header_declarator read_inside(const header_statement *statement, size_t opening, size_t end) {
    size_t after = header_statement_step(statement, opening);
    size_t first = opening + 1;
    int is_pointer = header_statement_find(statement, first, after - 1, "*") < after - 1 ||
                     header_statement_find(statement, first, after - 1, "^") < after - 1;
    int is_followed = after < end && header_statement_is(statement, after, "(");
    header_declarator inner = {REFERENCE_NONE, REFERENCE_NONE, 0, 1};
    if (is_followed && !is_pointer && is_name_doubtful(statement, opening, after)) {
        return inner;
    }
    inner = header_declarator_read(statement, first, after - 1, 0);
    if (inner.parameters == REFERENCE_NONE && is_followed) {
        inner.parameters = after;
        inner.is_function = !is_pointer;
        inner.is_ambiguous = inner.is_ambiguous && inner.name == REFERENCE_NONE;
    }
    return inner;
}

/** Where the declarator proper ends: before an initializer or the width of a bit field. */
static size_t declarator_end(const header_statement *statement, size_t first, size_t end) {
    size_t before_value = header_statement_find(statement, first, end, "=");
    return header_statement_find(statement, first, before_value, ":");
}

/** The brackets in a declarator that can be the parameters of a function: those that say most, the first of them. */
typedef struct {
    size_t opening;
    list_reading reading;
    size_t count;
} parameter_lists;

static void add_list(parameter_lists *lists, size_t opening, list_reading reading) {
    lists->count += reading != LIST_NO_PARAMETERS;
    if (reading > lists->reading) {
        lists->opening = opening;
        lists->reading = reading;
    }
}

/** Whether one word that may be a macro as well as the type is all that stands in [first, end). */
static int is_type_doubtful(const header_statement *statement, size_t first, size_t end) {
    size_t words = 0;
    for (; first < end; first++) {
        const lexer_token *token = header_statement_token(statement, first);
        if (is_pointer_mark(statement, first) || (is_type_word(token) && !is_word_before_type(token))) {
            return 0;
        }
        words += is_identifier(statement, first) && !is_word_before_type(token);
    }
    return words == 1;
}

/** Whether the chosen brackets may as well be those of a macro, beside another name or list. */
static int is_list_doubtful(const header_statement *statement, const parameter_lists *lists, size_t start, size_t end,
                            int has_type) {
    size_t name = lists->opening - 1;
    size_t after = header_statement_step(statement, lists->opening);
    int ignored;
    if (lists->reading == LIST_NAMED || is_void_list(statement, lists->opening)) {
        return 0;
    }
    if (lists->reading == LIST_TYPED) {
        return has_type && after < end && is_type_doubtful(statement, start, name);
    }
    return after < end || lists->count > 1 ||
           find_plain_name(statement, start, name, has_type, &ignored) != REFERENCE_NONE;
}

header_declarator header_declarator_read(const header_statement *statement, size_t first, size_t end, int has_type) {
    header_declarator result = {REFERENCE_NONE, REFERENCE_NONE, 0, 0};
    parameter_lists lists = {0, LIST_NO_PARAMETERS, 0};
    size_t opening;
    size_t start = first;
    int starts_after_macro = 0;
    end = declarator_end(statement, first, end);
    for (opening = header_statement_find(statement, first, end, "("); opening < end;
         opening = header_statement_find(statement, header_statement_step(statement, opening), end, "(")) {
        if (lists.count == 0 && holds_declarator(statement, opening, end)) {
            return read_inside(statement, opening, end);
        }
        if (opening == start || !is_identifier(statement, opening - 1)) {
            continue;
        }
        if (has_type && !starts_after_macro && is_before_type(statement, start, opening - 1)) {
            starts_after_macro = 1;
            start = header_statement_step(statement, opening);
            continue;
        }
        add_list(&lists, opening, read_list(statement, opening));
    }
    has_type = has_type && !starts_after_macro;
    if (lists.count == 0) {
        result.name = find_plain_name(statement, start, end, has_type, &result.is_ambiguous);
    } else if (is_list_doubtful(statement, &lists, start, end, has_type)) {
        result.is_ambiguous = 1;
    } else {
        size_t name = lists.opening - 1;
        result.name = is_type_word(header_statement_token(statement, name)) ? REFERENCE_NONE : name;
        result.parameters = lists.opening;
        result.is_function = 1;
    }
    return result;
}

int header_add_parameter(reference_entry *entry, source_text name) {
    if (entry->parameter_count == HEADER_MAXIMUM_LIST) {
        return 0;
    }
    entry->parameters = memory_make_room(entry->parameters, entry->parameter_count, &entry->parameter_capacity,
                                         sizeof *entry->parameters);
    entry->parameters[entry->parameter_count++] = name;
    return 1;
}

static int is_ellipsis(const header_statement *statement, size_t first, size_t end) {
    return end - first == 3 && header_statement_is(statement, first, ".");
}

static int read_parameter(const header_statement *statement, size_t first, size_t end, reference_entry *entry) {
    header_declarator declarator;
    size_t place = statement->places[first];
    source_text name = header_token_range(statement->tokens, place, place);
    if (is_ellipsis(statement, first, end)) {
        entry->is_variadic = 1;
        return 1;
    }
    if (is_one_group(statement, first, end)) {
        return 0;
    }
    declarator = header_declarator_read(statement, first, end, 1);
    if (declarator.is_ambiguous && declarator.name == REFERENCE_NONE) {
        return 0;
    }
    if (declarator.name != REFERENCE_NONE) {
        place = statement->places[declarator.name];
        name = header_token_range(statement->tokens, place, place);
    } else {
        name.length = 0;
    }
    return header_add_parameter(entry, name);
}

int header_parameters_read(const header_statement *statement, size_t opening, reference_entry *entry) {
    size_t end = header_statement_step(statement, opening) - 1;
    size_t first = opening + 1;
    if (is_void_list(statement, opening)) {
        return 1;
    }
    while (first < end) {
        size_t comma = header_statement_find(statement, first, end, ",");
        if (comma > first && !read_parameter(statement, first, comma, entry)) {
            return 0;
        }
        first = comma + 1;
    }
    return 1;
}
