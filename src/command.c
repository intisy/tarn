#include "command.h"

#include <stdio.h>
#include <string.h>

static const command commands[] = {
    {"check", command_check_run, "check a docs tree against the definitions"},
    {"adopt", command_adopt_run, "plan or write the files that start a repo or an org on the standard"},
    {"upgrade", command_upgrade_run, "plan or write the move of a docs tree to the version this tarn reads"},
    {"index", command_index_run, "index every org, sub-org and repo under the root into the cache place"},
    {"map", command_map_run, "every org, sub-org, group and repo in scope, one line each"},
    {"show", command_show_run, "one org, repo, folder, file or section, with names to show next"},
    {"open", command_open_run, "the path of an org, repo, folder, file or section to read"},
    {"ask", command_ask_run, "read words as a shape when one fits, and rank the sections that answer them"},
    {"query", command_query_run, "the facts and relations a pattern matches"},
    {"gaps", command_gaps_run, "the questions ask could not answer"},
    {"hosts", command_hosts_run, "list the repos of every account the remotes name, from the hosts, online"},
};

static const size_t command_count = sizeof commands / sizeof commands[0];

static void print_command_list(FILE *out) {
    size_t index;
    fputs("usage: tarn <command> [options]\ncommands:\n", out);
    for (index = 0; index < command_count; index++) {
        fprintf(out, "  %-8s %s\n", commands[index].name, commands[index].summary);
    }
}

static const command *find_command(const char *name) {
    size_t index;
    for (index = 0; index < command_count; index++) {
        if (strcmp(commands[index].name, name) == 0) {
            return &commands[index];
        }
    }
    return NULL;
}

int command_dispatch(int argument_count, char **arguments) {
    const command *found = argument_count >= 2 ? find_command(arguments[1]) : NULL;
    if (found == NULL) {
        if (argument_count >= 2) {
            fprintf(stderr, "tarn: %s is not a command\n", arguments[1]);
        }
        print_command_list(stderr);
        return EXIT_BAD_USAGE;
    }
    return found->run(argument_count - 1, arguments + 1);
}

int command_is_option(const char *argument) {
    return argument[0] == '-' && argument[1] != '\0';
}

int command_has_value(int index, int argument_count) {
    return index + 1 < argument_count;
}

int command_load_snapshot(const char *path, repos_snapshot *snapshot) {
    size_t bad_line;
    snapshot_status status = snapshot_load(path, snapshot, &bad_line);
    if (status == SNAPSHOT_UNREADABLE) {
        fprintf(stderr, "tarn: the snapshot %s cannot be read\n", path);
    } else if (status == SNAPSHOT_MALFORMED) {
        fprintf(stderr, "tarn: %s:%zu does not read <owner>/<name> <public|private> <follows|not|archived>\n", path,
                bad_line);
    } else if (status == SNAPSHOT_DUPLICATE) {
        fprintf(stderr, "tarn: %s:%zu lists a repo a second time\n", path, bad_line);
    }
    return status == SNAPSHOT_READ;
}
