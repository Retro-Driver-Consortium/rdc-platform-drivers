/* Host replacements for the NT types and firmware mapping calls. */
#ifndef ACPI_IDENT_TEST_WINUSBNT_H
#define ACPI_IDENT_TEST_WINUSBNT_H
#include <assert.h>
#include <string.h>
#include "plat_types.h"

typedef plat_u8 UCHAR;
typedef plat_u32 ULONG;
typedef UCHAR BOOLEAN;
#define TRUE 1
#define FALSE 0
#define PASSIVE_LEVEL 0
#define KeGetCurrentIrql() PASSIVE_LEVEL
#define ASSERT assert
#define LOG_DBG 0
#define LOG_INFO 0

void *OsMapMmio(UCHAR, ULONG, ULONG);
void OsUnmapMmio(void *, ULONG);
void UsbLog(ULONG, const char *, ...);
#endif
