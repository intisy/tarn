#include "adopt.h"
#include "command.h"
#include "snapshot.h"

#include <stdio.h>
#include <string.h>

static const char usage[] =
    "usage: tarn adopt <repo|org> --standard-ref <commit> [--write] "
    "[--snapshot <file> --repository <owner>/<name>] [<repo root>]\n";

/** `--snapshot` and `--repository` are required for an org, which fills its org-repos block, and refused for a repo. */
typedef struct {
    const char *repo_root;
    const char *snapshot_path;
    adopt_options options;
} adopt_command;

static int parse_adopt_kind(const char *argument, adopt_kind *kind) {
    if (strcmp(argument, "repo") == 0) {
        *kind = ADOPT_REPO;
        return 1;
    }
    if (strcmp(argument, "org") == 0) {
        *kind = ADOPT_ORG;
        return 1;
    }
    return 0;
}

static int parse_adopt_arguments(int argument_count, char **arguments, adopt_command *parsed) {
    int index;
    for (index = 2; index < argument_count; index++) {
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
    return 1;
}

static int parse_adopt_command(int argument_count, char **arguments, adopt_command *parsed) {
    int has_snapshot;
    memset(parsed, 0, sizeof *parsed);
    if (argument_count < 2 || !parse_adopt_kind(arguments[1], &parsed->options.kind) ||
        !parse_adopt_arguments(argument_count, arguments, parsed)) {
        return 0;
    }
    if (parsed->repo_root == NULL) {
        parsed->repo_root = ".";
    }
    has_snapshot = parsed->snapshot_path != NULL;
    return parsed->options.standard_ref != NULL && adopt_is_standard_ref(parsed->options.standard_ref) &&
           has_snapshot == (parsed->options.repository != NULL) &&
           has_snapshot == (parsed->options.kind == ADOPT_ORG);
}

static int report_adopt_refusal(const adopt_command *parsed, int result, const adopt_outcome *outcome) {
    int as_repo = parsed->options.kind == ADOPT_REPO;
    if (result == ADOPT_NOT_A_FOLDER) {
        fprintf(stderr, "tarn: %s is not a folder\n%s", parsed->repo_root, usage);
        return EXIT_BAD_USAGE;
    }
    if (result == ADOPT_REPOSITORY_UNKNOWN) {
        fprintf(stderr, "tarn: the snapshot %s does not list %s\n", parsed->snapshot_path,
                parsed->options.repository);
        return EXIT_BAD_USAGE;
    }
    if (result == ADOPT_VERSION_FOREIGN) {
        fprintf(stderr, "tarn: %s/%s exists and does not read tarn <n>, so it cannot become the version file\n",
                parsed->repo_root, outcome->blocking);
        return EXIT_REFUSED;
    }
    if (result == ADOPT_CASE_DIFFERS) {
        fprintf(stderr, "tarn: %s/%s exists only under another case, so adoption cannot write into it\n",
                parsed->repo_root, outcome->blocking);
        return EXIT_REFUSED;
    }
    if (result == ADOPT_RECORD_IN_PUBLIC_TREE) {
        fprintf(stderr, "tarn: %s/%s is a record, and a public org docs tree holds none\n", parsed->repo_root,
                outcome->blocking);
        return EXIT_REFUSED;
    }
    fprintf(stderr, "tarn: %s is already %s, so it cannot adopt as %s\n", parsed->repo_root,
            as_repo ? "an org docs tree (VERSION)" : "a repo docs tree (docs/VERSION)", as_repo ? "a repo" : "an org");
    return EXIT_REFUSED;
}

static int run_adopt(const adopt_command *parsed) {
    adopt_outcome outcome;
    int result;
    int exit_code = 0;
    size_t index;
    adopt_outcome_init(&outcome);
    result = adopt_tree(parsed->repo_root, &parsed->options, &outcome);
    if (result != ADOPT_DONE && result != ADOPT_UNWRITABLE) {
        exit_code = report_adopt_refusal(parsed, result, &outcome);
        adopt_outcome_free(&outcome);
        return exit_code;
    }
    for (index = 0; index < outcome.lines.count; index++) {
        printf("%s\n", outcome.lines.items[index]);
    }
    if (result == ADOPT_UNWRITABLE) {
        fprintf(stderr, "tarn: %s cannot be written, and no file after it was\n", outcome.blocking);
        exit_code = EXIT_REFUSED;
    }
    adopt_outcome_free(&outcome);
    return exit_code;
}

int command_adopt_run(int argument_count, char **arguments) {
    adopt_command parsed;
    repos_snapshot snapshot;
    int exit_code;
    if (!parse_adopt_command(argument_count, arguments, &parsed)) {
        fputs(usage, stderr);
        return EXIT_BAD_USAGE;
    }
    if (parsed.snapshot_path == NULL) {
        return run_adopt(&parsed);
    }
    if (!command_load_snapshot(parsed.snapshot_path, &snapshot)) {
        return EXIT_BAD_USAGE;
    }
    parsed.options.snapshot = &snapshot;
    exit_code = run_adopt(&parsed);
    snapshot_free(&snapshot);
    return exit_code;
}
