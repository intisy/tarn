#include "adopt.h"
#include "command.h"
#include "snapshot.h"
#include "upgrade.h"

#include <stdio.h>
#include <string.h>

static const char usage[] = "usage: tarn upgrade --standard-ref <commit> [--write] "
                            "[--snapshot <file> --repository <owner>/<name>] [<repo root>]\n"
                            "An org docs tree needs --snapshot and --repository, since its org-repos block renders "
                            "each repo's purpose from the snapshot; a repo docs tree takes neither.\n";

typedef struct {
    const char *repo_root;
    const char *snapshot_path;
    upgrade_options options;
} upgrade_command;

static int parse_upgrade_command(int argument_count, char **arguments, upgrade_command *parsed) {
    int index;
    memset(parsed, 0, sizeof *parsed);
    for (index = 1; index < argument_count; index++) {
        const char *argument = arguments[index];
        if (strcmp(argument, "--write") == 0) {
            parsed->options.write = 1;
        } else if (strcmp(argument, "--standard-ref") == 0 && command_has_value(index, argument_count)) {
            parsed->options.standard_ref = arguments[++index];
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
    return parsed->options.standard_ref != NULL && adopt_is_standard_ref(parsed->options.standard_ref) &&
           (parsed->snapshot_path == NULL) == (parsed->options.repository == NULL);
}

static int report_refusal(const upgrade_command *parsed, int result, const upgrade_outcome *outcome) {
    switch (result) {
    case UPGRADE_NOT_A_FOLDER:
        fprintf(stderr, "tarn: %s is not a folder\n%s", parsed->repo_root, usage);
        return EXIT_BAD_USAGE;
    case UPGRADE_SNAPSHOT_NEEDED:
    case UPGRADE_SNAPSHOT_REFUSED:
        fputs(usage, stderr);
        return EXIT_BAD_USAGE;
    case UPGRADE_REPOSITORY_UNKNOWN:
        fprintf(stderr, "tarn: the snapshot %s does not list %s\n", parsed->snapshot_path,
                parsed->options.repository);
        return EXIT_BAD_USAGE;
    case UPGRADE_NOT_A_TREE:
        fprintf(stderr, "tarn: %s has no docs/VERSION and no root VERSION reading tarn <n>, so there is nothing to "
                        "upgrade\n",
                parsed->repo_root);
        return EXIT_REFUSED;
    case UPGRADE_VERSION_NEWER:
        fprintf(stderr, "tarn: %s declares a version newer than this tarn knows\n", parsed->repo_root);
        return EXIT_REFUSED;
    default:
        fprintf(stderr, "tarn: %s cannot be written, and nothing after it was changed\n", outcome->blocking);
        return EXIT_REFUSED;
    }
}

static int run_upgrade(const upgrade_command *parsed) {
    upgrade_outcome outcome;
    int result;
    int exit_code = 0;
    size_t index;
    upgrade_outcome_init(&outcome);
    result = upgrade_tree(parsed->repo_root, &parsed->options, &outcome);
    for (index = 0; index < outcome.lines.count; index++) {
        printf("%s\n", outcome.lines.items[index]);
    }
    if (result != UPGRADE_DONE) {
        exit_code = report_refusal(parsed, result, &outcome);
    }
    upgrade_outcome_free(&outcome);
    return exit_code;
}

int command_upgrade_run(int argument_count, char **arguments) {
    upgrade_command parsed;
    repos_snapshot snapshot;
    int exit_code;
    if (!parse_upgrade_command(argument_count, arguments, &parsed)) {
        fputs(usage, stderr);
        return EXIT_BAD_USAGE;
    }
    if (parsed.snapshot_path == NULL) {
        return run_upgrade(&parsed);
    }
    if (!command_load_snapshot(parsed.snapshot_path, &snapshot)) {
        return EXIT_BAD_USAGE;
    }
    parsed.options.snapshot = &snapshot;
    exit_code = run_upgrade(&parsed);
    snapshot_free(&snapshot);
    return exit_code;
}
