#include <string.h>
#include "pairing.h"

#define WINAPI_CAPABILITIES_ONLY
#include "../winusb9x/winapi.h"
#undef WINAPI_CAPABILITIES_ONLY

#define SP_SUFFIX_VERSION_LS 0x00010000UL

static int matches(SSpan a, SSpan b)
{
    return a.length && a.bytes && b.bytes && a.length == b.length &&
           !memcmp(a.bytes, b.bytes, a.length);
}

static int provider_matches(const SManifest *manifest, const SProvider *row,
                            const SProvider *seen)
{
    return row->kind == seen->kind &&
           matches(manifest->identity, row->manifest) &&
           matches(row->manifest, seen->manifest) &&
           matches(row->image_hash, seen->image_hash) &&
           matches(row->owner, seen->owner) &&
           row->version_present == seen->version_present &&
           row->version_ms == seen->version_ms &&
           row->version_ls == seen->version_ls;
}

int sp_flat_suffix_row(const SProvider *row)
{
    SU32 required = PLAT_CAP_VALID | PLAT_CAP_BUS | PLAT_CAP_I2C_SUFFIX;

    if (row->capabilities_present != SP_PRESENT ||
        (row->capabilities & required) != required)
        return 0;
    if (row->kind == SP_PROVIDER_DOS)
        return row->version_present == SP_ABSENT && !row->version_ms &&
               !row->version_ls;
    if (row->version_present != SP_PRESENT)
        return 0;
    /* The first suffix versions have fixed full words. Later rows declare theirs. */
    if (row->kind == SP_PROVIDER_386) {
        if (row->version_ms == 1UL)
            return row->version_ls == SP_SUFFIX_VERSION_LS ?
                   row->capabilities == 0x80000033UL :
                   row->version_ls > SP_SUFFIX_VERSION_LS;
        return row->version_ms > 1UL;
    }
    if (row->kind != SP_PROVIDER_VXD || row->version_ms < 2UL)
        return 0;
    if (row->version_ms == 2UL || row->version_ms == 3UL) {
        if (row->version_ls == SP_SUFFIX_VERSION_LS)
            return row->capabilities ==
                   (row->version_ms == 2UL ? 0x80000032UL : 0x80000022UL);
        return row->version_ls > SP_SUFFIX_VERSION_LS;
    }
    return 1;
}

static int native_row(const SProvider *row)
{
    const SU32 required = PLAT_CAP_VALID | PLAT_CAP_BUS;

    if (row->capabilities_present != SP_PRESENT ||
        (row->capabilities & required) != required)
        return 0;
    if (row->kind == SP_PROVIDER_DOS)
        return row->version_present == SP_ABSENT && !row->version_ms &&
               !row->version_ls;
    return (row->kind == SP_PROVIDER_VXD || row->kind == SP_PROVIDER_386) &&
           row->version_present == SP_PRESENT && row->version_ms;
}

static int flat_matches(const SManifest *manifest, const SInventory *inv)
{
    const SProvider *row = &manifest->flat_provider;
    const SProvider *seen = &inv->flat_provider;

    if (!provider_matches(manifest, row, seen) ||
        !(manifest->i2c_binding == SP_I2C_FLAT_SUFFIX ? sp_flat_suffix_row(row) :
                                                       native_row(row)))
        return 0;
    if (row->kind == SP_PROVIDER_DOS &&
        (!matches(manifest->identity, row->core_manifest) ||
         !matches(row->core_manifest, seen->core_manifest) ||
         !matches(row->core_hash, seen->core_hash)))
        return 0;
    if (seen->capabilities_present == SP_PRESENT)
        return row->capabilities == seen->capabilities;
    return !manifest->require_live_flat &&
           seen->capabilities_present == SP_ABSENT && !seen->capabilities;
}

static int nt_matches(const SManifest *manifest, const SProvider *seen,
                      SProviderKind kind)
{
    const SProvider *row = &manifest->nt_i2c_provider;

    return row->kind == kind && row->version_present == SP_PRESENT &&
           row->version_ms >= 2UL && provider_matches(manifest, row, seen) &&
           row->capabilities_present == SP_ABSENT && !row->capabilities &&
           seen->capabilities_present == SP_ABSENT && !seen->capabilities;
}

int sp_pairing_check(const SManifest *manifest, const SInventory *inv)
{
    if (!manifest || !inv)
        return SP_PREREQUISITE;
    switch (manifest->i2c_binding) {
    case SP_I2C_NONE:
        return SP_OK;
    case SP_I2C_NATIVE:
    case SP_I2C_FLAT_SUFFIX:
        if (flat_matches(manifest, inv))
            return SP_OK;
        break;
    case SP_I2C_NT_LEGACY:
        if (nt_matches(manifest, &inv->nt_i2c_candidate, SP_PROVIDER_NT_LEGACY))
            return SP_OK;
        break;
    case SP_I2C_NT_WDM:
        if (nt_matches(manifest, &inv->nt_i2c_candidate, SP_PROVIDER_NT_WDM))
            return SP_OK;
        break;
    }
    return SP_PREREQUISITE;
}

int sp_pairing_check_live(const SManifest *manifest, const SInventory *inv)
{
    if (!manifest || !inv)
        return SP_PREREQUISITE;
    switch (manifest->i2c_binding) {
    case SP_I2C_NONE:
        return SP_OK;
    case SP_I2C_NT_LEGACY:
        if (inv->nt_i2c_transport == SP_TRANSPORT_LEGACY_IOCTL &&
            nt_matches(manifest, &inv->nt_i2c_live, SP_PROVIDER_NT_LEGACY))
            return SP_OK;
        break;
    case SP_I2C_NT_WDM:
        if (inv->nt_i2c_transport == SP_TRANSPORT_WDM_QUERY &&
            nt_matches(manifest, &inv->nt_i2c_live, SP_PROVIDER_NT_WDM))
            return SP_OK;
        break;
    default:
        break;
    }
    return SP_PREREQUISITE;
}
