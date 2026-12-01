#ifndef TARN_COMMAND_H
#define TARN_COMMAND_H

#include "snapshot.h"

#define EXIT_REFUSED 1
#define EXIT_BAD_USAGE 2

/** Runs one command; arguments[0] is the command's own name, as argv[0] is the program's. */
typedef int (*command_function)(int argument_count, char **arguments);

typedef struct {
    const char *name;
    command_function run;
    const char *summary;
} command;

/** Runs the command arguments[1] names, or prints the command list and returns EXIT_BAD_USAGE. */
int command_dispatch(int argument_count, char **arguments);

int command_is_option(const char *argument);
int command_has_value(int index, int argument_count);
/** Loads a repos snapshot, printing why it cannot be used; returns 1 when it was read. */
int command_load_snapshot(const char *path, repos_snapshot *snapshot);

int command_check_run(int argument_count, char **arguments);
int command_adopt_run(int argument_count, char **arguments);
int command_upgrade_run(int argument_count, char **arguments);
int command_index_run(int argument_count, char **arguments);
int command_map_run(int argument_count, char **arguments);
int command_show_run(int argument_count, char **arguments);
int command_open_run(int argument_count, char **arguments);
int command_ask_run(int argument_count, char **arguments);
int command_query_run(int argument_count, char **arguments);
int command_gaps_run(int argument_count, char **arguments);
int command_hosts_run(int argument_count, char **arguments);

#endif
