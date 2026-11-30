#include "command.h"
#include "reading.h"

#include <stdlib.h>

static const char usage[] = "usage: tarn gaps [--json] [--all | --org <org> | --repo <repo>] "
                            "[--branch development|default]\n"
                            "lists every question tarn ask could answer with no fact and no section, oldest first; the "
                            "log stays on this machine.\n";

int command_gaps_run(int argument_count, char **arguments) {
    read_options options;
    read_context context;
    sqlite3_stmt *query;
    int result;
    if (!read_parse_options(argument_count, arguments, usage, 0, &options)) {
        return EXIT_BAD_USAGE;
    }
    if (options.word_count != 0) {
        fputs(usage, stderr);
        free((void *)options.words);
        return EXIT_BAD_USAGE;
    }
    result = read_open(&context, "gaps", &options);
    if (result != 0) {
        read_close(&context);
        return result;
    }
    query = read_prepare(&context, "SELECT asked_at, question, scope FROM gap ORDER BY asked_at, rowid");
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        answer_item *item = answer_add_item(&context.answer, "gap", 0);
        char day[11];
        read_format_day(sqlite3_column_int64(query, 0), day);
        answer_add_text(item, "asked", day, ANSWER_SHOW_VALUE);
        answer_add_text(item, "question", (const char *)sqlite3_column_text(query, 1), ANSWER_SHOW_VALUE);
        char *where = sqlite3_mprintf("in %s", (const char *)sqlite3_column_text(query, 2));
        answer_add_shown(item, "asked_in", (const char *)sqlite3_column_text(query, 2), where);
        sqlite3_free(where);
    }
    sqlite3_finalize(query);
    read_finish(&context, stdout);
    return 0;
}
