#ifndef SETUP_PAIRING_H
#define SETUP_PAIRING_H

#include "setupplan.h"

/* Check the required suffix and the first-version capability words. */
int sp_flat_suffix_row(const SProvider *);

/* Supply independently qualified evidence, including the resident layout
 * when relying on a live flat provider. For a retained DOS pair under new
 * Windows, pass its sealed old manifest identity and flat provider row,
 * with its own loader, core and resident evidence in inventory. Set
 * require_live_flat when that resident is required. Check the new Windows
 * provider separately against its own manifest. Select SP_I2C_NATIVE for
 * a flat native v1 consumer or SP_I2C_FLAT_SUFFIX for a suffix consumer.
 * NT admission uses the offline candidate.
 */
int sp_pairing_check(const SManifest *, const SInventory *);
/* NT Verify checks the loaded provider and matching logical transport. */
int sp_pairing_check_live(const SManifest *, const SInventory *);

#endif
