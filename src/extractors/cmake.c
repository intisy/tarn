#include "emit.h"
#include "extract_helpers.h"
#include "extractor.h"
#include "lexer.h"
#include "memory.h"
#include "path.h"
#include "string_list.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

#define NOWHERE ((size_t)-1)
/** How many variables, calls and call sites one expression is followed through before it is left computed. */
#define MAX_DEPTH 8

/**
 * One command invocation: its name, the line it starts on, its arguments' texts and which were quoted, the function or
 * macro whose body holds it (NOWHERE at file level), and the innermost `if`, `foreach` or `while` branch it is in.
 */
typedef struct {
    char *name;
    size_t line;
    string_list arguments;
    unsigned char *quoted;
    size_t function;
    size_t block;
} cmake_command;

/**
 * A function or macro the file defines: its name, its parameters (after the name), the commands of its body from the
 * defining command at first to end, the branch its body opens, and whether it is a macro.
 */
typedef struct {
    const char *name;
    const string_list *parameters;
    size_t first;
    size_t end;
    size_t body_block;
    int is_macro;
} cmake_function;

/** The whole file as commands, its functions, and each branch's enclosing branch (NOWHERE for the file or body). */
typedef struct {
    cmake_command *commands;
    size_t command_count;
    cmake_function *functions;
    size_t function_count;
    size_t *block_parents;
    size_t block_count;
} cmake_file;

/** A function's parameters bound to the values one call passes. */
typedef struct {
    const cmake_function *function;
    const string_list *values;
} cmake_binding;

static const char sibling_note[] = "commit in a file tarn does not read";
static const char *const source_folders[] = {"CMAKE_SOURCE_DIR", "PROJECT_SOURCE_DIR", "CMAKE_CURRENT_SOURCE_DIR",
                                             "CMAKE_CURRENT_LIST_DIR"};
/** Commands that name a variable without assigning it. */
static const char *const reading_commands[] = {"if",     "elseif",  "else",       "endif",       "while",
                                               "endwhile", "message", "function",   "endfunction", "macro",
                                               "endmacro", "return",  "include_guard"};

static int claims(const char *path) {
    return extract_path_named(path, "CMakeLists.txt", NULL) || extract_path_named(path, NULL, ".cmake");
}

static int is_argument(const lexer_token *token) {
    return token->kind == TOKEN_IDENTIFIER || token->kind == TOKEN_WORD || token->kind == TOKEN_STRING ||
           token->kind == TOKEN_NUMBER;
}

static int is_named(const cmake_command *command, const char *name) {
    return text_equal_ignoring_case(command->name, name);
}

static int named_in(const cmake_command *command, const char *const *names, size_t count) {
    size_t index;
    for (index = 0; index < count; index++) {
        if (is_named(command, names[index])) {
            return 1;
        }
    }
    return 0;
}

static const char *argument(const cmake_command *command, size_t index) {
    return index < command->arguments.count ? command->arguments.items[index] : NULL;
}

/** Reads the arguments up to the parenthesis closing the command; nested parentheses are kept out of the list. */
static void read_arguments(tarn_lexer *lexer, cmake_command *command) {
    int depth = 1;
    lexer_token token;
    for (token = lexer_next(lexer); token.kind != TOKEN_END; token = lexer_next(lexer)) {
        if (lexer_token_is(&token, "(")) {
            depth++;
        } else if (lexer_token_is(&token, ")") && --depth == 0) {
            return;
        } else if (depth == 1 && is_argument(&token)) {
            char *text = extract_token_text(&token);
            string_list_push(&command->arguments, text);
            command->quoted = memory_resize(command->quoted, command->arguments.count);
            command->quoted[command->arguments.count - 1] = token.kind == TOKEN_STRING;
            free(text);
        }
    }
}

static size_t open_block(cmake_file *file, size_t parent) {
    file->block_parents = memory_resize(file->block_parents, (file->block_count + 1) * sizeof *file->block_parents);
    file->block_parents[file->block_count] = parent;
    return file->block_count++;
}

/** Tracks the branch and the body each command sits in; `else` and `elseif` start a new sibling branch. */
static void place_command(cmake_file *file, cmake_command *command, size_t *function, size_t *block,
                          size_t *outer_block) {
    command->function = *function;
    command->block = *block;
    if (is_named(command, "function") || is_named(command, "macro")) {
        cmake_function *defined;
        file->functions = memory_resize(file->functions, (file->function_count + 1) * sizeof *file->functions);
        defined = &file->functions[file->function_count];
        defined->name = argument(command, 0) != NULL ? argument(command, 0) : "";
        defined->parameters = &command->arguments;
        defined->first = file->command_count;
        defined->end = NOWHERE;
        defined->is_macro = is_named(command, "macro");
        *function = file->function_count++;
        *outer_block = *block;
        *block = open_block(file, NOWHERE);
        defined->body_block = *block;
    } else if ((is_named(command, "endfunction") || is_named(command, "endmacro")) && *function != NOWHERE) {
        file->functions[*function].end = file->command_count;
        *function = NOWHERE;
        *block = *outer_block;
        command->function = NOWHERE;
        command->block = *block;
    } else if (is_named(command, "if") || is_named(command, "foreach") || is_named(command, "while")) {
        *block = open_block(file, *block);
    } else if (is_named(command, "elseif") || is_named(command, "else")) {
        *block = open_block(file, file->block_parents[*block]);
    } else if (is_named(command, "endif") || is_named(command, "endforeach") || is_named(command, "endwhile")) {
        *block = file->block_parents[*block] != NOWHERE ? file->block_parents[*block] : *block;
    }
}

static void read_file(const tarn_source *source, cmake_file *file) {
    tarn_lexer lexer;
    lexer_token token;
    lexer_token previous;
    size_t function = NOWHERE;
    size_t outer_block = 0;
    size_t block;
    memset(file, 0, sizeof *file);
    block = open_block(file, NOWHERE);
    previous.kind = TOKEN_END;
    lexer_init(&lexer, source->content, source->length, LEXER_CMAKE);
    for (token = lexer_next(&lexer); token.kind != TOKEN_END; token = lexer_next(&lexer)) {
        if (lexer_token_is(&token, "(") && previous.kind == TOKEN_IDENTIFIER) {
            cmake_command command;
            command.name = extract_token_text(&previous);
            command.line = previous.line;
            command.quoted = NULL;
            string_list_init(&command.arguments);
            read_arguments(&lexer, &command);
            file->commands = memory_resize(file->commands, (file->command_count + 1) * sizeof *file->commands);
            file->commands[file->command_count] = command;
            place_command(file, &file->commands[file->command_count], &function, &block, &outer_block);
            file->command_count++;
            previous.kind = TOKEN_END;
            continue;
        }
        previous = token;
    }
    if (function != NOWHERE) {
        file->functions[function].end = file->command_count;
    }
    for (function = 0; function < file->function_count; function++) {
        file->functions[function].parameters = &file->commands[file->functions[function].first].arguments;
        file->functions[function].name = argument(&file->commands[file->functions[function].first], 0) != NULL
                                             ? argument(&file->commands[file->functions[function].first], 0)
                                             : "";
    }
}

static void free_file(cmake_file *file) {
    size_t index;
    for (index = 0; index < file->command_count; index++) {
        free(file->commands[index].name);
        free(file->commands[index].quoted);
        string_list_free(&file->commands[index].arguments);
    }
    free(file->commands);
    free(file->functions);
    free(file->block_parents);
}

/** Whether the branch of the command at setter encloses, or is, the branch of the command at user. */
static int dominates(const cmake_file *file, size_t setter, size_t user) {
    size_t block = file->commands[user].block;
    while (block != NOWHERE) {
        if (block == file->commands[setter].block) {
            return 1;
        }
        block = file->block_parents[block];
    }
    return 0;
}

static const cmake_function *function_named(const cmake_file *file, const char *name) {
    size_t index;
    for (index = 0; index < file->function_count; index++) {
        if (text_equal_ignoring_case(file->functions[index].name, name)) {
            return &file->functions[index];
        }
    }
    return NULL;
}

/** The value a `set(<variable> <value> [CACHE ...|PARENT_SCOPE])` gives, when it gives exactly one; else NULL. */
static const char *set_value(const cmake_command *command) {
    size_t count = command->arguments.count;
    size_t index;
    for (index = 1; index < count; index++) {
        if (!command->quoted[index] && (strcmp(command->arguments.items[index], "CACHE") == 0 ||
                                        strcmp(command->arguments.items[index], "PARENT_SCOPE") == 0)) {
            count = index;
        }
    }
    return count == 2 ? command->arguments.items[1] : NULL;
}

static int sets_variable(const cmake_command *command, const char *variable) {
    return is_named(command, "set") && argument(command, 0) != NULL && strcmp(argument(command, 0), variable) == 0;
}

static int sets_parent_scope(const cmake_command *command) {
    size_t index;
    for (index = 2; index < command->arguments.count; index++) {
        if (!command->quoted[index] && strcmp(command->arguments.items[index], "PARENT_SCOPE") == 0) {
            return 1;
        }
    }
    return 0;
}

/** Whether a command other than `set` may assign the variable: it carries the variable's name as a bare argument. */
static int may_assign(const cmake_command *command, const char *variable) {
    size_t index;
    if (is_named(command, "set") || named_in(command, reading_commands, sizeof reading_commands / sizeof *reading_commands)) {
        return 0;
    }
    for (index = 0; index < command->arguments.count; index++) {
        if (!command->quoted[index] && strcmp(command->arguments.items[index], variable) == 0) {
            return 1;
        }
    }
    return 0;
}

static char *evaluate(const cmake_file *file, const char *text, size_t at, const cmake_binding *binding, int depth);

/**
 * The value a call of a function defined in the file hands back for variable: the one unconditional `set(<variable>
 * ... PARENT_SCOPE)` of a function's body, or `set` of a macro's, read with the call's arguments bound.
 */
static char *returned_by_call(const cmake_file *file, size_t call, const char *variable, const cmake_binding *caller,
                              int depth) {
    const cmake_function *function = function_named(file, file->commands[call].name);
    size_t index;
    size_t found = NOWHERE;
    string_list values;
    cmake_binding binding;
    char *value;
    if (function == NULL) {
        return NULL;
    }
    for (index = function->first + 1; index < function->end; index++) {
        const cmake_command *command = &file->commands[index];
        if (sets_variable(command, variable) && (function->is_macro || sets_parent_scope(command))) {
            if (found != NOWHERE || command->block != function->body_block) {
                return NULL;
            }
            found = index;
        }
    }
    if (found == NOWHERE || set_value(&file->commands[found]) == NULL) {
        return NULL;
    }
    string_list_init(&values);
    for (index = 0; index < file->commands[call].arguments.count; index++) {
        char *argument_value = evaluate(file, file->commands[call].arguments.items[index], call, caller, depth + 1);
        string_list_push(&values, argument_value != NULL ? argument_value : file->commands[call].arguments.items[index]);
        free(argument_value);
    }
    binding.function = function;
    binding.values = &values;
    value = evaluate(file, set_value(&file->commands[found]), found, &binding, depth + 1);
    string_list_free(&values);
    return value;
}

/** The value of variable where the file sets it once, unconditionally, outside every function body; else NULL. */
static char *file_level_value(const cmake_file *file, const char *variable, int depth) {
    size_t index;
    size_t found = NOWHERE;
    for (index = 0; index < file->command_count; index++) {
        const cmake_command *command = &file->commands[index];
        if (command->function != NOWHERE) {
            continue;
        }
        if (may_assign(command, variable) || (sets_variable(command, variable) && found != NOWHERE)) {
            return NULL;
        }
        if (sets_variable(command, variable)) {
            found = index;
        }
    }
    if (found == NOWHERE || file->commands[found].block != 0 || set_value(&file->commands[found]) == NULL) {
        return NULL;
    }
    return evaluate(file, set_value(&file->commands[found]), found, NULL, depth + 1);
}

/**
 * The value of variable at the command at: the nearest assignment before it in the same body, when that assignment's
 * branch encloses the use; for a function body with none, the file level's. NULL when it cannot be told.
 */
static char *variable_value(const cmake_file *file, const char *variable, size_t at, const cmake_binding *binding,
                            int depth) {
    size_t function = file->commands[at].function;
    size_t index = at;
    if (binding != NULL) {
        size_t parameter;
        for (parameter = 1; parameter < binding->function->parameters->count; parameter++) {
            if (strcmp(binding->function->parameters->items[parameter], variable) == 0) {
                return parameter - 1 < binding->values->count
                           ? memory_copy_string(binding->values->items[parameter - 1])
                           : NULL;
            }
        }
    }
    while (index > 0) {
        const cmake_command *command = &file->commands[--index];
        if (function != NOWHERE && index == file->functions[function].first) {
            break;
        }
        if (command->function != function) {
            continue;
        }
        if (sets_variable(command, variable) && !(function != NOWHERE && sets_parent_scope(command))) {
            return dominates(file, index, at) && set_value(command) != NULL
                       ? evaluate(file, set_value(command), index, binding, depth + 1)
                       : NULL;
        }
        if (function_named(file, command->name) != NULL) {
            char *value = returned_by_call(file, index, variable, binding, depth);
            if (value != NULL) {
                if (dominates(file, index, at)) {
                    return value;
                }
                free(value);
                return NULL;
            }
        }
        if (may_assign(command, variable)) {
            return NULL;
        }
    }
    return function != NOWHERE ? file_level_value(file, variable, depth) : NULL;
}

static int is_source_folder(const char *variable) {
    size_t index;
    for (index = 0; index < sizeof source_folders / sizeof *source_folders; index++) {
        if (strcmp(source_folders[index], variable) == 0) {
            return 1;
        }
    }
    return 0;
}

static void append(char **result, size_t *length, const char *text, size_t added) {
    *result = memory_resize(*result, *length + added + 1);
    memcpy(*result + *length, text, added);
    *length += added;
    (*result)[*length] = '\0';
}

/**
 * The text with each `${<variable>}` the file determines replaced by its value; a source folder variable, and any
 * variable that cannot be told, is kept as written. Returns a new string.
 */
static char *evaluate(const cmake_file *file, const char *text, size_t at, const cmake_binding *binding, int depth) {
    char *result = NULL;
    size_t length = 0;
    const char *cursor = text;
    append(&result, &length, "", 0);
    while (*cursor != '\0') {
        const char *open = strstr(cursor, "${");
        const char *close = open != NULL ? strchr(open + 2, '}') : NULL;
        char *variable;
        char *value = NULL;
        if (close == NULL) {
            append(&result, &length, cursor, strlen(cursor));
            break;
        }
        append(&result, &length, cursor, (size_t)(open - cursor));
        variable = memory_copy_bytes(open + 2, (size_t)(close - open - 2));
        if (depth < MAX_DEPTH && !is_source_folder(variable) && strstr(variable, "${") == NULL) {
            value = variable_value(file, variable, at, binding, depth);
        }
        if (value != NULL) {
            append(&result, &length, value, strlen(value));
        } else {
            append(&result, &length, open, (size_t)(close - open + 1));
        }
        free(value);
        free(variable);
        cursor = close + 1;
    }
    return result;
}

static int is_computed(const char *path) {
    return strstr(path, "${") != NULL || strstr(path, "$<") != NULL;
}

/** Whether text still names a parameter of the function the command at sits in. */
static int names_a_parameter(const cmake_file *file, size_t at, const char *text) {
    size_t function = file->commands[at].function;
    size_t index;
    if (function == NOWHERE) {
        return 0;
    }
    for (index = 1; index < file->functions[function].parameters->count; index++) {
        char *reference = memory_allocate(strlen(file->functions[function].parameters->items[index]) + 4);
        int found;
        strcpy(reference, "${");
        strcat(reference, file->functions[function].parameters->items[index]);
        strcat(reference, "}");
        found = strstr(text, reference) != NULL;
        free(reference);
        if (found) {
            return 1;
        }
    }
    return 0;
}

/**
 * Every value an argument takes: one, or, where it still names a parameter of the function it sits in, one per call
 * of that function in the file, each read with the call's arguments bound.
 */
static void expansions_of(const cmake_file *file, const char *text, size_t at, string_list *values) {
    char *value = evaluate(file, text, at, NULL, 0);
    size_t function = file->commands[at].function;
    size_t call;
    int called = 0;
    string_list_init(values);
    if (!names_a_parameter(file, at, value)) {
        string_list_push(values, value);
        free(value);
        return;
    }
    for (call = 0; call < file->command_count; call++) {
        if (call != file->functions[function].first &&
            text_equal_ignoring_case(file->commands[call].name, file->functions[function].name)) {
            string_list arguments;
            cmake_binding binding;
            size_t index;
            char *bound;
            string_list_init(&arguments);
            for (index = 0; index < file->commands[call].arguments.count; index++) {
                char *argument_value = evaluate(file, file->commands[call].arguments.items[index], call, NULL, 1);
                string_list_push(&arguments, argument_value);
                free(argument_value);
            }
            binding.function = &file->functions[function];
            binding.values = &arguments;
            bound = evaluate(file, text, at, &binding, 1);
            if (!string_list_contains(values, bound)) {
                string_list_push(values, bound);
            }
            free(bound);
            string_list_free(&arguments);
            called = 1;
        }
    }
    if (!called) {
        string_list_push(values, value);
    }
    free(value);
}

static const char *resolution_of(int computed) {
    return computed ? "computed" : "exact";
}

static void emit_pin(tarn_emit *emit, size_t line, const char *target, const char *pinned, const char *path,
                     const char *note, int computed) {
    const char *values[5];
    values[0] = target;
    values[1] = pinned;
    values[2] = path;
    values[3] = note;
    values[4] = resolution_of(computed);
    tarn_emit_fact(emit, "pins", line, values);
}

typedef enum { FOLDER_IN_REPO, FOLDER_OUTSIDE, FOLDER_COMPUTED } folder_place;

/**
 * Where a source-relative path points: a folder of the repo, written relative to the repo root into folder; somewhere
 * outside it; or a place only CMake knows, when a variable other than a source folder or a generator expression is in
 * it.
 */
static folder_place repo_folder(const tarn_source *source, const char *written, char **folder) {
    static const char *const root_variables[] = {"${CMAKE_SOURCE_DIR}", "${PROJECT_SOURCE_DIR}"};
    static const char *const here_variables[] = {"${CMAKE_CURRENT_SOURCE_DIR}", "${CMAKE_CURRENT_LIST_DIR}"};
    char *here;
    const char *rest = written;
    char *joined;
    size_t index;
    int from_root = 0;
    int from_variable = 0;
    *folder = NULL;
    for (index = 0; index < 2; index++) {
        if (text_starts_with(written, root_variables[index])) {
            rest = written + strlen(root_variables[index]);
            from_root = from_variable = 1;
        } else if (text_starts_with(written, here_variables[index])) {
            rest = written + strlen(here_variables[index]);
            from_variable = 1;
        }
    }
    if (from_variable && rest[0] == '/') {
        rest++;
    }
    if (is_computed(rest)) {
        return FOLDER_COMPUTED;
    }
    if (!from_variable && (rest[0] == '/' || (rest[0] != '\0' && rest[1] == ':'))) {
        return FOLDER_OUTSIDE;
    }
    here = path_parent(source->path);
    joined = path_join(from_root ? "" : here, rest);
    *folder = path_normalize(joined);
    free(joined);
    free(here);
    return *folder != NULL ? FOLDER_IN_REPO : FOLDER_OUTSIDE;
}

static char *without_trailing_slash(const char *text) {
    size_t length = strlen(text);
    while (length > 0 && text[length - 1] == '/') {
        length--;
    }
    return memory_copy_bytes(text, length);
}

/** One `add_subdirectory` folder: a sibling checkout outside the tree is a pin, a computed one is named as such. */
static void read_subdirectory_value(const tarn_source *source, size_t line, const char *written, const char *value,
                                    tarn_emit *emit) {
    char *folder;
    char *trimmed = without_trailing_slash(value);
    folder_place place = repo_folder(source, value, &folder);
    if (place == FOLDER_COMPUTED) {
        char *expression = without_trailing_slash(written);
        emit_pin(emit, line, expression, NULL, written, NULL, 1);
        free(expression);
    } else if (place == FOLDER_OUTSIDE || !source->tracks_folder(source->tree, folder)) {
        emit_pin(emit, line, path_base_name(trimmed), NULL, value, sibling_note, 0);
    }
    free(trimmed);
    free(folder);
}

static void read_add_subdirectory(const tarn_source *source, const cmake_file *file, size_t at, tarn_emit *emit) {
    const cmake_command *command = &file->commands[at];
    const char *written = argument(command, 0);
    string_list values;
    size_t index;
    if (written == NULL) {
        tarn_emit_unread(emit);
        return;
    }
    expansions_of(file, written, at, &values);
    for (index = 0; index < values.count; index++) {
        read_subdirectory_value(source, command->line, written, values.items[index], emit);
    }
    string_list_free(&values);
}

/** The value after keyword among the arguments, or NULL. */
static const char *keyword_value(const cmake_command *command, const char *keyword) {
    size_t index;
    for (index = 0; index + 1 < command->arguments.count; index++) {
        if (strcmp(command->arguments.items[index], keyword) == 0) {
            return command->arguments.items[index + 1];
        }
    }
    return NULL;
}

static void read_fetch_content(const cmake_command *command, tarn_emit *emit) {
    const char *name = argument(command, 0);
    const char *url = keyword_value(command, "GIT_REPOSITORY");
    const char *tag = keyword_value(command, "GIT_TAG");
    char *target;
    char *note = NULL;
    if (name == NULL || url == NULL) {
        return;
    }
    target = is_computed(url) ? memory_copy_string(url) : extract_repo_target(url);
    if (tag == NULL || !extract_is_commit(tag)) {
        note = extract_ref_note(tag);
    }
    emit_pin(emit, command->line, target != NULL ? target : name, note == NULL ? tag : NULL, name, note,
             is_computed(url));
    free(target);
    free(note);
}

/**
 * A file target: each value the file determines for it, exact when no variable is left in it, with the expression
 * as written in `via` when a variable was replaced; else the expression as written, computed.
 */
static void emit_file(const cmake_file *file, size_t at, const char *kind, const char *written, tarn_emit *emit) {
    string_list values;
    size_t index;
    int computed_emitted = 0;
    expansions_of(file, written, at, &values);
    for (index = 0; index < values.count; index++) {
        const char *value = values.items[index];
        int computed = is_computed(value);
        const char *fields[5];
        if (computed && computed_emitted++) {
            continue;
        }
        fields[0] = computed ? written : value;
        fields[1] = resolution_of(computed);
        fields[2] = NULL;
        fields[3] = NULL;
        fields[4] = !computed && strcmp(value, written) != 0 ? written : NULL;
        tarn_emit_fact(emit, kind, file->commands[at].line, fields);
    }
    string_list_free(&values);
}

/** `file(CONFIGURE OUTPUT <file> CONTENT ...)` writes its output. */
static void read_file_configure(const cmake_file *file, size_t at, tarn_emit *emit) {
    const char *output = keyword_value(&file->commands[at], "OUTPUT");
    if (output == NULL) {
        tarn_emit_unread(emit);
        return;
    }
    emit_file(file, at, "writes-file", output, emit);
}

/** `file(COPY|INSTALL <sources>... DESTINATION <folder> ...)` reads each source and writes into the folder. */
static void read_file_copy(const cmake_file *file, size_t at, tarn_emit *emit) {
    const cmake_command *command = &file->commands[at];
    const char *destination = keyword_value(command, "DESTINATION");
    size_t index;
    if (destination == NULL) {
        tarn_emit_unread(emit);
        return;
    }
    for (index = 1; index < command->arguments.count && strcmp(command->arguments.items[index], "DESTINATION") != 0;
         index++) {
        emit_file(file, at, "reads-file", command->arguments.items[index], emit);
    }
    emit_file(file, at, "writes-file", destination, emit);
}

/** `file(COPY_FILE <source> <destination> ...)` reads the one and writes the other. */
static void read_file_copy_file(const cmake_file *file, size_t at, tarn_emit *emit) {
    const char *source = argument(&file->commands[at], 1);
    const char *destination = argument(&file->commands[at], 2);
    if (source == NULL || destination == NULL) {
        tarn_emit_unread(emit);
        return;
    }
    emit_file(file, at, "reads-file", source, emit);
    emit_file(file, at, "writes-file", destination, emit);
}

static void read_file_command(const cmake_file *file, size_t at, tarn_emit *emit) {
    const cmake_command *command = &file->commands[at];
    const char *mode = argument(command, 0);
    const char *target = argument(command, 1);
    if (mode == NULL || target == NULL) {
        return;
    }
    if (strcmp(mode, "WRITE") == 0 || strcmp(mode, "APPEND") == 0) {
        emit_file(file, at, "writes-file", target, emit);
    } else if (strcmp(mode, "READ") == 0 || strcmp(mode, "STRINGS") == 0) {
        emit_file(file, at, "reads-file", target, emit);
    } else if (strcmp(mode, "CONFIGURE") == 0) {
        read_file_configure(file, at, emit);
    } else if (strcmp(mode, "COPY") == 0 || strcmp(mode, "INSTALL") == 0) {
        read_file_copy(file, at, emit);
    } else if (strcmp(mode, "COPY_FILE") == 0) {
        read_file_copy_file(file, at, emit);
    }
}

static void read_configure_file(const cmake_file *file, size_t at, tarn_emit *emit) {
    const cmake_command *command = &file->commands[at];
    const char *input = argument(command, 0);
    const char *output = argument(command, 1);
    if (input == NULL || output == NULL) {
        tarn_emit_unread(emit);
        return;
    }
    emit_file(file, at, "reads-file", input, emit);
    emit_file(file, at, "writes-file", output, emit);
}

static void read_command(const tarn_source *source, const cmake_file *file, size_t at, tarn_emit *emit) {
    const cmake_command *command = &file->commands[at];
    if (is_named(command, "add_subdirectory")) {
        read_add_subdirectory(source, file, at, emit);
    } else if (is_named(command, "FetchContent_Declare")) {
        read_fetch_content(command, emit);
    } else if (is_named(command, "file")) {
        read_file_command(file, at, emit);
    } else if (is_named(command, "configure_file")) {
        read_configure_file(file, at, emit);
    }
}

/**
 * Reads the whole file first, so a variable `set` once in it or handed back by a function it defines is replaced
 * before a path is judged: an `add_subdirectory(${checkout})` names its folder rather than being left computed.
 */
static int extract(const tarn_source *source, tarn_emit *emit) {
    cmake_file file;
    size_t index;
    read_file(source, &file);
    for (index = 0; index < file.command_count; index++) {
        read_command(source, &file, index, emit);
    }
    free_file(&file);
    return 0;
}

const tarn_extractor tarn_extractor_cmake = {"cmake", claims, extract, TARN_READS_FOLDERS};
