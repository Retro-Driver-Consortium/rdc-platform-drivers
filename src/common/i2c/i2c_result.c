#include "i2c_result.h"

int I2cMapResult(int Native, I2C_ISSUE_STATE Issue, I2C_REVOCATION Revoked,
                 const I2C_TYPED_OUTCOME *Typed, plat_u8 *NoBytes)
{
    int result;

    *NoBytes = 0;
    if (Revoked != I2C_REVOKE_NONE) {
        *NoBytes = Revoked == I2C_REVOKE_BEFORE_COMMAND && Issue == I2C_ISSUE_NONE;
        return PLAT_I2C_NOT_READY;
    }

    /* Flat native NOT_READY (-2) and BUSY (-3) are admission failures. */
    if (Native == -2 || Native == -3) {
        if (Issue != I2C_ISSUE_NONE)
            return PLAT_I2C_ERR;
        *NoBytes = 1;
        return PLAT_I2C_NOT_READY;
    }

    if (Typed) {
        result = Typed->Result;
        if (result >= PLAT_I2C_UNSUPPORTED && result <= PLAT_I2C_NACK) {
            *NoBytes = Typed->FailedBeforeIssue && Issue == I2C_ISSUE_NONE;
            return result;
        }
        if (result >= PLAT_I2C_OK && result <= PLAT_I2C_DEFERRED)
            return result;
        return PLAT_I2C_ERR;
    }

    return Native == 0 ? PLAT_I2C_OK : PLAT_I2C_ERR;
}
