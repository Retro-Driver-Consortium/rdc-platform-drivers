/* i2cbus.h - I2C masters (dwi2c.c: Synopsys DesignWare controllers of the Intel LPSS and the
   AMD FCH) and GPIO pads (gpio.c) for the codec drivers and the HID over I2C touchpads */
#ifndef I2CBUS_H
#define I2CBUS_H
#ifndef CORE_H
#include "core.h"
#endif
#include "acpi.h"

/* The legacy addresses used when there is no ACPI HID description. */
#define I2C_USUAL_ADDRESSES { 0x15, 0x2C, 0x20, 0x10, 0x14, 0x24, 0x38, 0x4B, 0x5D }

struct i2cbus;
struct i2cbus *i2c_bus_get(const char *acpipath);       /* \_SB.PCI0.I2C1 -> its controller */
struct i2cbus *i2c_bus_pci(struct pcidev *p);           /* an LPSS I2C function -> its controller */
/* A busy controller did not issue any part of the transfer. */
#define I2C_XFER_BUSY (-3)
#define I2C_XFER_TIMEOUT_MS 20
int i2c_acpi_scanned(void);                           /* startup scan ran, even if empty */
int i2c_address_attached(struct i2cbus *b, u8 addr);
int i2c_pci_class(const struct pcidev *p);             /* is it an LPSS I2C function (class 0C80h, or 1180h with a listed id) */
int i2c_xfer(struct i2cbus *b, int addr, const u8 *w, int wn, u8 *r, int rn);
u32 i2c_bus_id(struct i2cbus *b);                       /* PCI bdf, else 0x10000 | ACPI index */
void i2c_bus_off(int hw);

/* Interface lookup enumerates only controllers already opened by the host.
   The key is the BDF for a PCI owner or the MMIO base for a firmware bus. */
int i2c_discovery_probe(struct i2cbus *, u8);
void i2c_store_fallback(struct i2cbus *, unsigned, int);
int i2c_cached_fallback(u32 owner, u32 key, unsigned *ack);
int i2c_bus_next(int *slot, u32 *owner, u32 *key);
int i2c_bus_lookup(const char *path, u32 bdf, u32 *owner, u32 *key);
struct i2cbus *i2c_bus_live(u32 owner, u32 key);

/* Owner mode is selected at entry; ALL preserves the original WINUSB path. */
#define I2C_OWN_NONE    0x10000UL
#define I2C_OWN_UNKNOWN 0x10001UL
#define I2C_OWN_ALL     0x10002UL

void i2c_bus_mode(u32 owner);
void i2c_resolve(const char *path, u32 *owner);
u32 i2c_bus_owner(struct i2cbus *b);
void i2c_bus_off_one(u32 owner, int hw);
void i2c_bus_revoke(u32 owner);                         /* caller holds irq */
int i2c_start_owner(struct pcidev *pcis, int n, u32 owner);
int i2c_stop_firmware(void);            /* all of I2C_OWN_NONE; the next start opens them again */
int i2c_suspend_firmware(void);         /* the same, and the clients keep their devices */
int i2c_firmware_intact(void);          /* the open ones still have their settings */
int i2c_firmware_missing(int again);    /* how many did not open; 1: the next start tries them again */
void i2c_firmware_fresh(void);          /* dwi2c.c, for the line above */
int i2c_stop_owner(u32 owner, int hw);
int i2c_suspend_owner(u32 owner);
void i2c_suspend(void);
extern volatile int i2c_busy;

/* A device's report engine passes its own context, including on tap timeout. */
struct ptp;
struct hiddev;
typedef void (*i2c_sink)(void *ctx, int absolute, int x, int y, int dz, int dw, int buttons);
void ptp_set_sink(struct ptp *p, i2c_sink sink, void *ctx);
void hid_mouse_set_sink(struct hiddev *h, i2c_sink sink, void *ctx);
void ptp_release_buttons(struct ptp *p);
void hid_mouse_release_buttons(struct hiddev *h);
struct hiddev *hid_mouse_new_checked(const u8 *rd, int n, int *nomem);

/* GPIO pads: level of a pad (0 / 1, -1 when unknown), output level */
int gpio_set(const char *ctlpath, u16 pin, int val);
int gpio_get(const char *ctlpath, u16 pin);
#endif
