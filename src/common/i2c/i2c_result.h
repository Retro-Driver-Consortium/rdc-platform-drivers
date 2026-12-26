#ifndef PLAT_I2C_RESULT_H
#define PLAT_I2C_RESULT_H

#include "plat_i2c_bus.h"

/* Snapshot these observations while the admitted request is still held.
   The first controller command write counts as issued. */
typedef enum {
    I2C_ISSUE_UNKNOWN,
    I2C_ISSUE_NONE,
    I2C_ISSUE_ISSUED
} I2C_ISSUE_STATE;

typedef enum {
    I2C_REVOKE_NONE,
    I2C_REVOKE_BEFORE_COMMAND,
    I2C_REVOKE_AFTER_ISSUE,
    I2C_REVOKE_UNKNOWN_PROGRESS
} I2C_REVOCATION;

typedef struct {
    int Result;                    /* PLAT_I2C_* outcome established by the provider */
    plat_u8 FailedBeforeIssue;      /* Explicit guarantee for a failed transfer */
} I2C_TYPED_OUTCOME;

/* Typed may be NULL. NoBytes is required and is written on every return.
   Native is the raw status (0 for success, including short success).
   Supply an explicit logical outcome in Typed for native results with
   additional meaning. */
PLAT_EXTERN_C int I2cMapResult(int Native, I2C_ISSUE_STATE Issue,
                               I2C_REVOCATION Revoked,
                               const I2C_TYPED_OUTCOME *Typed, plat_u8 *NoBytes);

#endif
