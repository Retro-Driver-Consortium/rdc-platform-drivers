#ifndef PLAT_I2C_NT_I2CBUS_H
#define PLAT_I2C_NT_I2CBUS_H

#include "plat_types.h"

/* ABI fixtures can supply matching kit types before including this header. */
#pragma pack(push, 8)
#if !defined(PLAT_I2C_NT_FIXTURE)
#if defined(USB_WDM) || defined(_WDMDDK_)
#include <wdm.h>
#else
#include <ntddk.h>
#endif
#endif
#pragma pack(pop)

typedef char plat_i2c_nt_int_width[sizeof(int) == 4 ? 1 : -1];
typedef char plat_i2c_nt_scalar_width[
    (sizeof(UCHAR) == 1 && sizeof(BOOLEAN) == 1 && sizeof(USHORT) == 2 &&
     sizeof(ULONG) == 4 && sizeof(ULONGLONG) == 8) ? 1 : -1];

#pragma pack(push, 8)
#define I2C_BUS_VERSION     1
#define I2C_OK              0
#define I2C_PENDING         1
#define I2C_IDLE            2
#define I2C_DEFERRED        3
#define I2C_NACK            (-20)
#define I2C_ERR             (-21)
#define I2C_TIMEOUT         (-22)
#define I2C_NOT_READY       (-23)
#define I2C_NO_TARGET       (-24)
#define I2C_DENIED          (-25)
#define I2C_WAKE_FAILED     (-26)

#define I2C_FALLBACK        (-1)

/* Protocol nodes: ACPI I2C devices that speak a vendor protocol and are not
   HID over I2C (not PNP0C50 or ACPI0C50). Inventory does not count them.
   Open(Controller, I2C_PROTOCOL + n, ...), n below I2C_PROTOCOL_MAX, opens
   one; I2C_NO_TARGET means none with that number on this controller. A
   provider without them answers so for every n. Info then has RegisterCount 0
   and Registers[0] holds the family (I2C_FAMILY_*). The target works as any
   other. Its power is the client's: Evaluate(I2C_PS0) once before the first
   transfer and Evaluate(I2C_PS3) once when done; on ACPI firmware these are
   the node's whole supply control. */
#define I2C_PROTOCOL        0x100
#define I2C_PROTOCOL_MAX    4
#define I2C_FAMILY_ELAN     1       /* ELAN0001 */

typedef struct _I2C_TARGET I2C_TARGET;

/* resource descriptors found in a _CRS result buffer (ResourceTemplate) */
typedef struct _AML_I2C_RES {
    USHORT Addr;
    ULONG  Speed;
    BOOLEAN BadSource;       /* oversized or unterminated ResourceSource */
    char   Ctrl[65];    /* resource source path, last-segment form in Ctrl4 */
    char   Ctrl4[5];
} AML_I2C_RES;
typedef struct _AML_GPIO_RES {
    USHORT Pin;
    UCHAR  IsInt;             /* GpioInt (1) vs GpioIo (0) */
    UCHAR  ActiveLow;         /* polarity: 1 active low */
    UCHAR  Level;             /* GpioInt: 1 level, 0 edge */
    UCHAR  Shared;
    char   Ctrl[32];
    char   Ctrl4[5];
} AML_GPIO_RES;
typedef struct _AML_CRS {
    int          NI2c;
    AML_I2C_RES  I2c[4];
    int          NGpio;
    AML_GPIO_RES Gpio[8];
    int          NMem;
    ULONG        MemBase[8], MemLen[8];
} AML_CRS;

typedef struct _I2C_TARGET_INFO {
    UCHAR Address, Fast, RegisterCount;
    USHORT Registers[4];
    char Name[40];
} I2C_TARGET_INFO;

typedef enum _I2C_METHOD {
    I2C_STA, I2C_CRS, I2C_DSM, I2C_PS0, I2C_PS3, I2C_INI
} I2C_METHOD;

typedef union _I2C_METHOD_RESULT {
    ULONGLONG Sta;
    AML_CRS Crs;
    USHORT DescriptorRegister;
} I2C_METHOD_RESULT;

typedef enum _I2C_GPIO_OP {
    I2C_GPIO_INTERRUPT, I2C_GPIO_RESET_ASSERT, I2C_GPIO_RESET_RELEASE, I2C_GPIO_HAS_RESET
} I2C_GPIO_OP;

typedef enum _I2C_POLL_OP {
    I2C_POLL_COLLECT, I2C_POLL_START, I2C_POLL_DRAIN
} I2C_POLL_OP;

/* Calls run at PASSIVE_LEVEL. Hold a table reference until all targets are
   closed. Serialize Close with calls using that target. The provider owns
   each target and copies all results into buffers supplied by the client.
   On NT 3.1-4.0, each open table holds a file reference until NtI2cClose.
   The images never unload and provider reference counts are bookkeeping only.
   Version is a major number. Appending fields keeps the same Version and
   uses Size to advertise the available prefix. */
typedef struct _I2C_BUS {
    ULONG Size, Version;
    void (PLAT_NT_CALL *Reference)(void);
    void (PLAT_NT_CALL *Release)(void);
    int (PLAT_NT_CALL *Inventory)(int *Controllers, int *Candidates, BOOLEAN *Fallback);
    /* For a firmware candidate, the provider selects the address and speed.
       I2C_FALLBACK selects a supplied 7-bit address on the same controller. */
    int (PLAT_NT_CALL *Open)(int Controller, int Candidate, UCHAR Address,
                I2C_TARGET **Target, I2C_TARGET_INFO *Info);
    void (PLAT_NT_CALL *Close)(I2C_TARGET *Target);
    int (PLAT_NT_CALL *Write)(I2C_TARGET *Target, const UCHAR *Buf, ULONG Len);
    int (PLAT_NT_CALL *Read)(I2C_TARGET *Target, BOOLEAN Fast, UCHAR *Buf, ULONG Len);
    int (PLAT_NT_CALL *WriteRead)(I2C_TARGET *Target, BOOLEAN Fast, const UCHAR *Write, ULONG WriteLen,
                     UCHAR *Read, ULONG ReadLen);
    int (PLAT_NT_CALL *Evaluate)(I2C_TARGET *Target, I2C_METHOD Method, I2C_METHOD_RESULT *Result);
    /* Interrupt returns an asserted level through Value. A missing GPIO
       line returns I2C_NO_TARGET, allowing input polling without GPIO. */
    int (PLAT_NT_CALL *Gpio)(I2C_TARGET *Target, I2C_GPIO_OP Op, BOOLEAN *Value);
    int (PLAT_NT_CALL *Poll)(I2C_TARGET *Target, I2C_POLL_OP Op, UCHAR *Buf, ULONG Len);
    int (PLAT_NT_CALL *State)(I2C_TARGET *Target);
    void (PLAT_NT_CALL *Attached)(I2C_TARGET *Target);
} I2C_BUS;

PLAT_EXTERN_C BOOLEAN PLAT_NT_CALL I2cBusValid(const I2C_BUS *Bus, ULONG Returned);
#pragma pack(pop)

#endif /* PLAT_I2C_NT_I2CBUS_H */
