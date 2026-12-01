#include "command.h"
#include "memory.h"
#include "path.h"
#include "reading.h"
#include "target.h"

#include <stdlib.h>
#include <string.h>

static const char usage[] = "usage: tarn open <org | repo | repo/folder | repo/file[#heading | :line]> [--json] "
                            "[--all | --org <org> | --repo <repo>] [--branch development|default]\n"
                            "prints the path to read; the file on disk is the working tree, which may differ from "
                            "the branch the index read.\n";

static void add_path(read_context *context, const tarn_target *target) {
    char *location = target->kind == TARGET_ORG ? memory_copy_string(target->key)
                                                : tarn_target_location(context, target->key);
    char *folder = path_join(context->root, location != NULL ? location : target->key);
    char *path = target->path != NULL ? path_join(folder, target->path) : memory_copy_string(folder);
    answer_item *item = answer_add_item(&context->answer, "path", 0);
    item->show_kind = 0;
    if (target->kind == TARGET_SECTION) {
        char *text = sqlite3_mprintf("%s:%lld", path, target->line);
        answer_add_shown(item, "path", path, text);
        answer_add_number(item, "line", target->line, ANSWER_SHOW_HIDDEN);
        sqlite3_free(text);
    } else {
        answer_add_text(item, "path", path, ANSWER_SHOW_VALUE);
    }
    free(path);
    free(folder);
    free(location);
}

int command_open_run(int argument_count, char **arguments) {
    read_options options;
    read_context context;
    tarn_target target;
    int result;
    if (!read_parse_options(argument_count, arguments, usage, 0, &options)) {
        return EXIT_BAD_USAGE;
    }
    if (options.word_count != 1) {
        fputs(usage, stderr);
        free((void *)options.words);
        return EXIT_BAD_USAGE;
    }
    options.target_name = options.words[0];
    memset(&target, 0, sizeof target);
    result = read_open(&context, "open", &options);
    if (result == 0) {
        result = tarn_target_resolve(&context, options.words[0], &target);
    }
    if (result != 0) {
        tarn_target_free(&target);
        read_close(&context);
        return result;
    }
    add_path(&context, &target);
    tarn_target_free(&target);
    read_finish(&context, stdout);
    return 0;
}
