#include "command.h"
#include "directory.h"
#include "reference_build.h"
#include "reference_check.h"
#include "report.h"

#include <stdio.h>
#include <string.h>

static const char usage[] =
    "usage: tarn build (--check | --output <folder>) [<repo root>]\n"
    "--output writes the reference of the files docs/tarn.json names as \"surface\" into <folder>/reference.\n"
    "--check writes nothing and refuses a public declaration whose comment is missing or does not match it.\n";

typedef struct {
    const char *repo_root;
    const char *output;
    int checks;
} build_command;

static int parse_build_command(int argument_count, char **arguments, build_command *parsed) {
    int index;
    memset(parsed, 0, sizeof *parsed);
    for (index = 1; index < argument_count; index++) {
        const char *argument = arguments[index];
        if (strcmp(argument, "--check") == 0) {
            parsed->checks = 1;
        } else if (strcmp(argument, "--output") == 0 && command_has_value(index, argument_count)) {
            parsed->output = arguments[++index];
        } else if (command_is_option(argument) || parsed->repo_root != NULL) {
            return 0;
        } else {
            parsed->repo_root = argument;
        }
    }
    if (parsed->repo_root == NULL) {
        parsed->repo_root = ".";
    }
    return parsed->checks == (parsed->output == NULL);
}

static void build_surface(const build_command *parsed, report *out) {
    reference_surface surface;
    size_t index;
    if (reference_surface_read(parsed->repo_root, out, &surface)) {
        for (index = 0; index < surface.count && parsed->checks; index++) {
            reference_check(&surface.files[index], out);
        }
        if (!parsed->checks) {
            reference_surface_write(&surface, parsed->output, out);
        }
    }
    reference_surface_free(&surface);
}

int command_build_run(int argument_count, char **arguments) {
    build_command parsed;
    report out;
    int exit_code;
    if (!parse_build_command(argument_count, arguments, &parsed)) {
        fputs(usage, stderr);
        return EXIT_BAD_USAGE;
    }
    if (!directory_is_directory(parsed.repo_root)) {
        fprintf(stderr, "tarn: %s is not a folder\n%s", parsed.repo_root, usage);
        return EXIT_BAD_USAGE;
    }
    report_init(&out);
    build_surface(&parsed, &out);
    report_write(&out, stdout);
    exit_code = report_exit_code(&out);
    report_free(&out);
    return exit_code;
}
