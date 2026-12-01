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

/** One command invocation: its name, the line it starts on, and its arguments' texts. */
typedef struct {
    char *name;
    size_t line;
    string_list arguments;
} cmake_command;

static const char sibling_note[] = "commit in a file tarn does not read";

static int claims(const char *path) {
    return extract_path_named(path, "CMakeLists.txt", NULL) || extract_path_named(path, NULL, ".cmake");
}

static int is_argument(const lexer_token *token) {
    return token->kind == TOKEN_IDENTIFIER || token->kind == TOKEN_WORD || token->kind == TOKEN_STRING ||
           token->kind == TOKEN_NUMBER;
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
            free(text);
        }
    }
}

static int is_named(const cmake_command *command, const char *name) {
    return text_equal_ignoring_case(command->name, name);
}

static const char *argument(const cmake_command *command, size_t index) {
    return index < command->arguments.count ? command->arguments.items[index] : NULL;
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

static int is_computed(const char *path) {
    return strstr(path, "${") != NULL || strstr(path, "$<") != NULL;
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

static void read_add_subdirectory(const tarn_source *source, const cmake_command *command, tarn_emit *emit) {
    const char *written = argument(command, 0);
    char *folder;
    char *trimmed;
    folder_place place;
    size_t length;
    if (written == NULL) {
        tarn_emit_unread(emit);
        return;
    }
    place = repo_folder(source, written, &folder);
    length = strlen(written);
    while (length > 0 && written[length - 1] == '/') {
        length--;
    }
    trimmed = memory_copy_bytes(written, length);
    if (place == FOLDER_COMPUTED) {
        emit_pin(emit, command->line, trimmed, NULL, written, NULL, 1);
    } else if (place == FOLDER_OUTSIDE || !source->tracks_folder(source->tree, folder)) {
        emit_pin(emit, command->line, path_base_name(trimmed), NULL, written, sibling_note, 0);
    }
    free(trimmed);
    free(folder);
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

static void emit_file(tarn_emit *emit, const char *kind, size_t line, const char *target) {
    const char *values[5];
    values[0] = target;
    values[1] = resolution_of(is_computed(target));
    values[2] = NULL;
    values[3] = NULL;
    values[4] = NULL;
    tarn_emit_fact(emit, kind, line, values);
}

static void read_file_command(const cmake_command *command, tarn_emit *emit) {
    const char *mode = argument(command, 0);
    const char *target = argument(command, 1);
    if (mode == NULL || target == NULL) {
        return;
    }
    if (strcmp(mode, "WRITE") == 0 || strcmp(mode, "APPEND") == 0) {
        emit_file(emit, "writes-file", command->line, target);
    } else if (strcmp(mode, "READ") == 0 || strcmp(mode, "STRINGS") == 0) {
        emit_file(emit, "reads-file", command->line, target);
    }
}

static void read_configure_file(const cmake_command *command, tarn_emit *emit) {
    const char *input = argument(command, 0);
    const char *output = argument(command, 1);
    if (input == NULL || output == NULL) {
        tarn_emit_unread(emit);
        return;
    }
    emit_file(emit, "reads-file", command->line, input);
    emit_file(emit, "writes-file", command->line, output);
}

static void read_command(const tarn_source *source, const cmake_command *command, tarn_emit *emit) {
    if (is_named(command, "add_subdirectory")) {
        read_add_subdirectory(source, command, emit);
    } else if (is_named(command, "FetchContent_Declare")) {
        read_fetch_content(command, emit);
    } else if (is_named(command, "file")) {
        read_file_command(command, emit);
    } else if (is_named(command, "configure_file")) {
        read_configure_file(command, emit);
    }
}

static int extract(const tarn_source *source, tarn_emit *emit) {
    tarn_lexer lexer;
    lexer_token token;
    lexer_token previous;
    previous.kind = TOKEN_END;
    lexer_init(&lexer, source->content, source->length, LEXER_CMAKE);
    for (token = lexer_next(&lexer); token.kind != TOKEN_END; token = lexer_next(&lexer)) {
        if (lexer_token_is(&token, "(") && previous.kind == TOKEN_IDENTIFIER) {
            cmake_command command;
            command.name = extract_token_text(&previous);
            command.line = previous.line;
            string_list_init(&command.arguments);
            read_arguments(&lexer, &command);
            read_command(source, &command, emit);
            free(command.name);
            string_list_free(&command.arguments);
            previous.kind = TOKEN_END;
            continue;
        }
        previous = token;
    }
    return 0;
}

const tarn_extractor tarn_extractor_cmake = {"cmake", claims, extract, TARN_READS_FOLDERS};
