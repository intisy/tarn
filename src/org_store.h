#ifndef TARN_ORG_STORE_H
#define TARN_ORG_STORE_H

#include "layout.h"
#include "store.h"

/**
 * Lists every org of the layout through naula and stores its repos as the hosts list them, so a read command shows a
 * repo no checkout holds; an org naula cannot list keeps its previous listing, and with no naula it says so once.
 */
void org_store_list(tarn_store *store, const tarn_layout *layout);

#endif
