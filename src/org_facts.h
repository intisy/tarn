#ifndef TARN_ORG_FACTS_H
#define TARN_ORG_FACTS_H

#include "context.h"
#include "snapshot.h"

/** What a check knows of the org beyond the tree, and owns while it runs. */
typedef struct {
    report notes;
    repos_snapshot listed;
    snapshot_repo probed_self;
    probe_cache *probes;
} org_facts;

/**
 * Fills context's snapshot, self and probes when no snapshot file was given: the org's repos from naula, the checked
 * repo's visibility from that listing or else from an anonymous probe of its primary remote, and a warning naming
 * what could not be had. quick runs no program and probes nothing; quiet_folder NULL probes nothing either.
 */
void org_facts_gather(check_context *context, int quick, const char *quiet_folder, org_facts *facts);
/** Adds what the gathering found that the reader must be told: the warnings naming what could not be had. */
void org_facts_report(const org_facts *facts, report *out);
void org_facts_free(org_facts *facts);

/** Lets the check probe from quiet_folder, a folder inside no repo; NULL leaves it probing nothing. */
void org_facts_start_probes(check_context *context, const char *quiet_folder, org_facts *facts);

#define ORG_FACTS_NOT_PROBED (-1)

/**
 * What an anonymous probe of `https://<host>/<full_name>` found (a probe_result), asked once per repo in a check, or
 * ORG_FACTS_NOT_PROBED when the check probes nothing. already_reported is set from the second asking on.
 */
int org_facts_probe(check_context *context, const char *host, const char *full_name, int *already_reported);

#endif
