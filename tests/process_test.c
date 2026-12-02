#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "directory.h"
#include "memory.h"
#include "path.h"
#include "process.h"
#include "test_assert.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#include <direct.h>
#define PATH_SEPARATOR ";"
#define PROGRAM_SUFFIX ".exe"
#define change_folder _chdir
#else
#include <unistd.h>
#define PATH_SEPARATOR ":"
#define PROGRAM_SUFFIX ""
#define change_folder chdir
#endif

/**
 * Each case copies the stub program, which appends its arguments to TARN_STUB_PROGRAM_LOG, to where a lookup must not find
 * it or must, then asks process_run for it by its bare name and reads the log to tell whether it ran.
 */
typedef struct {
    char *work;
    char *log;
} probe;

static void set_variable(const char *name, const char *value) {
#ifdef _WIN32
    EXPECT_TRUE(_putenv_s(name, value) == 0);
#else
    EXPECT_TRUE(setenv(name, value, 1) == 0);
#endif
}

static void open_probe(const char *work_folder, probe *made) {
    made->work = memory_copy_string(work_folder);
    made->log = path_join(work_folder, "ran.log");
    set_variable("TARN_STUB_PROGRAM_LOG", made->log);
    EXPECT_TRUE(change_folder(work_folder) == 0);
}

static void free_probe(probe *made) {
    free(made->work);
    free(made->log);
}

/** Copies the stub into folder, a path relative to the work folder, under name. */
static void place_stub(const probe *made, const char *folder, const char *name) {
    const char *stub = getenv("TARN_STUB_PROGRAM");
    char *content = NULL;
    size_t length = 0;
    char *target_folder = path_join(made->work, folder);
    char *target = path_join(target_folder, name);
    EXPECT_TRUE(stub != NULL && directory_read_file(stub, &content, &length) == 0);
    directory_make_all(target_folder);
    EXPECT_TRUE(directory_replace_file(target, content, length) == 0);
#ifndef _WIN32
    EXPECT_TRUE(chmod(target, 0755) == 0);
#endif
    free(content);
    free(target);
    free(target_folder);
}

/** Runs program with one argument and tells whether the stub logged a run. */
static int stub_ran(const probe *made, const char *program, const char *argument) {
    const char *arguments[3];
    process_output output;
    int started;
    arguments[0] = program;
    arguments[1] = argument;
    arguments[2] = NULL;
    directory_remove_file(made->log);
    started = process_run(arguments, NULL, &output) != PROCESS_NOT_STARTED;
    process_output_free(&output);
    EXPECT_TRUE(started == directory_is_file(made->log));
    return directory_is_file(made->log);
}

static void working_folder_never_searched(const char *work_folder) {
    probe made;
    open_probe(work_folder, &made);
    place_stub(&made, ".", "curl" PROGRAM_SUFFIX);
    set_variable("PATH", PATH_SEPARATOR "." PATH_SEPARATOR);
    EXPECT_TRUE(!stub_ran(&made, "curl", "probe"));
    free_probe(&made);
}

static void relative_path_entry_never_searched(const char *work_folder) {
    probe made;
    open_probe(work_folder, &made);
    place_stub(&made, "relative", "curl" PROGRAM_SUFFIX);
    set_variable("PATH", "relative");
    EXPECT_TRUE(!stub_ran(&made, "curl", "probe"));
    free_probe(&made);
}

static void absolute_entry_after_them_is_searched(const char *work_folder) {
    probe made;
    char *absolute;
    char *path;
    open_probe(work_folder, &made);
    place_stub(&made, "relative", "curl" PROGRAM_SUFFIX);
    absolute = path_join(work_folder, "relative");
    path = memory_allocate(strlen(absolute) + 32);
    sprintf(path, PATH_SEPARATOR "relative" PATH_SEPARATOR "%s", absolute);
    set_variable("PATH", path);
    EXPECT_TRUE(stub_ran(&made, "curl", "probe"));
    free(path);
    free(absolute);
    free_probe(&made);
}

/** On Windows a program is found by every extension PATHEXT lists, in its order; elsewhere there is nothing to test. */
static void pathext_honoured(const char *work_folder) {
#ifdef _WIN32
    probe made;
    char *absolute;
    open_probe(work_folder, &made);
    place_stub(&made, "programs", "tarn-probe.com");
    absolute = path_join(work_folder, "programs");
    set_variable("PATH", absolute);
    set_variable("PATHEXT", ".COM;.EXE");
    EXPECT_TRUE(stub_ran(&made, "tarn-probe", "probe"));
    set_variable("PATHEXT", ".EXE");
    EXPECT_TRUE(!stub_ran(&made, "tarn-probe", "probe"));
    free(absolute);
    free_probe(&made);
#else
    (void)work_folder;
#endif
}

/**
 * A batch file runs through cmd.exe, which expands `%` even inside quotes, so an argument holding one is refused rather
 * than handed to it; elsewhere there is nothing to test.
 */
static void batch_file_refuses_what_cmd_would_expand(const char *work_folder) {
#ifdef _WIN32
    probe made;
    char *folder;
    char *script;
    char *content;
    open_probe(work_folder, &made);
    folder = path_join(work_folder, "programs");
    script = path_join(folder, "tarn-probe.cmd");
    content = memory_allocate(strlen(made.log) + 64);
    sprintf(content, "@echo off\r\necho %%*>>\"%s\"\r\n", made.log);
    directory_make_all(folder);
    EXPECT_TRUE(directory_replace_file(script, content, strlen(content)) == 0);
    set_variable("PATH", folder);
    set_variable("PATHEXT", ".EXE;.CMD");
    EXPECT_TRUE(stub_ran(&made, "tarn-probe", "plain"));
    EXPECT_TRUE(!stub_ran(&made, "tarn-probe", "100%PATH%"));
    free(content);
    free(script);
    free(folder);
    free_probe(&made);
#else
    (void)work_folder;
#endif
}

/** Places the stub as `tarn-stub` alone on PATH and runs it bounded with the given arguments after its name. */
static int run_stub_bounded(const probe *made, const char *const *rest, const char *const *environment, long timeout,
                            process_output *output) {
    const char *arguments[8];
    char *folder = path_join(made->work, "bounded");
    size_t index;
    int code;
    place_stub(made, "bounded", "tarn-stub" PROGRAM_SUFFIX);
    set_variable("PATH", folder);
    arguments[0] = "tarn-stub";
    for (index = 0; rest[index] != NULL && index < 6; index++) {
        arguments[index + 1] = rest[index];
    }
    arguments[index + 1] = NULL;
    code = process_run_bounded(arguments, environment, timeout, output);
    free(folder);
    return code;
}

/** A program past its time is killed, and the run answers PROCESS_TIMED_OUT long before the program would end. */
static void bounded_kills_at_its_timeout(const char *work_folder) {
    probe made;
    process_output output;
    const char *rest[] = {"--sleep", NULL};
    time_t started;
    open_probe(work_folder, &made);
    started = time(NULL);
    EXPECT_TRUE(run_stub_bounded(&made, rest, NULL, 500, &output) == PROCESS_TIMED_OUT);
    EXPECT_TRUE(time(NULL) - started < 30);
    process_output_free(&output);
    free_probe(&made);
}

/** `NAME=value` replaces a variable for the child alone and a bare `NAME` removes it. */
static void bounded_replaces_and_removes_variables(const char *work_folder) {
    probe made;
    process_output output;
    const char *rest[] = {"--say", "TARN_STUB_KEPT", "--say", "TARN_STUB_REPLACED", "--say", "TARN_STUB_REMOVED", NULL};
    const char *environment[] = {"TARN_STUB_REPLACED=inner", "TARN_STUB_REMOVED", NULL};
    open_probe(work_folder, &made);
    set_variable("TARN_STUB_KEPT", "outer");
    set_variable("TARN_STUB_REPLACED", "outer");
    set_variable("TARN_STUB_REMOVED", "outer");
    EXPECT_TRUE(run_stub_bounded(&made, rest, environment, 30000, &output) == 0);
    EXPECT_TRUE(strstr(output.data, "TARN_STUB_KEPT=outer") != NULL);
    EXPECT_TRUE(strstr(output.data, "TARN_STUB_REPLACED=inner") != NULL);
    EXPECT_TRUE(strstr(output.data, "TARN_STUB_REMOVED unset") != NULL);
    EXPECT_TRUE(strcmp(getenv("TARN_STUB_REPLACED"), "outer") == 0);
    process_output_free(&output);
    free_probe(&made);
}

static void bounded_collects_standard_error(const char *work_folder) {
    probe made;
    process_output output;
    const char *rest[] = {"--to-error", "said-on-standard-error", NULL};
    open_probe(work_folder, &made);
    EXPECT_TRUE(run_stub_bounded(&made, rest, NULL, 30000, &output) == 0);
    EXPECT_TRUE(strstr(output.data, "said-on-standard-error") != NULL);
    process_output_free(&output);
    free_probe(&made);
}

static const test_case cases[] = {
    {"working-folder-never-searched", working_folder_never_searched},
    {"relative-path-entry-never-searched", relative_path_entry_never_searched},
    {"absolute-entry-after-them-is-searched", absolute_entry_after_them_is_searched},
    {"pathext-honoured", pathext_honoured},
    {"batch-file-refuses-what-cmd-would-expand", batch_file_refuses_what_cmd_would_expand},
    {"bounded-kills-at-its-timeout", bounded_kills_at_its_timeout},
    {"bounded-replaces-and-removes-variables", bounded_replaces_and_removes_variables},
    {"bounded-collects-standard-error", bounded_collects_standard_error},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
