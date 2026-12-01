#include "emit.h"
#include "extract_helpers.h"
#include "extractor.h"
#include "lexer.h"
#include "memory.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

#define MAX_DEPTH 64

static int claims(const char *path) {
    return extract_path_named(path, "package.json", NULL);
}

static int is_dependency_section(const char *key) {
    return strcmp(key, "dependencies") == 0 || strcmp(key, "devDependencies") == 0 ||
           strcmp(key, "optionalDependencies") == 0 || strcmp(key, "peerDependencies") == 0;
}

/**
 * The repository URL of a git dependency (`github:a/b`, `git+https://...`, `git://...`, `a/b`), as a new string with
 * the ref after `#` cut off into ref, or NULL for a dependency that is no git source.
 */
static char *git_source(const char *value, char **ref) {
    const char *hash = strchr(value, '#');
    size_t length = hash != NULL ? (size_t)(hash - value) : strlen(value);
    char *source = memory_copy_bytes(value, length);
    char *url = NULL;
    *ref = hash != NULL && hash[1] != '\0' ? memory_copy_string(hash + 1) : NULL;
    if (text_starts_with(source, "github:")) {
        url = memory_allocate(strlen(source) + 20);
        strcpy(url, "https://github.com/");
        strcat(url, source + 7);
    } else if (text_starts_with(source, "git+")) {
        url = memory_copy_string(source + 4);
    } else if (text_starts_with(source, "git://") || text_starts_with(source, "git@")) {
        url = memory_copy_string(source);
    } else if (strchr(source, ':') == NULL && strchr(source, ' ') == NULL && strchr(source, '/') != NULL &&
               strchr(strchr(source, '/') + 1, '/') == NULL && source[0] != '.' && source[0] != '/' &&
               source[0] != '@' && source[0] != '~') {
        url = memory_allocate(strlen(source) + 20);
        strcpy(url, "https://github.com/");
        strcat(url, source);
    }
    free(source);
    if (url == NULL) {
        free(*ref);
        *ref = NULL;
    }
    return url;
}

static void emit_dependency(tarn_emit *emit, const lexer_token *name, const lexer_token *value) {
    char *dependency = extract_token_text(name);
    char *text = extract_token_text(value);
    char *ref;
    char *url = git_source(text, &ref);
    if (url != NULL) {
        char *target = extract_repo_target(url);
        int commit = ref != NULL && extract_is_commit(ref);
        char *note = commit ? NULL : extract_ref_note(ref);
        const char *values[5];
        values[0] = target != NULL ? target : url;
        values[1] = commit ? ref : NULL;
        values[2] = dependency;
        values[3] = note;
        values[4] = "exact";
        tarn_emit_fact(emit, "pins", name->line, values);
        free(target);
        free(note);
    }
    free(url);
    free(ref);
    free(text);
    free(dependency);
}

/**
 * Walks the JSON by its tokens, keeping the key each open object was the value of; a string member of a dependency
 * object directly under the top level is a dependency.
 */
static int extract(const tarn_source *source, tarn_emit *emit) {
    tarn_lexer lexer;
    lexer_token token;
    lexer_token key;
    char *keys[MAX_DEPTH];
    size_t depth = 0;
    int have_key = 0;
    int after_colon = 0;
    memset(keys, 0, sizeof keys);
    key.kind = TOKEN_END;
    lexer_init(&lexer, source->content, source->length, LEXER_C);
    for (token = lexer_next(&lexer); token.kind != TOKEN_END; token = lexer_next(&lexer)) {
        if (lexer_token_is(&token, "{") || lexer_token_is(&token, "[")) {
            if (depth < MAX_DEPTH) {
                keys[depth] = have_key && after_colon ? extract_token_text(&key) : memory_copy_string("");
            }
            depth++;
            have_key = after_colon = 0;
        } else if (lexer_token_is(&token, "}") || lexer_token_is(&token, "]")) {
            if (depth > 0) {
                depth--;
                if (depth < MAX_DEPTH) {
                    free(keys[depth]);
                    keys[depth] = NULL;
                }
            }
            have_key = after_colon = 0;
        } else if (lexer_token_is(&token, ":")) {
            after_colon = have_key;
        } else if (lexer_token_is(&token, ",")) {
            have_key = after_colon = 0;
        } else if (token.kind == TOKEN_STRING && !have_key) {
            key = token;
            have_key = 1;
        } else if (token.kind == TOKEN_STRING && after_colon) {
            if (depth == 2 && keys[1] != NULL && is_dependency_section(keys[1])) {
                emit_dependency(emit, &key, &token);
            }
            have_key = after_colon = 0;
        }
    }
    while (depth > 0) {
        depth--;
        if (depth < MAX_DEPTH) {
            free(keys[depth]);
        }
    }
    return 0;
}

const tarn_extractor tarn_extractor_package_pins = {"package_pins", claims, extract, TARN_READS_FILE_ONLY};
