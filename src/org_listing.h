#ifndef TARN_ORG_LISTING_H
#define TARN_ORG_LISTING_H

#include "layout.h"
#include "org_layer.h"
#include "snapshot.h"
#include "string_list.h"

#include <stddef.h>

/** One home of a repo of the org, as naula listed it. */
typedef struct {
    /** The host the home is on, `github.com` for a GitHub home. */
    char *host;
    char *account;
    char *name;
    /** 1 when an anonymous listing showed it, 0 when only a credential did, -1 when naula could not tell. */
    int visible;
    int archived;
} org_listed_repo;

typedef struct {
    org_listed_repo *items;
    size_t count;
    /** The accounts naula listed with no credential, so a private repo of theirs is missing from the listing. */
    string_list anonymous_accounts;
    /** From the listing's `parent` member: absent is unread, null is the top org, anything else is a child. */
    org_layer layer;
} org_listing;

typedef enum {
    ORG_LISTED,
    /** naula answered with an account or a repo it could not read; the listing holds the rest. */
    ORG_LISTED_IN_PART,
    ORG_NAULA_MISSING,
    ORG_REFUSED
} org_listing_status;

/**
 * Runs `naula repos <org> --json`, with `--root <root>` when root is not NULL, as an optional external program found
 * like git, and reads what it prints. tarn reads no host itself: naula lists each account of the org through its
 * provider modules with the user's own git credentials.
 */
org_listing_status org_listing_read(const char *org, const char *root, org_listing *out);
void org_listing_free(org_listing *listing);

/** The sentence a reader is told when the listing could not be had, naming the org and why. */
char *org_listing_reason(org_listing_status status, const char *org);

/**
 * The listing as a repos snapshot, one line per home: a repo naula could not call visible is private, and whether it
 * follows tarn and its purpose sentence are read from its checkout in layout (NULL for none), found by a remote of the
 * same host, account and name; a repo with no checkout there counts as not following and has no purpose, since tarn
 * reads no host's files.
 */
void org_listing_to_snapshot(const org_listing *listing, const tarn_layout *layout, repos_snapshot *out);

#endif
