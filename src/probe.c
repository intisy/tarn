#include "probe.h"

#include "process.h"

#include <string.h>

/** What git prints when a host answers a stranger that the repo is not there, which a private repo also answers. */
static const char *const silent_answers[] = {
    "could not read Username", "Authentication failed", "Repository not found", "repository not found",
    "does not appear to be a git repository", "returned error: 401", "returned error: 403", "returned error: 404",
    "terminal prompts disabled",
};

static int names_a_silent_answer(const char *output) {
    size_t index;
    for (index = 0; index < sizeof silent_answers / sizeof silent_answers[0]; index++) {
        if (strstr(output, silent_answers[index]) != NULL) {
            return 1;
        }
    }
    return 0;
}

probe_result probe_remote(const char *url, const char *quiet_folder) {
    static const char *const environment[] = {"GIT_TERMINAL_PROMPT=0", "GIT_ASKPASS=", "SSH_ASKPASS=",
                                              "GCM_INTERACTIVE=never", "GIT_DIR", "GIT_WORK_TREE",
                                              "GIT_CONFIG_PARAMETERS", "GIT_CONFIG_COUNT", NULL};
    const char *arguments[] = {"git",          "-C",           quiet_folder,         "-c", "credential.helper=",
                               "-c",           "core.askPass=", "-c",                "http.extraHeader=",
                               "ls-remote",    url,            "HEAD",               NULL};
    process_output output;
    int code = process_run_bounded(arguments, environment, PROBE_TIMEOUT_MILLISECONDS, &output);
    probe_result result;
    if (code == PROCESS_NOT_STARTED) {
        return PROBE_GIT_MISSING;
    }
    result = code == 0 ? PROBE_ANSWERS
             : code != PROCESS_TIMED_OUT && names_a_silent_answer(output.data) ? PROBE_SILENT
                                                                               : PROBE_UNKNOWN;
    process_output_free(&output);
    return result;
}
