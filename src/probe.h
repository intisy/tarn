#ifndef TARN_PROBE_H
#define TARN_PROBE_H

typedef enum {
    /** The URL answered an anonymous `git ls-remote`: the repo exists and anyone may read it. */
    PROBE_ANSWERS,
    /** The host said it has no such repo for a stranger: private, or gone. */
    PROBE_SILENT,
    /** No answer either way: offline, a timeout, or a refusal that names neither. */
    PROBE_UNKNOWN,
    PROBE_GIT_MISSING
} probe_result;

#define PROBE_TIMEOUT_MILLISECONDS 20000L

/**
 * Asks the URL for its refs as a stranger would: git found as tarn finds every program, run from quiet_folder (a
 * folder inside no repo, so no repo's configuration hands it a token), with every credential helper, askpass program
 * and extra header switched off, no terminal prompt, and PROBE_TIMEOUT_MILLISECONDS to answer.
 */
probe_result probe_remote(const char *url, const char *quiet_folder);

#endif
