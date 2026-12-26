#ifndef PLAT_I2C_9X_I2CIF_H
#define PLAT_I2C_9X_I2CIF_H

#include "acpi_hidi2c.h"
#include "acpi_ident.h"
#include "plat_i2c_bus.h"

typedef char plat_i2c_flat_int_width[sizeof(int) == 4 ? 1 : -1];

#define I2C_IF_VERSION    1
#define I2C_IF_NOT_READY (-2)
#define I2C_XFER_BUSY     (-3)
#define I2C_XFER_TIMEOUT_MS 20
/* bus_xfer allows two 2.5 ms enable waits. The data loop and STOP
   wait share one plat_ms deadline. Allow one coarse DOS BIOS tick
   (round 54.9 ms up to 55) and another 5 ms for rounding and overhead.
   Current DOS builds use the finer TSC clock. */
#define I2C_IF_DRAIN_MS   (5 + I2C_XFER_TIMEOUT_MS + 55 + 5)
#define I2C_OWN_NONE      0x10000UL
#define I2C_OWN_UNKNOWN   0x10001UL
#define I2C_OWN_ALL       0x10002UL
#define I2C_IF_IMAGE      I2C_OWN_ALL  /* image reference, separate from owner references */

#pragma pack(push, 4)
struct i2c_client {
    void (PLAT_CALL *attach)(plat_u32 owner);
    void (PLAT_CALL *detach)(plat_u32 owner, int hw);    /* NULL means the client cannot detach */
    void (PLAT_CALL *suspend)(plat_u32 owner);
    void (PLAT_CALL *resume)(plat_u32 owner);
    void (PLAT_CALL *shutdown)(void);
};

struct i2c_inventory_entry {
    struct acpi_hidi2c device;
    plat_u32 owner;
    int probed;
};

typedef plat_u32 i2c_handle;                   /* zero is the invalid handle */

struct i2c_bus_if {
    plat_u32 size, version;
    /* The client pointer identifies whose reference is being changed. Acquire
       I2C_IF_IMAGE before registration. Releasing it unregisters the client. */
    int (PLAT_CALL *addref)(plat_u32 owner, const struct i2c_client *client);
    void (PLAT_CALL *release)(plat_u32 owner, const struct i2c_client *client);
    void (PLAT_CALL *inventory)(struct i2c_inventory_entry *buf, int max, plat_u32 owner,
                      int *total, int *complete);
    i2c_handle (PLAT_CALL *open_bus)(const char *path, plat_u32 pci_bdf); /* path or, when NULL, BDF */
    /* I2C_XFER_BUSY means the transfer can be retried without losing data. */
    int (PLAT_CALL *xfer)(i2c_handle handle, int addr, const plat_u8 *w, int wn, plat_u8 *r, int rn);
    int (PLAT_CALL *gpio_get)(const char *path, plat_u16 pin);
    int (PLAT_CALL *gpio_set)(const char *path, plat_u16 pin, int val);
    /* Register from task context. Pending work is pumped before replay.
       Retry NOT_READY from task context if a callback or an in-flight
       transfer still holds up the queue. Acquire the image reference first.
       Callbacks may unregister themselves. */
    int (PLAT_CALL *register_client)(const struct i2c_client *client);
    void (PLAT_CALL *unregister_client)(const struct i2c_client *client);
};

#define PLAT_I2C_FLAT_ACQUIRE_VERSION 1
typedef struct _PLAT_I2C_FLAT_ACQUIRE_REPLY {
    plat_u32 Size, Version;
    const PLAT_I2C_BUS *Bus;
    void (PLAT_CALL *Drop)(const PLAT_I2C_BUS *);
} PLAT_I2C_FLAT_ACQUIRE_REPLY;
struct i2c_bus_if_v2 {
    struct i2c_bus_if v1;
    int (PLAT_CALL *target_inventory)(const struct i2c_client *, plat_u32 *Snapshot,
                                plat_u16 Index, struct i2c_inventory_entry *,
                                plat_u32 *Evidence, plat_u16 *Total,
                                plat_u8 *Complete, plat_u8 *Fallback);
    int (PLAT_CALL *target_open)(const struct i2c_client *, i2c_handle,
                           const struct i2c_inventory_entry *, plat_u32 Evidence,
                           plat_u8 Address,
                           plat_u8 Speed, PLAT_I2C_TARGET *, PLAT_I2C_TARGET_INFO *);
    void (PLAT_CALL *target_close)(const struct i2c_client *, PLAT_I2C_TARGET);
    int (PLAT_CALL *target_xfer)(const struct i2c_client *, PLAT_I2C_TARGET, const plat_u8 *, plat_u16,
                           plat_u8 *, plat_u16, plat_u16 *Used, plat_u8 *NoBytes);
    int (PLAT_CALL *target_gpio)(const struct i2c_client *, PLAT_I2C_TARGET, plat_u8 Op, plat_u8 *Value);
    int (PLAT_CALL *target_evaluate)(const struct i2c_client *, PLAT_I2C_TARGET, plat_u8 Method, plat_u32 *Sta);
    int (PLAT_CALL *target_poll)(const struct i2c_client *, PLAT_I2C_TARGET, plat_u8 Op, plat_u8 *, plat_u16,
                           plat_u16 *Used, plat_u8 *NoBytes);
    int (PLAT_CALL *target_state)(const struct i2c_client *, PLAT_I2C_TARGET);
    void (PLAT_CALL *target_attached)(const struct i2c_client *, PLAT_I2C_TARGET);
    int (PLAT_CALL *logical_acquire)(const struct i2c_client *,
                                PLAT_I2C_FLAT_ACQUIRE_REPLY *);
};
PLAT_EXTERN_C int PLAT_CALL i2c_bus_if_v2_valid(const struct i2c_bus_if *, int need_v2);

struct i2c_bus_if_v3 {                   /* 92 bytes on 32-bit flat */
    struct i2c_bus_if_v2 v2;             /* 0 .. 83, unchanged */
    int (PLAT_CALL *acpi_identity)(const struct i2c_client *,       /* 84 */
                                   const PLAT_I2C_BUS *Bus,
                                   plat_u32 Snapshot, plat_u32 Key,
                                   PLAT_ACPI_IDENT *);
    int (PLAT_CALL *acpi_input_nodes)(const struct i2c_client *,    /* 88 */
                                      plat_u16 Index, PLAT_ACPI_NODE *,
                                      plat_u16 *Total, plat_u8 *Complete);
};
PLAT_EXTERN_C int PLAT_CALL i2c_bus_if_acpi_valid(const struct i2c_bus_if *);
#pragma pack(pop)

#endif /* PLAT_I2C_9X_I2CIF_H */
