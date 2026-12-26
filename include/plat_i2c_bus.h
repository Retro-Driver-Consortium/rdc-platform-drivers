#ifndef PLAT_I2C_BUS_H
#define PLAT_I2C_BUS_H

#include "plat_types.h"

#ifdef PLAT_I2C_NATIVE_NT
#include "i2c/nt/i2cbus.h"
typedef I2C_BUS PLAT_I2C_BUS_NT_V1;
#endif

#define PLAT_I2C_BUS_VERSION 1

#define PLAT_I2C_OK 0
#define PLAT_I2C_PENDING 1
#define PLAT_I2C_IDLE 2
#define PLAT_I2C_DEFERRED 3
#define PLAT_I2C_NACK (-20)
#define PLAT_I2C_ERR (-21)
#define PLAT_I2C_TIMEOUT (-22)
#define PLAT_I2C_NOT_READY (-23)
#define PLAT_I2C_NO_TARGET (-24)
#define PLAT_I2C_DENIED (-25)
#define PLAT_I2C_WAKE_FAILED (-26)
#define PLAT_I2C_UNSUPPORTED (-27)

#define PLAT_I2C_METHOD_STA 0
#define PLAT_I2C_METHOD_PS0 1
#define PLAT_I2C_METHOD_PS3 2
#define PLAT_I2C_METHOD_INI 3

#define PLAT_I2C_GPIO_INTERRUPT 0
#define PLAT_I2C_GPIO_RESET_ASSERT 1
#define PLAT_I2C_GPIO_RESET_RELEASE 2
#define PLAT_I2C_GPIO_HAS_RESET 3

#define PLAT_I2C_POLL_COLLECT 0
#define PLAT_I2C_POLL_START 1
#define PLAT_I2C_POLL_DRAIN 2

#define PLAT_I2C_SPEED_STANDARD 0
#define PLAT_I2C_SPEED_FAST 1

#define PLAT_I2C_PROVENANCE_FIRMWARE 0
#define PLAT_I2C_PROVENANCE_PROBED 1

#define PLAT_I2C_CAP_STA 0x01
#define PLAT_I2C_CAP_PS0 0x02
#define PLAT_I2C_CAP_PS3 0x04
#define PLAT_I2C_CAP_INI 0x08
#define PLAT_I2C_CAP_INTERRUPT 0x10
#define PLAT_I2C_CAP_RESET 0x20

#pragma pack(push, 4)
typedef plat_u32 PLAT_I2C_TARGET;            /* zero invalid */
typedef struct _PLAT_I2C_CANDIDATE {
    plat_u32 Id, Owner, Generation;
    plat_u8 Address, Speed, Provenance, RegisterCount;
    plat_u16 Registers[4];
} PLAT_I2C_CANDIDATE;
typedef struct _PLAT_I2C_TARGET_INFO {
    plat_u8 Address, Speed, RegisterCount, Capabilities;
    plat_u16 Registers[4];
} PLAT_I2C_TARGET_INFO;
typedef struct _PLAT_I2C_BUS PLAT_I2C_BUS;
struct _PLAT_I2C_BUS {
    plat_u32 Size, Version;
    void (PLAT_CALL *Reference)(const PLAT_I2C_BUS *);
    void (PLAT_CALL *Release)(const PLAT_I2C_BUS *);
    int (PLAT_CALL *Inventory)(const PLAT_I2C_BUS *, plat_u16 Index,
                          PLAT_I2C_CANDIDATE *, plat_u16 *Total,
                          plat_u8 *Complete, plat_u8 *Fallback);
    int (PLAT_CALL *Open)(const PLAT_I2C_BUS *, plat_u32 Id, PLAT_I2C_TARGET *,
                     PLAT_I2C_TARGET_INFO *);
    void (PLAT_CALL *Close)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET);
    int (PLAT_CALL *Write)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, const plat_u8 *,
                      plat_u16, plat_u8 *NoBytes);
    int (PLAT_CALL *Read)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, plat_u8 *, plat_u16,
                     plat_u16 *Used, plat_u8 *NoBytes);
    int (PLAT_CALL *WriteRead)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, const plat_u8 *,
                          plat_u16, plat_u8 *, plat_u16, plat_u16 *Used, plat_u8 *NoBytes);
    int (PLAT_CALL *Evaluate)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, plat_u8 Method, plat_u32 *Sta);
    int (PLAT_CALL *Gpio)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, plat_u8 Op, plat_u8 *Value);
    int (PLAT_CALL *Poll)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, plat_u8 Op, plat_u8 *,
                     plat_u16, plat_u16 *Used, plat_u8 *NoBytes);
    int (PLAT_CALL *State)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET);
    void (PLAT_CALL *Attached)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET);
};
PLAT_EXTERN_C int PLAT_CALL PlatI2cBusValid(const PLAT_I2C_BUS *, plat_u32 Returned);
#pragma pack(pop)

#endif /* PLAT_I2C_BUS_H */
