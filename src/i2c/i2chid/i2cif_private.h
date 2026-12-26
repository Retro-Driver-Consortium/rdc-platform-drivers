/* Internal flat I2C provider hooks. */
#ifndef I2CIF_PRIVATE_H
#define I2CIF_PRIVATE_H

void i2cif_pool_start(void);
#include "platpublish.h"
#if PLAT_ACPI_IDENT_ENABLED
struct acpi_ident_node;
void i2cif_identity_join(const struct acpi_ident_node *, unsigned, u8 *);
u8 i2c_cached_identity(int);
#endif
void i2cif_pool_stop(void);

#include "i2cif.h"
#include "i2c_result.h"

/* Flat DesignWare target command budget and matching provider drain limit. */
/* Ten wire bits per byte, up to two addresses and 5 ms margin. */
#define DW_TARGET_WIRE_BUDGET_MS(speed, wn, rn) \
    (5 + (((plat_u32)(wn) + (rn) + 2) * \
          ((speed) == PLAT_I2C_SPEED_STANDARD ? 100 : 25) + 999) / 1000)
#define DW_TARGET_MAX_MS 1000
#define DW_TARGET_DRAIN_MS (5 + DW_TARGET_MAX_MS + 55 + 5)

const struct i2c_bus_if *i2cif_get(void);

/* Private direct-scope entry points. The native table remains v1. */
int i2cif_target_inventory(const struct i2c_client *, plat_u32 *, plat_u16,
                          struct i2c_inventory_entry *, plat_u32 *, plat_u16 *,
                          plat_u8 *, plat_u8 *);
int i2cif_target_open(const struct i2c_client *, i2c_handle,
                     const struct i2c_inventory_entry *, plat_u32, plat_u8,
                     plat_u8, PLAT_I2C_TARGET *, PLAT_I2C_TARGET_INFO *);
void i2cif_target_close(const struct i2c_client *, PLAT_I2C_TARGET);

int i2cif_target_xfer(const struct i2c_client *, PLAT_I2C_TARGET,
                      const plat_u8 *, plat_u16, plat_u8 *, plat_u16,
                      plat_u16 *, plat_u8 *);

int i2cif_target_gpio(const struct i2c_client *, PLAT_I2C_TARGET, plat_u8, plat_u8 *);

int i2cif_target_evaluate(const struct i2c_client *, PLAT_I2C_TARGET, plat_u8, plat_u32 *);
int i2cif_target_poll(const struct i2c_client *, PLAT_I2C_TARGET, plat_u8, plat_u8 *,
                      plat_u16, plat_u16 *, plat_u8 *);
int i2cif_target_state(const struct i2c_client *, PLAT_I2C_TARGET);
void i2cif_target_attached(const struct i2c_client *, PLAT_I2C_TARGET);
/* Required is a mask of the client's required PLAT_I2C_CAP_* method bits. */
int i2cif_target_methods_ready(const struct i2c_client *, PLAT_I2C_TARGET, plat_u8 Required);

#ifdef I2CIF_TARGET_AML
/* Resolve a stable provider-owned scope for the selected firmware route
   using discovery facts only. Return executable and explicitly denied
   method masks. Zero scope means no unambiguous firmware identity. */
plat_u8 i2cif_method_scope(const struct acpi_hidi2c *, unsigned, plat_u32 *, plat_u8 *);

typedef enum {
    I2C_METHOD_OK = PLAT_I2C_OK,
    I2C_METHOD_UNSUPPORTED = PLAT_I2C_UNSUPPORTED,
    I2C_METHOD_DENIED = PLAT_I2C_DENIED,
    I2C_METHOD_ERR = PLAT_I2C_ERR,
    I2C_METHOD_WAKE_FAILED = PLAT_I2C_WAKE_FAILED
} I2C_METHOD_OUTCOME;

/* Verify task context and check live under the IRQ gate before method entry
   and in the same gated section as every scoped hardware access. */
I2C_METHOD_OUTCOME i2cif_method_execute(plat_u32 Scope, plat_u8 Method, plat_u32 *Sta,
                                      int (*live)(void *), void *ctx);
#endif

#define I2C_TARGET_GPIO_G 1
struct gpio_pin_resource {
    char path[32];
    plat_u16 pin;
    plat_u8 output, polarity;
};

struct gpio_range {
    plat_u32 base, length;
    plat_u8 writable;
};

/* map is a bounded mapping identity, zero for no held mapping. */
struct gpio_grant {
    plat_u32 generation, offset;
    plat_u8 map, kind, flags;
    signed char status;
};

typedef int (*gpio_grant_live)(void *);
void acpi_target_gpio(const struct acpi_hidi2c *, unsigned, struct gpio_pin_resource [2]);
int acpi_gpio_ranges(const char *, char *, plat_u32 *, struct gpio_range *, unsigned);
int gpio_grant_prepare(struct gpio_grant *, const struct gpio_pin_resource *, plat_u32,
                       gpio_grant_live, void *);
int gpio_grant_access(const struct gpio_grant *, plat_u32, plat_u8, plat_u8 *,
                      gpio_grant_live, void *);
void gpio_grant_drop(struct gpio_grant *);

struct i2c_dw_outcome {
    int native;
    I2C_ISSUE_STATE issue;
    I2C_REVOCATION revoked;
    const I2C_TYPED_OUTCOME *typed;
    plat_u16 used;
};

/* The admission holds this context; live is called with interrupts masked. */
struct i2c_dw_grant {
    int (*live)(void *);
    void *ctx;
    int reserved;
};

struct i2cbus;
/* Claim and release under the IRQ gate. The caller holds the grant until
   it has captured the outcome, even if controller entry refuses the work. */
int i2c_dw_claim(struct i2cbus *);
void i2c_dw_release(struct i2cbus *);
void i2c_dw_target_xfer(struct i2cbus *, plat_u8, plat_u8, const plat_u8 *, plat_u16,
                        plat_u8 *, plat_u16, const struct i2c_dw_grant *,
                        struct i2c_dw_outcome *);

#define I2C_TRANSFER_LOSS(issue) \
    ((issue) == I2C_ISSUE_NONE ? I2C_REVOKE_BEFORE_COMMAND : \
     (issue) == I2C_ISSUE_ISSUED ? I2C_REVOKE_AFTER_ISSUE : I2C_REVOKE_UNKNOWN_PROGRESS)

/* Memory-only facts from the most recent discovery. */
int i2c_cached_devices(void);
plat_u32 i2c_cached_native_owner(int);
plat_u32 i2c_cached_speed(int, unsigned);
int i2cif_discovery_idle(plat_u32 owner);
int i2cif_address_held(plat_u32 owner, plat_u32 key, plat_u8 address);
int i2cif_probe(plat_u32 owner, plat_u32 key, plat_u8 address);
void i2c_cached_device(int, struct acpi_hidi2c *);
int i2c_cached_route(int, unsigned, plat_u32 *, plat_u32 *);

/* Internal controller hooks. Completion runs only after admission is
   closed and all admitted transfers have left. */
typedef void (*i2cif_finish)(plat_u32 owner, int hw);
int i2c_intree_held(void);
void i2cif_owner_started(plat_u32 owner);
int i2cif_owner_stopping(plat_u32 owner, int hw, i2cif_finish finish);
int i2cif_owner_suspended(plat_u32 owner, int hw, i2cif_finish finish);
/* Queue without dispatching and revoke the bus even if the queue is full.
   Complete queued teardown with hw clear after in-tree work and transfers. */
int i2cif_owner_stop_later(plat_u32 owner, i2cif_finish finish);
int i2cif_owner_suspend_later(plat_u32 owner, i2cif_finish finish);
int i2cif_shutdown(i2cif_finish finish);
void i2cif_pump(void);
void i2cif_dos_mode(void);
int i2cif_poll_context(int active);
int i2cif_stop_pending(plat_u32 owner);
int i2cif_can_stop(plat_u32 owner);
int i2cif_owner_present(plat_u32 owner);
int i2cif_owner_is_suspended(plat_u32 owner);
void i2cif_legacy_started(void);
void i2cif_notify_shutdown(void);
int i2cif_image_busy(void);
/* Close admission and recheck for work before committing to dynamic exit. */
int i2cif_reserve_exit(void);
void i2cif_image_ready(void);
int i2cif_force_exit(void);
plat_u32 i2cif_drain_timeouts(void);

#endif
