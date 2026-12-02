#ifndef TARN_PROCESS_H
#define TARN_PROCESS_H

#include <stddef.h>

typedef struct {
    char *data;
    size_t length;
} process_output;

#define PROCESS_NOT_STARTED (-1)

/**
 * Runs a program found on PATH, in PATH's order on every system and only under an absolute PATH entry, with the
 * given arguments (arguments[0] is its name, the list ends with NULL), standard
 * input read from input_path or empty when it is NULL, standard error discarded, and standard output collected whole.
 * Returns the exit code, or PROCESS_NOT_STARTED when the program could not be started.
 * @implNote No shell is involved, so no argument is ever re-split or expanded; on Windows the command line is quoted
 * by the rules the C runtime parses it back with.
 */
int process_run(const char *const *arguments, const char *input_path, process_output *out);
/**
 * Like process_run, with standard input the given bytes through a pipe, so a secret handed to the program never
 * touches a file or its command line. The bytes must fit a pipe's buffer, as a short configuration does.
 */
int process_run_with_input(const char *const *arguments, const char *input, size_t input_length,
                           process_output *out);
#define PROCESS_TIMED_OUT (-2)

/**
 * Like process_run with no standard input, for a program that may wait on the network: environment holds
 * `NAME=value` entries that replace those variables for the child alone and bare `NAME` entries that remove them
 * (NULL-terminated, or NULL for none), its
 * standard error is collected with its standard output, and it is killed with every process it started once it has
 * run timeout_milliseconds. Returns the exit code, PROCESS_NOT_STARTED, or PROCESS_TIMED_OUT.
 */
int process_run_bounded(const char *const *arguments, const char *const *environment, long timeout_milliseconds,
                        process_output *out);
void process_output_free(process_output *out);
/** How many programs this process has asked process_run to start, so a test can tell that none was. */
long process_run_count(void);
/** This process's own id, which names a folder no other running tarn picks. */
long process_own_id(void);
/** Whether a process of that id is running, one another user owns included. */
int process_is_alive(long process_id);

#endif
