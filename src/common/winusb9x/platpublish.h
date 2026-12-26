/* Project publication switch shared by the flat provider and image builders. */
#ifndef PLATPUBLISH_H
#define PLATPUBLISH_H

/* The DOS skew fixture compiles the prefix provider with an explicit 0. */
#ifndef PLAT_I2C_SUFFIX_PUBLISHED
#define PLAT_I2C_SUFFIX_PUBLISHED 1
#endif

#ifndef PLAT_ACPI_IDS_PUBLISHED
#define PLAT_ACPI_IDS_PUBLISHED 1
#endif

#if PLAT_I2C_SUFFIX_PUBLISHED && PLAT_ACPI_IDS_PUBLISHED
#define PLAT_ACPI_IDENT_ENABLED 1
#else
#define PLAT_ACPI_IDENT_ENABLED 0
#endif

#endif
