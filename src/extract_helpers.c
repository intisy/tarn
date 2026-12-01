#include "extract_helpers.h"

#include "memory.h"
#include "path.h"
#include "remote.h"

#include <stdlib.h>
#include <string.h>

char *extract_repo_target(const char *url) {
    tarn_remote remote;
    char *target = NULL;
    memset(&remote, 0, sizeof remote);
    tarn_remote_split_url(url, &remote);
    if (remote.account != NULL && remote.account[0] != '\0' && remote.repo_name != NULL &&
        remote.repo_name[0] != '\0') {
        target = memory_allocate(strlen(remote.account) + strlen(remote.repo_name) + 2);
        strcpy(target, remote.account);
        strcat(target, "/");
        strcat(target, remote.repo_name);
    }
    free(remote.host);
    free(remote.account);
    free(remote.repo_name);
    return target;
}

int extract_is_commit(const char *text) {
    size_t length = strlen(text);
    size_t index;
    if (length < 7 || length > 40) {
        return 0;
    }
    for (index = 0; index < length; index++) {
        char character = text[index];
        if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f'))) {
            return 0;
        }
    }
    return 1;
}

char *extract_token_text(const lexer_token *token) {
    return memory_copy_bytes(token->start, token->length);
}

int extract_path_named(const char *path, const char *name, const char *suffix) {
    const char *base = path_base_name(path);
    size_t length = strlen(base);
    if (name != NULL) {
        return strcmp(base, name) == 0;
    }
    return length > strlen(suffix) && strcmp(base + length - strlen(suffix), suffix) == 0;
}

char *extract_ref_note(const char *ref) {
    char *note;
    if (ref == NULL) {
        return memory_copy_string("no ref");
    }
    note = memory_allocate(strlen(ref) + 24);
    strcpy(note, "ref ");
    strcat(note, ref);
    strcat(note, ", not a commit");
    return note;
}
