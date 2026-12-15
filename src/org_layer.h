#ifndef TARN_ORG_LAYER_H
#define TARN_ORG_LAYER_H

/** Where an org sits in the chain of orgs, as far as naula's listing of it says. */
typedef enum {
    /** The listing was not had, or does not say whether the org has a parent. */
    ORG_LAYER_UNREAD,
    /** The listing names no parent: the top org. */
    ORG_LAYER_TOP,
    /** The listing names a parent. */
    ORG_LAYER_CHILD
} org_layer;

#endif
