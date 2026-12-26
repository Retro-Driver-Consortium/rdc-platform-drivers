#ifndef PLAT_I2C_9X_ACPI_IDENT_H
#define PLAT_I2C_9X_ACPI_IDENT_H

#include "plat_types.h"

#pragma pack(push, 4)
#define PLAT_ACPI_IDENT_VERSION 1
/* Value flags, per field. Read Hid, Cid or Sta only when that field's
   LITERAL, RETURN or EVALUATED flag, or STA_DEFAULT, is set. */
#define PLAT_ACPI_HID_LITERAL      0x00000001UL /* Name(_HID), no writer */
#define PLAT_ACPI_HID_RETURN       0x00000002UL /* Method of one Return */
#define PLAT_ACPI_HID_METHOD       0x00000004UL /* other Method; Hid empty */
#define PLAT_ACPI_HID_WRITTEN      0x00000008UL /* Name with a writer; Hid empty */
#define PLAT_ACPI_CID_LITERAL      0x00000010UL
#define PLAT_ACPI_CID_RETURN       0x00000020UL
#define PLAT_ACPI_CID_METHOD       0x00000040UL /* CidCount 0 */
#define PLAT_ACPI_CID_WRITTEN      0x00000080UL /* CidCount 0 */
#define PLAT_ACPI_STA_LITERAL      0x00000100UL
#define PLAT_ACPI_STA_RETURN       0x00000200UL
#define PLAT_ACPI_STA_METHOD       0x00000400UL /* not evaluated; Sta 0 */
#define PLAT_ACPI_STA_WRITTEN      0x00000800UL /* Sta 0 */
#define PLAT_ACPI_STA_EVALUATED    0x00001000UL /* NT 3.1 to 4.0 scan result */
#define PLAT_ACPI_STA_DEFAULT      0x00002000UL /* no _STA; Sta 0x0F */
#define PLAT_ACPI_PATH_TRUNCATED   0x00004000UL
#define PLAT_ACPI_CONTROLLER       0x00008000UL /* ControllerPath set */
#define PLAT_ACPI_CONTROLLER_AMBIGUOUS 0x00010000UL
#define PLAT_ACPI_CONTROLLER_TRUNCATED 0x00020000UL
#define PLAT_ACPI_NO_NODE          0x00040000UL /* no identity entry */
typedef struct _PLAT_ACPI_IDENT {
    plat_u32 Size, Version, Kind, Flags, Sta, CidCount;   /* 0 .. 23 */
    char Hid[9];                                          /* 24 */
    char Cid[4][9];                                       /* 33 */
    char Path[129];                                       /* 69 */
    char ControllerPath[129];                             /* 198 */
} PLAT_ACPI_IDENT;                       /* 327 + 1 pad = 328 bytes */
#define PLAT_ACPI_NODE_KEYBOARD 1
#define PLAT_ACPI_NODE_MOUSE    2
#define PLAT_ACPI_NODE_HIDI2C   3
typedef PLAT_ACPI_IDENT PLAT_ACPI_NODE;  /* ControllerPath for HID over I2C nodes */
#pragma pack(pop)

#endif /* PLAT_I2C_9X_ACPI_IDENT_H */
