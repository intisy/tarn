#include "check.h"
#include "command.h"
#include "places.h"
#include "report.h"
#include "snapshot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char usage[] =
    "usage: tarn check [--quick] [--write] [--warn-only] [--snapshot <file> --repository <owner>/<name>] "
    "[<repo root>]\n"
    "--warn-only prints every finding, refused and warned, and exits 0 whatever was found.\n";

typedef struct {
    const char *repo_root;
    const char *snapshot_path;
    int warn_only;
    check_options options;
} check_command;

static int parse_check_command(int argument_count, char **arguments, check_command *parsed) {
    int index;
    memset(parsed, 0, sizeof *parsed);
    for (index = 1; index < argument_count; index++) {
        const char *argument = arguments[index];
        if (strcmp(argument, "--quick") == 0) {
            parsed->options.quick = 1;
        } else if (strcmp(argument, "--write") == 0) {
            parsed->options.write = 1;
        } else if (strcmp(argument, "--warn-only") == 0) {
            parsed->warn_only = 1;
        } else if (strcmp(argument, "--snapshot") == 0 && command_has_value(index, argument_count)) {
            parsed->snapshot_path = arguments[++index];
        } else if (strcmp(argument, "--repository") == 0 && command_has_value(index, argument_count)) {
            parsed->options.repository = arguments[++index];
        } else if (command_is_option(argument) || parsed->repo_root != NULL) {
            return 0;
        } else {
            parsed->repo_root = argument;
        }
    }
    if (parsed->repo_root == NULL) {
        parsed->repo_root = ".";
    }
    return (parsed->snapshot_path == NULL) == (parsed->options.repository == NULL);
}

/**
 * Checks with the check's own index in the system's temporary folder, so neither a local run nor CI ever opens the
 * cache place, and a check never depends on a developer's index (spec 5.7).
 */
static int run_check(check_command *parsed) {
    tarn_environment environment = tarn_environment_of_process();
    char *temporary_folder = tarn_temporary_folder(&environment);
    report out;
    int result;
    int exit_code;
    report_init(&out);
    parsed->options.temporary_folder = temporary_folder;
    result = check_tree(parsed->repo_root, &parsed->options, &out);
    free(temporary_folder);
    if (result == CHECK_NOT_A_FOLDER) {
        fprintf(stderr, "tarn: %s is not a folder\n%s", parsed->repo_root, usage);
    } else if (result == CHECK_REPOSITORY_UNKNOWN) {
        fprintf(stderr, "tarn: the snapshot %s does not list %s\n", parsed->snapshot_path, parsed->options.repository);
    }
    if (result != CHECK_DONE) {
        report_free(&out);
        return EXIT_BAD_USAGE;
    }
    report_write(&out, stdout);
    exit_code = parsed->warn_only ? 0 : report_exit_code(&out);
    report_free(&out);
    return exit_code;
}

int command_check_run(int argument_count, char **arguments) {
    check_command parsed;
    repos_snapshot snapshot;
    int exit_code;
    if (!parse_check_command(argument_count, arguments, &parsed)) {
        fputs(usage, stderr);
        return EXIT_BAD_USAGE;
    }
    if (parsed.snapshot_path == NULL) {
        return run_check(&parsed);
    }
    if (!command_load_snapshot(parsed.snapshot_path, &snapshot)) {
        return EXIT_BAD_USAGE;
    }
    parsed.options.snapshot = &snapshot;
    exit_code = run_check(&parsed);
    snapshot_free(&snapshot);
    return exit_code;
}
