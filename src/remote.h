#ifndef TARN_REMOTE_H
#define TARN_REMOTE_H

#include <stddef.h>

/** One `[remote "<name>"]` of a checkout's git config, its URL split into host, account and repo name. */
typedef struct {
    char *name;
    char *url;
    char *host;
    char *account;
    char *repo_name;
} tarn_remote;

typedef struct {
    tarn_remote *items;
    size_t count;
} tarn_remotes;

/** Reads the remotes of the checkout at the given folder, in the order the config lists them; none is no error. */
void tarn_remotes_read(const char *checkout, tarn_remotes *remotes);
/** `origin` when the checkout has it, else its first remote, else NULL. */
const tarn_remote *tarn_remotes_primary(const tarn_remotes *remotes);
void tarn_remotes_free(tarn_remotes *remotes);

/** Splits a remote URL (https, ssh, scp-like `user@host:path`, or another scheme) into host, account and name. */
void tarn_remote_split_url(const char *url, tarn_remote *remote);

#endif
