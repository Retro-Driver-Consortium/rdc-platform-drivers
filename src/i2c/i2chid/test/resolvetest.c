/* Exercise the shipped resolver and AML namespace checks with live PCI
   configuration and ACPI tables supplied by the test. */
#define mdelay tp_mdelay
#define udelay tp_udelay
#include "tp.h"
#undef mdelay
static void after_reset(void);
#undef udelay
#define udelay(us) do { tp_udelay(us); after_reset(); } while (0)
#include "pciraw.h"
#undef ACPI_H
#undef I2CBUS_H
#include "../../../core/i2cbus.h"

volatile int i2c_busy;
static struct pcidev config[5];
static int nconfig, scan_full, maps, writes, bad_component;
static u32 registers[0x1000 / 4], intel_registers[0x1000 / 4], psat_reg = 3;
static int psat_maps, legacy_open, bar_calls, bar_refuse, enables;
static u32 comp_version = 0x3131332A;            /* IC_COMP_VERSION the stub controller reports */
#define UCHAR u8
#include "ctrlcrs.inc"                          /* tables in the shape firmware has them */
#undef UCHAR
/* firmware memory, the two windows of a controller in ACPI mode, and what was touched */
static struct {
    int on, nvs_maps, held, dead;
    u32 nvs[16], window[0x1000 / 4], live[0x1000 / 4], power, tolud, decode;
    int held_at;                                /* register index of a reset that holds it, 0 without */
} rt;

/* the registers of a controller in ACPI mode answer once power is on */
static void mdelay(u32 ms)
{
    tp_mdelay(ms);
    if (rt.on && !(rt.power & 3)) memcpy(rt.window, rt.live, sizeof(rt.window));
}

/* and its component registers once its reset is released */
static void after_reset(void)
{
    if (rt.on && rt.held_at && rt.window[rt.held_at]) {
        rt.window[0xFC / 4] = 0x44570140;
        rt.window[0xF8 / 4] = comp_version;
    }
}

static void *plat_mmio(u32 phys, u32 len)
{
    if (rt.on) {
        if (len == 4 && phys >= 0x0F000000UL && phys < 0x0F000040UL) {
            rt.nvs_maps++;
            return &rt.nvs[(phys - 0x0F000000UL) / 4];
        }
        if (len == 4 && phys == (rt.nvs[2] | 0x84)) {
            psat_maps++;
            return &rt.power;
        }
        if (len == 0x1000 && phys == rt.nvs[1]) {
            maps++;
            return rt.window;
        }
        return NULL;
    }
    if (len == 4) {
        psat_maps++;
        return &psat_reg;
    }
    if (phys < 0xF0000000UL || len != sizeof(registers)) return NULL;
    maps++;
    if (phys == 0xF1405000) {
        intel_registers[0xFC / 4] = 0x44570140;
        return intel_registers;
    }
    memset(registers, 0, sizeof(registers));
    if (!bad_component) registers[0xFC / 4] = 0x44570140;
    registers[0xF8 / 4] = comp_version;
    return registers;
}
static int pci_scan(struct pcidev *out, int max)
{
    if (scan_full) return max;
    memcpy(out, config, nconfig * sizeof(*out));
    return nconfig;
}
int PLAT_CALL pci_fill(struct pcidev *out, int bus, int dev, int fn)
{
    int i;
    for (i = 0; i < nconfig; i++) {
        if (config[i].bus != bus || config[i].dev != dev || config[i].fn != fn) continue;
        *out = config[i];
        return 0;
    }
    return -1;
}
static int config_at(int bus, int dev, int fn)
{
    int i;
    for (i = 0; i < nconfig; i++)
        if (config[i].bus == bus && config[i].dev == dev && config[i].fn == fn) return i;
    return 31;
}
static u32 bridge_bar, bridge_bar2;
static int bridge_type;
static u16 lpc_id;                              /* the device id of the LPC bridge at 1F.0 */
plat_u16 PLAT_CALL pci_rd16(int bus, int dev, int fn, int off)
{
    if (off == 4) return (plat_u16)(rt.decode >> config_at(bus, dev, fn) & 1 ? 2 : 0);
    return (dev == 0x1F && off == 2) ? lpc_id : 0;
}
plat_u32 PLAT_CALL pci_rd32(int bus, int dev, int fn, int off)
{
    if (bus == 4 && dev == 0x11 && off == 0x0C) return (u32)bridge_type << 16;
    if (bus == 4 && dev == 0x11 && off == 0x10) return bridge_bar;
    if (bus == 4 && dev == 0x11 && off == 0x14) return bridge_type == 2 ? 0xF1401000UL : bridge_bar2;    /* 2: no BAR there */
    if (bus || dev || fn) return 0;
    return off == 0 ? 0x0C048086UL : off == 8 ? 0x06000000UL : off == 0x48 ? (rt.tolud ? 0xFED10001UL : 0) :
           off == 0xBC ? rt.tolud : 0;
}
static void pci_wr16(int bus, int dev, int fn, int off, u16 v)
{ (void)bus; (void)dev; (void)fn; (void)off; (void)v; writes++; }
void PLAT_CALL pci_enable(struct pcidev *p, int mem, int io, int master)
{ (void)p; (void)mem; (void)io; (void)master; writes++; enables++; }
static void pci_intx(struct pcidev *p, int on) { (void)p; (void)on; writes++; }
static int pci_find_cap(struct pcidev *p, u8 id) { (void)p; (void)id; return 0; }
static u32 bar_moves_to;                        /* a BAR above 4 GB is moved here */
static u32 pci_bar_mem(struct pcidev *p, int bar, u32 *size)
{
    (void)size;
    CHECK(legacy_open, "owner mode used the relocating BAR helper");
    bar_calls++;
    if (bar_refuse) return 0;
    if (legacy_open && (p->bar[bar] & 6) == 4 && p->bar[bar + 1]) {
        int i;
        p->bar[bar] = bar_moves_to | (p->bar[bar] & 15UL);
        p->bar[bar + 1] = 0;
        for (i = 0; i < nconfig; i++)
            if (config[i].bus == p->bus && config[i].dev == p->dev && config[i].fn == p->fn) {
                config[i].bar[bar] = p->bar[bar];
                config[i].bar[bar + 1] = 0;
            }
    }
    return legacy_open ? p->bar[bar] & ~15UL : 0;
}

#include "../../../core/acpi.c"
#include "../../../core/acpigpio.c"

#include "i2c_result.h"

static int trace_on, trace_rx, trace_stop, trace_loss, trace_count, trace_accesses, trace_stall;
static u32 trace_cmd[4], trace_speed[4], trace_abort;
static void trace_revoke(void);
static void trace_compete(void);
static int clock_case, clock_expired, raw_reads;
static unsigned deadline_elapsed;
static int hold_master, holding, abort_writes, abort_reads, abort_clears;
static int omit_hold_interrupt, rx_delay, rx_polls;
static int last_command, early_stop, late_rx, late_abort, stream_rx, grant_revoked;
static int activity_bits, tx_pending, stopped_active, setup_status_reads, deadline_rx_reads;
static int unregister_pending, scoped_revoked;
static const struct i2c_client scoped_client;
static u32 transfer_flags = 0x200;
static void (*on_transfer_enable)(void);
static void (*on_poll_complete)(void);

static u32 transfer_irq_save(void)
{
    u32 flags = transfer_flags;
    transfer_flags = 0;
    return flags;
}

static void transfer_irq_restore(u32 flags)
{
    transfer_flags = flags;
    if (flags && on_transfer_enable) {
        void (*callback)(void) = on_transfer_enable;
        on_transfer_enable = NULL;
        callback();
    }
    if (flags && unregister_pending) {
        unregister_pending = 0;
        transfer_flags = 0;
        i2cif_get()->unregister_client(&scoped_client);
        scoped_revoked = 1;
        transfer_flags = flags;
    }
}
static int active_reads, disable_reads, disable_writes, trace_writes, timing_writes;
static int compete, idle_observed, disabled_observed;

static int interrupt_transfer, retired_accesses, bar_retired;
static struct i2cbus *interrupted_bus;
static u32 transfer_ms(void);

static u32 read_register(u8 *reg)
{
    if (bar_retired) retired_accesses++;
    if (trace_on) {
        trace_accesses++;
        if (scoped_revoked)
            CHECK(reg == (u8 *)registers + 0x70 || reg == (u8 *)registers + 0x74 ||
                  reg == (u8 *)registers + 0x9C || reg == (u8 *)registers + 0x34 ||
                  reg == (u8 *)registers + 0x6C || reg == (u8 *)registers + 0x54,
                  "F only controller recovery reads after unregister");
        if (reg == (u8 *)registers + 0x6C && (registers[0x6C / 4] & 2)) {
            if (++abort_reads == 1) return 3;
            registers[0x6C / 4] = 1;
            holding = 0;
        }
        if (reg == (u8 *)registers + 0x54) {
            CHECK(!(registers[0x6C / 4] & 2), "F waits for ABORT before clearing it");
            abort_clears++;
        }
        if (reg == (u8 *)registers + 0x74) {
            if (tx_pending) { tx_pending--; return 1; }
            if (holding && trace_stall) return 256;
            if (early_stop == 2 && trace_count) {
                early_stop = 1;
                return 256;
            }
        }
        if (reg == (u8 *)registers + 0x70) {
            if (!trace_count) setup_status_reads++;
            if (active_reads) {
                if (compete) {
                    compete = 0;
                    trace_compete();
                }
                if (active_reads > 0) active_reads--;
                return activity_bits;
            }
            if (holding) return 0x21;
            if (stopped_active && last_command) {
                stopped_active--;
                return 0x21;
            }
            if (last_command && late_abort) trace_abort = 0x1000;
            idle_observed = 1;
        }
        if (reg == (u8 *)registers + 0x9C && !registers[0x6C / 4]) {
            if (disable_reads) {
                if (disable_reads > 0) disable_reads--;
                return 1;
            }
            disabled_observed = 1;
        }
        if (reg == (u8 *)registers + 0x34) {
            if (clock_case == 2 && last_command) {
                if (!raw_reads++) return 0;
                clock_expired = 1;
            }
            if (clock_case == 4 && last_command) clock_expired = 1;
            if (late_rx && last_command) { trace_rx++; late_rx = 0; }
            return (holding && !omit_hold_interrupt ? 0x2000 : 0) |
                   (trace_abort && trace_count ? 0x40 : 0) |
                   ((trace_stop && last_command) || (early_stop && trace_count) ? 0x200 : 0);
        }
        if (reg == (u8 *)registers + 0x78) {
            if (clock_case == 4 && clock_expired) deadline_rx_reads++;
            rx_polls++;
            if (rx_polls <= rx_delay) return 0;
            if (rx_delay) clock_expired = 1;
            return trace_rx;
        }
        if (reg == (u8 *)registers + 0x80) return trace_abort;
        if (reg == (u8 *)registers + 0x10) { trace_rx--; return 0xA5; }
    }
    if (reg == (u8 *)registers + 0x9C) return registers[0x6C / 4];
    return *(volatile u32 *)reg;
}

static void write_register(u8 *reg, u32 value)
{
    if (bar_retired) retired_accesses++;
    *(volatile u32 *)reg = value;
    if (!trace_on) return;
    trace_accesses++;
    trace_writes++;
    if (scoped_revoked)
        CHECK(reg == (u8 *)registers + 0x6C && (value == 0 || value == 3),
              "F only controller recovery writes after unregister");
    if (reg == (u8 *)registers) {
        timing_writes++;
        CHECK(idle_observed && disabled_observed && !registers[0x6C / 4],
              "F timing write requires idle and confirmed disable");
    }
    if (reg == (u8 *)registers + 0x10) {
        if (stream_rx && (value & 0x100)) {
            CHECK(trace_rx < stream_rx, "F read queue stays within RX depth");
            trace_rx++;
        }
        last_command = (value & 0x200) != 0;
        holding = hold_master && !last_command;
        if (trace_count < 4) {
            trace_cmd[trace_count] = value;
            trace_speed[trace_count] = registers[0] & 6;
        }
        trace_count++;
        if (clock_case == 1) clock_expired = 1;
        if (trace_loss == 2) trace_revoke();
        if (trace_loss == 4 && trace_count == 1) unregister_pending = 1;
    } else if (reg == (u8 *)registers + 0x6C) {
        if (!value) {
            CHECK(!active_reads, "F idle precedes disable");
            CHECK(!holding, "F held master aborts before disable");
            holding = 0;
            disabled_observed = 0;
            disable_writes++;
        } else if (value == 3) abort_writes++;
        else if (trace_loss == 1) trace_revoke();
        else if (trace_loss == 3) unregister_pending = 1;
    }
}

#undef RD32
#undef WR32
#define RD32(p) read_register(p)
#define WR32(p, v) write_register(p, v)
#define irq_save transfer_irq_save
#define irq_restore transfer_irq_restore
#define plat_ms transfer_ms
#ifndef OPT2_NORELOC
#define OPT2_NORELOC 0x0040                      /* winapi.h */
#endif
static int said;
static char said_line[160];
#pragma push_macro("kprintf")
#undef kprintf
#define kprintf(...) (sprintf(said_line, __VA_ARGS__), printf("%s", said_line), said += 1)
#include "../../../core/dwi2c.c"
#pragma pop_macro("kprintf")
#undef plat_ms

/* Use the shipped provider with an ACK-only catalog and no GPIO resources. */
#define inventory foreign_inventory
#if PLAT_ACPI_IDENT_ENABLED
u8 i2c_cached_identity(int i) { (void)i; return ACPI_IDENT_NONE; }
#endif
#include "../../../core/i2cif.c"
#undef inventory
#undef irq_restore
#undef irq_save

int i2c_intree_held(void) { return 0; }
int i2c_cached_devices(void) { return 0; }
u32 i2c_cached_native_owner(int i) { (void)i; return I2C_OWN_UNKNOWN; }
u32 i2c_cached_speed(int i, unsigned j) { (void)i; (void)j; return 0; }
void i2c_cached_device(int i, struct acpi_hidi2c *out) { (void)i; (void)out; }
int i2c_cached_route(int i, unsigned j, u32 *owner, u32 *key)
{ (void)i; (void)j; (void)owner; (void)key; return 0; }
int i2c_address_attached(struct i2cbus *bus, u8 addr) { (void)bus; (void)addr; return 0; }
int gpio_get(const char *path, u16 pin) { (void)path; (void)pin; return -1; }
int gpio_set(const char *path, u16 pin, int val) { (void)path; (void)pin; (void)val; return -1; }
int gpio_grant_prepare(struct gpio_grant *grant, const struct gpio_pin_resource *pin,
                       u32 generation, gpio_grant_live live, void *ctx)
{ (void)grant; (void)pin; (void)generation; (void)live; (void)ctx; return PLAT_I2C_NO_TARGET; }
int gpio_grant_access(const struct gpio_grant *grant, u32 generation, u8 op,
                      u8 *value, gpio_grant_live live, void *ctx)
{ (void)grant; (void)generation; (void)op; (void)value; (void)live; (void)ctx; return PLAT_I2C_NOT_READY; }
void gpio_grant_drop(struct gpio_grant *grant) { (void)grant; }

static const struct i2c_client scoped_client = {NULL, NULL, NULL, NULL, NULL};

static void trace_revoke(void)
{
    i2c_bus_revoke(interrupted_bus->owner);
    bar_retired = 1;
}

static void trace_reset(int rx, int stop, int loss)
{
    trace_count = trace_accesses = retired_accesses = bar_retired = 0;
    trace_rx = rx;
    trace_stop = stop;
    trace_loss = loss;
    trace_abort = 0;
    scoped_revoked = unregister_pending = 0;
    clock_case = clock_expired = raw_reads = 0;
    deadline_elapsed = 20;
    hold_master = holding = abort_writes = abort_reads = abort_clears = 0;
    omit_hold_interrupt = rx_delay = rx_polls = 0;
    last_command = early_stop = late_rx = late_abort = stream_rx = grant_revoked = 0;
    activity_bits = 1;
    tx_pending = stopped_active = setup_status_reads = deadline_rx_reads = 0;
    idle_observed = disabled_observed = 0;
    active_reads = disable_reads = disable_writes = trace_writes = timing_writes = 0;
}

static void trace_compete(void)
{
    u8 byte = 0x62;
    int before = trace_writes;
    CHECK(i2c_xfer(interrupted_bus, 0x16, &byte, 1, NULL, 0) == I2C_XFER_BUSY &&
          trace_writes == before, "F competing native transfer cannot write during setup");
}

static int trace_grant_live(void *ctx)
{
    (void)ctx;
    return !grant_revoked;
}

static void revoke_trace_grant(void)
{
    grant_revoked = 1;
}

static void check_transfer_trace(void)
{
    struct i2cbus *bus = &owned[0];
    struct i2c_dw_outcome out;
    struct i2c_dw_grant grant = {trace_grant_live, NULL, 0};
    u8 w = 0x42, r[2], no_bytes;
    memset(bus, 0, sizeof(*bus));
    memset(registers, 0, sizeof(registers));
    bus->r = (u8 *)registers;
    bus->owner = 0xA8;
    CHECK(!bus_init(bus, 0xF0000000UL, 3, 0), "F trace initializes controller");
    bus->live = 1;
    interrupted_bus = bus;
    trace_on = 1;
    trace_reset(0, 1, 0);
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, &w, 1, NULL, 0, &grant, &out);
    CHECK(!out.native && out.issue == I2C_ISSUE_ISSUED && !out.used &&
          trace_count == 1 && trace_cmd[0] == (w | CMD_STOP) && trace_speed[0] == 2,
          "F write only at standard timing");
    trace_reset(1, 1, 0);
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, NULL, 0, r, 1, &grant, &out);
    CHECK(!out.native && out.used == 1 && r[0] == 0xA5 && trace_count == 1 &&
          trace_cmd[0] == (CMD_READ | CMD_STOP) && trace_speed[0] == 4,
          "F read only changes timing at the same address and issues a read command");
    trace_reset(1, 1, 0);
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, &w, 1, r, 2, &grant, &out);
    CHECK(out.native == -1 && !out.typed && !out.used &&
          out.issue == I2C_ISSUE_ISSUED && trace_count == 3 && trace_speed[2] == 2 &&
          trace_cmd[0] == w && trace_cmd[1] == (CMD_READ | CMD_RESTART) &&
          trace_cmd[2] == (CMD_READ | CMD_STOP) &&
          I2cMapResult(out.native, out.issue, out.revoked, out.typed, &no_bytes) == PLAT_I2C_ERR &&
          !no_bytes, "F combined repeated start and terminal short read reports ERR");
    trace_reset(0, 1, 0);
    CHECK(!i2c_xfer(bus, 0x15, &w, 1, NULL, 0) && trace_count == 1 && trace_speed[0] == 4,
          "F intervening native transfer uses fast timing at the same address");
    trace_reset(0, 1, 0);
    trace_abort = (2UL << 23) | 8;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, &w, 1, NULL, 0, &grant, &out);
    CHECK(out.native == -1 && out.typed && out.typed->Result == PLAT_I2C_NACK && !out.used,
          "F affirmative data NACK wins over STOP");
    trace_reset(0, 1, 0);
    CHECK(!i2c_xfer(bus, 0x15, &w, 1, NULL, 0) && trace_speed[0] == 4,
          "F native fast timing after failed suffix transfer");
    trace_reset(0, 0, 0);
    trace_stall = 1;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, &w, 1, NULL, 0, &grant, &out);
    CHECK(out.native == -1 && out.typed && out.typed->Result == PLAT_I2C_TIMEOUT && trace_count == 1,
          "F missing STOP times out with a stalled clock and without replay");
    trace_stall = 0;
    trace_reset(0, 1, 1);
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, &w, 1, NULL, 0, &grant, &out);
    CHECK(out.revoked == I2C_REVOKE_BEFORE_COMMAND && out.issue == I2C_ISSUE_NONE &&
          !trace_count && !retired_accesses, "F loss during setup stops before command");
    CHECK(I2cMapResult(out.native, out.issue, out.revoked, out.typed, &no_bytes) ==
          PLAT_I2C_NOT_READY && no_bytes, "F setup-loss trace maps to proven zero commands");
    bar_retired = 0;
    trace_on = 0;
    CHECK(!bus_init(bus, 0xF0000000UL, 3, 0), "F loss trace restarts controller");
    trace_on = 1;
    trace_reset(0, 1, 2);
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, NULL, 0, r, 2, &grant, &out);
    CHECK(out.revoked == I2C_REVOKE_AFTER_ISSUE && out.issue == I2C_ISSUE_ISSUED &&
          trace_count == 1 && !out.used && !retired_accesses,
          "F loss at first read command gives issued evidence and no late access");
    CHECK(I2cMapResult(out.native, out.issue, out.revoked, out.typed, &no_bytes) ==
          PLAT_I2C_NOT_READY && !no_bytes && !out.used,
          "F command-loss trace maps to discarded read and no replay guarantee");
    trace_on = bar_retired = 0;
    CHECK(!bus_init(bus, 0xF0000000UL, 3, 0), "F initializes review trace");
    trace_on = 1;

    trace_reset(0, 1, 0);
    clock_case = 1;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, &w, 1, r, 2, &grant, &out);
    CHECK(out.native == -1 && out.typed && out.typed->Result == PLAT_I2C_TIMEOUT &&
          trace_count == 1, "F wrapped deadline stops commands still pending");
    trace_reset(0, 1, 0);
    clock_case = 2;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, &w, 1, NULL, 0, &grant, &out);
    CHECK(out.native == -1 && out.typed && out.typed->Result == PLAT_I2C_TIMEOUT &&
          trace_count == 1, "F wrapped deadline rejects a late STOP");

    trace_on = 0;
    CHECK(!bus_init(bus, 0xF0000000UL, 3, 0), "F restarts before delayed disable trace");
    trace_on = 1;
    trace_reset(0, 1, 0);
    active_reads = 2;
    disable_reads = 3;
    compete = 1;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, &w, 1, NULL, 0, &grant, &out);
    CHECK(!out.native && !compete && timing_writes == 1 && trace_count == 1,
          "F timing waits for activity and delayed disable under reservation");
    trace_reset(0, 1, 0);
    active_reads = -1;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, &w, 1, NULL, 0, &grant, &out);
    CHECK(out.native && !trace_writes, "F persistent activity refuses setup without writes");

    trace_on = 0;
    CHECK(!bus_init(bus, 0xF0000000UL, 3, 0), "F restarts before failed disable trace");
    trace_on = 1;
    trace_reset(0, 1, 0);
    disable_reads = -1;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, &w, 1, NULL, 0, &grant, &out);
    CHECK(out.native && disable_writes == 1 && trace_writes == 1,
          "F failed disable refuses setup without further writes");
    trace_reset(0, 1, 0);
    CHECK(i2c_xfer(bus, 0x16, &w, 1, NULL, 0) && !trace_writes,
          "F uncertain controller refuses peer writes until restart");
    trace_on = 0;
    memset(bus, 0, sizeof(*bus));
}

static void check_deciding_transfer_trace(void)
{
    struct i2cbus *bus = &owned[0];
    struct i2c_dw_outcome out;
    struct i2c_dw_grant grant = {trace_grant_live, NULL, 0};
    u8 r[1000];
    const u16 lengths[] = {300, 1000};
    const unsigned limits[] = {36, 31};
    u8 w = 0x42, writes[2] = {0x42, 0x43};
    int i, elapsed;

    memset(bus, 0, sizeof(*bus));
    memset(registers, 0, sizeof(registers));
    bus->r = (u8 *)registers;
    CHECK(!bus_init(bus, 0xF0000000UL, 3, 0), "F initializes deciding transfer trace");
    bus->live = 1;
    trace_on = 1;
    bus->rxdepth = 2;

    trace_reset(0, 1, 0);
    grant_revoked = 1;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, &w, 1, NULL, 0, &grant, &out);
    CHECK(out.revoked == I2C_REVOKE_BEFORE_COMMAND && !trace_accesses &&
          out.native == I2C_IF_NOT_READY, "F revoked grant refused at reservation");

    trace_reset(0, 1, 0);
    late_rx = 1;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, NULL, 0, r, 1, &grant, &out);
    CHECK(!out.native && out.used == 1 && r[0] == 0xA5 && !trace_rx,
          "F receives final byte arriving after drain");

    trace_reset(0, 1, 0);
    late_abort = 1;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, &w, 1, NULL, 0, &grant, &out);
    CHECK(out.native == -1 && !out.typed && !out.used && abort_clears,
          "F detects abort arriving between STOP and idle");

    trace_reset(0, 1, 0);
    trace_abort = 0x1001;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, &w, 1, NULL, 0, &grant, &out);
    CHECK(out.native == -1 && !out.typed && !out.used && !registers[IC_ENABLE / 4] &&
          bus->timing == 0 && bus->tar == -1 && !bus->unavailable,
          "F mixed NACK is ERR and same-timing failure disables and invalidates");

    trace_reset(0, 1, 0);
    stopped_active = 2;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, &w, 1, NULL, 0, &grant, &out);
    CHECK(!out.native && !stopped_active, "F STOP completion waits for idle");

    for (i = 0; i < 2; i++) {
        trace_reset(0, 1, 0);
        activity_bits = 0x20;
        active_reads = i ? 0 : 2;
        tx_pending = i ? 2 : 0;
        i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, &w, 1, NULL, 0, &grant, &out);
        CHECK(!out.native && setup_status_reads == 3 && !timing_writes,
              "F same-timing setup waits for %s", i ? "TXFLR" : "MST_ACTIVITY");
    }

    trace_reset(0, 1, 0);
    stream_rx = bus->rxdepth;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, NULL, 0, r, 5, &grant, &out);
    CHECK(!out.native && out.used == 5 && trace_count == 5 && !trace_rx,
          "F long read drains in RX-depth batches");

    trace_reset(0, 1, 0);
    early_stop = stream_rx = 1;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, &w, 1, r, 1, &grant, &out);
    CHECK(out.native == -1 && !out.typed && !out.used && trace_count == 1,
          "F early STOP refuses the next command");
    trace_reset(0, 1, 0);
    early_stop = 2;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, writes, 2, NULL, 0, &grant, &out);
    CHECK(out.native == -1 && !out.typed && trace_count == 1,
          "F early STOP after a batch refuses terminal success");

    for (i = 0; i < 2; i++) {
        trace_reset(0, 0, 0);
        hold_master = 1;
        omit_hold_interrupt = i;
        clock_case = i ? 0 : 1;
        trace_stall = i;
        i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, &w, 1, r, 1, &grant, &out);
        CHECK(out.native == -1 && out.typed && out.typed->Result == PLAT_I2C_TIMEOUT &&
              trace_count == 1 && !registers[IC_ENABLE / 4] && !bus->unavailable &&
              abort_writes == 1 && abort_reads == 2 && abort_clears == 1,
              "F held transfer recovers after %s", i ? "loop timeout" : "deadline refusal");
        trace_stall = 0;
        trace_reset(0, 1, 0);
        CHECK(!i2c_xfer(bus, 0x16, &w, 1, NULL, 0) && timing_writes == 1,
              "F peer uses fast timing after held transfer");
        if (bus->unavailable) {
            trace_on = 0;
            CHECK(!bus_init(bus, 0xF0000000UL, 3, 0), "F restarts failed recovery fixture");
            trace_on = 1;
        }
    }

    /* A native timeout at unchanged timing leaves an earlier command held. */
    trace_reset(0, 0, 0);
    hold_master = 1;
    trace_stall = 1;
    clock_case = 1;
    deadline_elapsed = 21;
    CHECK(i2c_xfer(bus, 0x16, writes, 2, NULL, 0) && trace_count == 1 &&
          holding && !abort_writes, "F native timeout leaves a prior hold");
    trace_stall = clock_case = trace_count = 0;
    /* Revoke only the request after reservation, before it can queue a command. */
    on_transfer_enable = revoke_trace_grant;
    i2c_dw_target_xfer(bus, 0x16, PLAT_I2C_SPEED_FAST, &w, 1, NULL, 0, &grant, &out);
    CHECK(out.revoked == I2C_REVOKE_BEFORE_COMMAND && !trace_count &&
          abort_writes == 1 && abort_reads == 2 && abort_clears == 1 && !holding,
          "F stale hold interrupt aborts without pending commands");

    trace_reset(0, 1, 0);
    stream_rx = bus->rxdepth;
    rx_delay = 100001;
    clock_case = 3;
    deadline_elapsed = 35;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, NULL, 0, r, 300, &grant, &out);
    CHECK(!out.native && out.used == 300 && rx_polls > rx_delay,
          "F long target completes after more than 100000 loop iterations");

    trace_reset(0, 1, 0);
    rx_delay = 200000;
    clock_case = 3;
    deadline_elapsed = 36;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_STANDARD, NULL, 0, r, 300, &grant, &out);
    CHECK(out.typed && out.typed->Result == PLAT_I2C_TIMEOUT && !out.used &&
          rx_polls == rx_delay && !clock_expired,
          "F stalled target times out at 200000 loop iterations (got %d)", rx_polls);

    for (i = 0; i < 2; i++) {
        for (elapsed = 0; elapsed < 2; elapsed++) {
            trace_reset(0, 1, 0);
            stream_rx = bus->rxdepth;
            clock_case = 4;
            deadline_elapsed = limits[i] - 1 + elapsed;
            i2c_dw_target_xfer(bus, 0x15, i % 2 ? PLAT_I2C_SPEED_FAST : PLAT_I2C_SPEED_STANDARD,
                               NULL, 0, r, lengths[i], &grant, &out);
            CHECK(trace_count == lengths[i] &&
                  (elapsed ? (out.typed && out.typed->Result == PLAT_I2C_TIMEOUT && !out.used)
                          : (!out.native && out.used == lengths[i])),
                  "F target STOP budget length %u speed %u at %u ms",
                  lengths[i], i % 2, deadline_elapsed);
            trace_reset(0, 1, 0);
            stream_rx = bus->rxdepth;
            clock_case = 1;
            deadline_elapsed = limits[i] - 1 + elapsed;
            i2c_dw_target_xfer(bus, 0x15, i ? PLAT_I2C_SPEED_FAST : PLAT_I2C_SPEED_STANDARD,
                               NULL, 0, r, lengths[i], &grant, &out);
            CHECK(elapsed ? (out.typed && out.typed->Result == PLAT_I2C_TIMEOUT &&
                             !out.used && trace_count == 1)
                          : (!out.native && out.used == lengths[i] && trace_count == lengths[i]),
                  "F target command budget length %u speed %u at %u ms",
                  lengths[i], i, deadline_elapsed);
        }
    }

    for (elapsed = 19; elapsed <= 20; elapsed++) {
        trace_reset(0, 1, 0);
        clock_case = 1;
        deadline_elapsed = elapsed;
        stream_rx = 1;
        i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, &w, 1, r, 1, &grant, &out);
        CHECK(elapsed == 19 ? (!out.native && out.used == 1 && trace_count == 2)
                            : (out.typed && out.typed->Result == PLAT_I2C_TIMEOUT && trace_count == 1),
              "F command deadline at %u ms", elapsed);
    }

    trace_reset(0, 0, 0);
    clock_case = 4;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, NULL, 0, r, 1, &grant, &out);
    CHECK(out.typed && out.typed->Result == PLAT_I2C_TIMEOUT && !deadline_rx_reads,
          "F expired loop does not start another RX drain");

    {
        static u8 big[39798];
        const u16 over[] = {9948, 39798};
        const u8 over_speeds[] = {PLAT_I2C_SPEED_STANDARD, PLAT_I2C_SPEED_FAST};
        unsigned k;
        for (k = 0; k < ARRAY_SIZE(over); k++) {
            trace_reset(0, 1, 0);
            i2c_dw_target_xfer(bus, 0x15, over_speeds[k], &w, 1, big, over[k], &grant, &out);
            CHECK(out.native == -1 && !out.used && !trace_accesses && !bus->transferring,
                  "F engine refuses %u bytes above the 1000 ms budget before MMIO", over[k] + 1);
        }
    }
    trace_reset(0, 1, 0);
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, &w, 1, NULL, 0, &grant, &out);
    CHECK(!out.native, "F primes same-timing recovery disable trace");
    trace_reset(0, 1, 0);
    trace_abort = 0x1000;
    disable_reads = -1;
    i2c_dw_target_xfer(bus, 0x15, PLAT_I2C_SPEED_FAST, &w, 1, NULL, 0, &grant, &out);
    CHECK(out.native == -1 && bus->unavailable && trace_count == 1 && disable_writes == 1,
          "F failed recovery disable makes controller unavailable");
    CHECK(!i2c_dw_claim(bus) && !bus->transferring,
          "F unavailable controller refuses a reservation claim");
    trace_on = 0;
    memset(bus, 0, sizeof(*bus));
}

static const struct i2c_client poll_client = { NULL, NULL, NULL, NULL, NULL };
static PLAT_I2C_TARGET poll_peer, poll_target;

static void poll_while_controller_held(void)
{
    u8 byte = 0, no_bytes = 9;
    u16 used = 9;
    int before = trace_accesses;

    CHECK(owned[0].transferring, "H competing transfer holds the controller at IRQ restore");
    CHECK(i2cif_target_poll(&poll_client, poll_target, PLAT_I2C_POLL_START,
                           &byte, 1, &used, &no_bytes) == PLAT_I2C_NOT_READY &&
          !used && no_bytes == 1 && trace_accesses == before,
          "H START against a held controller refuses without register access");
    CHECK(owned[0].transferring, "H refused START leaves the competitor's claim intact");
}

static void arm_poll_at_peer_claim(void)
{
    /* Target admission restores IRQs before the DesignWare claim. */
    on_transfer_enable = poll_while_controller_held;
}

static void compete_with_poll(const char *boundary)
{
    u8 byte = 0x62, no_bytes = 0;
    u16 used = 0;
    int before = trace_accesses;
    CHECK(i2cif_target_xfer(&poll_client, poll_peer, &byte, 1, NULL, 0, &used, &no_bytes) ==
          PLAT_I2C_NOT_READY && !used && no_bytes && trace_accesses == before,
          "H second target cannot reach DesignWare at Poll %s", boundary);
    before = trace_accesses;
    CHECK(i2c_xfer(&owned[0], 0x16, &byte, 1, NULL, 0) == I2C_XFER_BUSY &&
          trace_accesses == before, "H native competitor cannot reach DesignWare at Poll %s", boundary);
}

static void compete_at_poll_admission(void)
{
    compete_with_poll("admission");
}

static struct target_slot *polled_target;
static int poll_completion_seen;

static void compete_at_poll_completion(void)
{
    poll_completion_seen = 1;
    CHECK(polled_target && polled_target->polling && polled_target->inflight == 1,
          "H controller completion runs while Poll still holds target admission");
    compete_with_poll("controller completion");
}

static int ceiling_admitted;
static struct target_slot *ceiling_target;

static void observe_ceiling_admission(void)
{
    ceiling_admitted = ceiling_target->inflight != 0;
}

static void check_transfer_ceiling(PLAT_I2C_TARGET token)
{
    static u8 r[39799];
    const u16 lengths[] = {9948, 39798};
    const u8 speeds[] = {PLAT_I2C_SPEED_STANDARD, PLAT_I2C_SPEED_FAST};
    struct target_slot *t = live_target(client_index(&poll_client), NULL, token);
    u8 saved_speed = t->info.Speed, no_bytes, w = 0x42;
    u16 used;
    unsigned i;
    int result;
    ceiling_target = t;
    for (i = 0; i < ARRAY_SIZE(lengths); i++) {
        t->info.Speed = speeds[i];
        trace_reset(0, 1, 0);
        stream_rx = owned[0].rxdepth;
        ceiling_admitted = 0;
        on_transfer_enable = observe_ceiling_admission;
        result = i2cif_target_xfer(&poll_client, token, &w, 1, r, lengths[i], &used, &no_bytes);
        CHECK(result == PLAT_I2C_ERR && !used && !no_bytes &&
              !ceiling_admitted && !trace_accesses,
              "F target ceiling rejects %u bytes before admission and MMIO", lengths[i] + 1);
        on_transfer_enable = NULL;

        trace_reset(0, 1, 0);
        stream_rx = owned[0].rxdepth;
        clock_case = 4;
        deadline_elapsed = 999;
        result = i2cif_target_xfer(&poll_client, token, &w, 1, r, lengths[i] - 1, &used, &no_bytes);
        CHECK(!result && used == lengths[i] - 1 && trace_count == lengths[i],
              "F target ceiling accepts %u bytes", lengths[i]);
    }
    t->info.Speed = saved_speed;
}

static void check_poll_controller(i2c_handle handle)
{
    const struct i2c_bus_if *api = i2cif_get();
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET target = 0;
    u32 cookie = 0, evidence;
    u16 total, used;
    u8 complete, fallback, byte, no_bytes;
    struct i2c_dw_grant grant = {trace_grant_live, NULL, 1};
    struct i2c_dw_outcome out;
    int opened = !api->addref(I2C_IF_IMAGE, &poll_client) &&
                 !api->register_client(&poll_client) &&
                 !i2cif_target_inventory(&poll_client, &cookie, 0, &entry, &evidence,
                                         &total, &complete, &fallback) &&
                 !i2cif_target_open(&poll_client, handle, &entry, evidence, 0x15, 0,
                                    &target, &info) &&
                 !i2cif_target_inventory(&poll_client, &cookie, 1, &entry, &evidence,
                                         &total, &complete, &fallback) &&
                 !i2cif_target_open(&poll_client, handle, &entry, evidence, 0x2C, 0,
                                    &poll_peer, &info);
    CHECK(opened, "H opens two targets on the same real controller");
    if (opened) {
        trace_on = 1;
        trace_reset(1, 1, 0);
        polled_target = live_target(client_index(&poll_client), NULL, target);
        on_transfer_enable = compete_at_poll_admission;
        poll_completion_seen = 0;
        on_poll_complete = compete_at_poll_completion;
        CHECK(i2cif_target_poll(&poll_client, target, PLAT_I2C_POLL_START,
                               &byte, 1, &used, &no_bytes) == PLAT_I2C_OK &&
              !on_transfer_enable && byte == 0xA5 && used == 1 && !no_bytes &&
              trace_count == 1, "H only Poll issues a command across both IRQ restore boundaries");
        CHECK(poll_completion_seen, "H Poll runs the controller completion injection");
        on_transfer_enable = NULL;
        on_poll_complete = NULL;
        trace_reset(0, 1, 0);
        CHECK(!i2c_xfer(&owned[0], 0x16, &byte, 1, NULL, 0) && trace_count == 1,
              "H controller is reusable after Poll publishes its outcome");
        poll_target = target;
        trace_reset(0, 1, 0);
        on_transfer_enable = poll_while_controller_held;
        CHECK(i2c_xfer(&owned[0], 0x16, &byte, 1, NULL, 0) == 0 &&
              !on_transfer_enable && !owned[0].transferring && trace_count == 1,
              "H native transfer completes and releases its claim after refusing Poll");

        trace_reset(0, 1, 0);
        on_transfer_enable = arm_poll_at_peer_claim;
        CHECK(i2cif_target_xfer(&poll_client, poll_peer, &byte, 1, NULL, 0,
                               &used, &no_bytes) == PLAT_I2C_OK &&
              !on_transfer_enable && !owned[0].transferring && trace_count == 1,
              "H peer transfer completes and releases its claim after refusing Poll");
        on_transfer_enable = NULL;

        trace_reset(0, 1, 0);
        i2c_dw_target_xfer(&owned[0], 0x15, PLAT_I2C_SPEED_STANDARD,
                           &byte, 1, NULL, 0, &grant, &out);
        CHECK(out.native == I2C_XFER_BUSY && !trace_accesses && !owned[0].transferring,
              "H reserved DesignWare transfer without a claim refuses before register access");
        CHECK(i2c_xfer(&owned[0], 0x16, &byte, 1, NULL, 0) == 0 && trace_count == 1,
              "H controller is reusable after refusing a reserved transfer without a claim");
        check_transfer_ceiling(target);
        trace_on = 0;
    }
    i2cif_target_close(&poll_client, poll_peer);
    i2cif_target_close(&poll_client, target);
    api->release(I2C_IF_IMAGE, &poll_client);
}

static void check_scoped_transfer_trace(void)
{
    const struct i2c_bus_if *api = i2cif_get();
    struct i2cbus *bus = &owned[0];
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET target;
    PLAT_I2C_TARGET_INFO info;
    u32 cookie, evidence;
    i2c_handle handle;
    u8 w = 0x42, r[2], no_bytes, complete, fallback;
    u16 used, total;
    int loss, result;

    i2c_bus_mode(0xA8);
    memset(registers, 0, sizeof(registers));
    registers[IC_COMP_TYPE / 4] = DW_TYPE;
    registers[IC_COMP_VERSION / 4] = comp_version;
    bus->r = (u8 *)registers;
    bus->owner = 0xA8;
    CHECK(!bus_init(bus, 0xF0000000UL, 3, 0), "F initializes shared controller");
    bus->live = 1;
    i2c_store_fallback(bus, 3, 1);
    i2cif_owner_started(0xA8);
    handle = api->open_bus(NULL, 0xA8);
    check_poll_controller(handle);
    for (loss = 3; loss <= 4; loss++) {
        cookie = 0;
        if (api->addref(I2C_IF_IMAGE, &scoped_client) ||
            api->register_client(&scoped_client) ||
            i2cif_target_inventory(&scoped_client, &cookie, 0, &entry, &evidence,
                                   &total, &complete, &fallback) ||
            i2cif_target_open(&scoped_client, handle, &entry, evidence, 0x15, 0,
                              &target, &info)) {
            CHECK(0, "F opens a scoped target on the shared controller");
            break;
        }
        trace_reset(0, 1, loss);
        hold_master = loss == 4;
        trace_on = 1;
        result = i2cif_target_xfer(&scoped_client, target, &w, 1, r, 2, &used, &no_bytes);
        CHECK(scoped_revoked && bus->live && !bus->revoked &&
              result == PLAT_I2C_NOT_READY && !used && no_bytes == (loss == 3) &&
              trace_count == (loss == 4),
              "F unregister during %s leaves %d commands and reports NoBytes=%d",
              loss == 3 ? "setup" : "combined transfer", trace_count, no_bytes);
        if (loss == 4)
            CHECK(!registers[IC_ENABLE / 4] && !bus->unavailable && abort_writes == 1 &&
                  abort_reads == 2 && abort_clears == 1, "F revoked held transfer releases controller");
        trace_reset(0, 1, 0);
        CHECK(!api->xfer(handle, 0x16, &w, 1, NULL, 0) && trace_count == 1,
              "F peer can still use the controller after unregister");
        trace_on = 0;
        i2cif_target_close(&scoped_client, target);
        api->release(I2C_IF_IMAGE, &scoped_client);
    }
    CHECK(i2cif_force_exit(), "F controller fixture exits");
    memset(bus, 0, sizeof(*bus));
}

static u32 transfer_ms(void)
{
    /* The one-byte Poll reads RXFLR for its byte and again after STOP/idle.
       This final deadline check follows the empty RXFLR read and its IRQ
       restore. The next restore is controller_xfer's completion restore. */
    if (on_poll_complete && rx_polls == 2 && !trace_rx && transfer_flags) {
        on_transfer_enable = on_poll_complete;
        on_poll_complete = NULL;
    }
    if (interrupt_transfer) {
        u32 f = irq_save();
        interrupt_transfer = 0;
        CHECK(interrupted_bus->transferring && registers[IC_ENABLE / 4] == 1,
              "stop interrupts an active DesignWare transfer");
        i2c_bus_revoke(interrupted_bus->owner);
        bar_retired = 1;
        irq_restore(f);
    }
    if (clock_case) return 0xFFFFFFFAUL + (clock_expired ? deadline_elapsed : 0);
    return trace_stall ? 0 : plat_ms();
}

static void expect(const char *path, u32 want)
{
    u32 owner = 0;
    i2c_bus_mode(I2C_OWN_NONE);
    i2c_resolve(path, &owner);
    CHECK(owner == want, "%s resolved to %lx, expected %lx", path, (unsigned long)owner, (unsigned long)want);
    CHECK(!maps && !writes, "resolving does not map hardware or write PCI configuration");
}

static void fill(int i, int bus, int dev, int fn, plat_u32 bar)
{
    config[i].bus = (u8)bus;
    config[i].dev = (u8)dev;
    config[i].fn = (u8)fn;
    config[i].cls = 0x0C;
    config[i].sub = 0x80;
    config[i].vendor = 0x8086;
    config[i].bar[0] = bar;
}

/* Hand-built AML for a root bridge and its PCI I2C controller. */
#define PCI0_PATH "\x5C\x2E_SB_PCI0"
#define PCI0_DEVICE "\x5B\x82\x19" PCI0_PATH "\x08_HID\x0DPNP0A03\x00"
#define SA8_DEVICE "\x5B\x82\x0F" "SA8_\x08_ADR\x0C\x00\x00\x15\x00"
#define CONTROLLER_SCOPE "\x10\x1C_SB_\x10\x16PCI0" SA8_DEVICE
#define PCI0_SCOPE "\x10\x0B" PCI0_PATH
#define SA8_SCOPE "\x10\x10\x5C\x2F\x03_SB_PCI0SA8_"

static void check_namespace_scans(void)
{
    static const u8 field_table[] = PCI0_DEVICE
        "\x10\x29" PCI0_PATH
        "\x5B\x80PCST\x01\x0B\x00\xAE\x0A\x08"  /* OperationRegion (PCST, SystemIO, 0xAE00, 8) */
        "\x5B\x81\x10PCST\x43PCIU\x20PCID\x20"   /* Field length 0x10 looks like Scope */
        CONTROLLER_SCOPE;
    static const u8 methods[] = PCI0_DEVICE CONTROLLER_SCOPE
        "\x14\x12MTH0\x00"                       /* Method (MTH0, 0) */
        "\xA4\x11\x0A\x0A\x07\x10\x06\x5CPCI0";  /* Return (Buffer (7) { fake Scope bytes }) */
    /* Scope (\_SB.PCI0) has a two-byte PkgLength of 0x143. */
    static const u8 long_scope[] = PCI0_DEVICE "\x10\x43\x14" PCI0_PATH SA8_DEVICE;
    static const u8 first_table[] = PCI0_DEVICE CONTROLLER_SCOPE PCI0_SCOPE PCI0_SCOPE;
    static const u8 more_root_scopes[] = PCI0_SCOPE PCI0_SCOPE PCI0_SCOPE PCI0_SCOPE;
    static const u8 more_controller_scopes[] = SA8_SCOPE SA8_SCOPE SA8_SCOPE SA8_SCOPE;
    static const u8 other_root[] = "\x5B\x82\x06\x5CPCI0";
    static u8 padded_aml[0x480];
    static const char controller[] = "\\_SB.PCI0.SA8_";
    const u8 *saved_table[2];
    u32 saved_len[2];
    int saved_naml = acpi_naml;

    memcpy(saved_table, acpi_aml_tab, sizeof(saved_table));
    memcpy(saved_len, acpi_aml_len, sizeof(saved_len));

    /* The bogus Scope length decoded from PCST is 0x430. Pad the AML
       with Noops to keep that length in bounds, as in a larger DSDT. */
    memset(padded_aml, 0xA3, sizeof(padded_aml));
    memcpy(padded_aml, field_table, sizeof(field_table) - 1);
    acpi_aml_tab[0] = padded_aml;
    acpi_aml_len[0] = sizeof(padded_aml);
    acpi_naml = 1;
    expect(controller, 0xA8);                   /* Field PkgLength, class 0C80h */
    config[0].cls = 0x11;
    config[0].device = 0x31AC;
    expect(controller, 0xA8);                   /* The same _ADR, class 1180h */
    config[0].cls = 0x0C;
    config[0].device = 0;

    acpi_aml_tab[0] = methods;
    acpi_aml_len[0] = sizeof(methods) - 1;
    expect(controller, 0xA8);

    /* Keep the fake Method's length in bounds, too. */
    memset(padded_aml, 0xA3, sizeof(padded_aml));
    memcpy(padded_aml, long_scope, sizeof(long_scope) - 1);
    acpi_aml_tab[0] = padded_aml;
    acpi_aml_len[0] = sizeof(padded_aml);
    expect(controller, 0xA8);                   /* 0x14 is part of the Scope header */

    acpi_aml_tab[0] = first_table;
    acpi_aml_len[0] = sizeof(first_table) - 1;
    acpi_aml_tab[1] = more_root_scopes;
    acpi_aml_len[1] = sizeof(more_root_scopes) - 1;
    acpi_naml = 2;
    expect(controller, 0xA8);                   /* Six root bridge Scope extensions */

    acpi_aml_tab[1] = more_controller_scopes;
    acpi_aml_len[1] = sizeof(more_controller_scopes) - 1;
    expect(controller, 0xA8);                   /* Four controller Scope extensions */

    acpi_aml_tab[1] = other_root;
    acpi_aml_len[1] = sizeof(other_root) - 1;
    expect(controller, I2C_OWN_UNKNOWN);       /* A different Device with final NameSeg PCI0 */

    memcpy(acpi_aml_tab, saved_table, sizeof(saved_table));
    memcpy(acpi_aml_len, saved_len, sizeof(saved_len));
    acpi_naml = saved_naml;
}

#define ABS_CONTROLLER_SCOPE "\x10\x1D\\_SB_\x10\x16PCI0" SA8_DEVICE

static void check_review_cases(void)
{
    static const u8 hidden_bbn[] = PCI0_DEVICE "\x08VAL0\x0B\x5B\x81"
        "\x10\x11" PCI0_PATH "\x08_BBN\x01" ABS_CONTROLLER_SCOPE;
    static const u8 hidden_bbn_method[] = PCI0_DEVICE "\x08VAL0\x0B\x5B\x86"
        "\x10\x14" PCI0_PATH "\x14\x08_BBN\x00\xA4\x01" ABS_CONTROLLER_SCOPE;
    static const u8 name_buffer[] = PCI0_DEVICE "\x10\x2D\\_SB_"
        "\x08" "BUF0\x11\x0A\x0A\x07\x10\x06\\PCI0" "\x10\x16PCI0" SA8_DEVICE;
    static const u8 return_wordbuf[] = PCI0_DEVICE ABS_CONTROLLER_SCOPE
        "\x14\x13MTH0\x00\xA4\x11\x0B\x0B\x07\x00\x10\x06\\PCI0";
    static const u8 fake_dev_in_buf[] = PCI0_DEVICE ABS_CONTROLLER_SCOPE
        "\x08" "BUF1\x11\x1C\x0A\x19\x5B\x82\x14\\\x2F\x03_SB_PCI0SA8_\x08_ADR\x0A\x01";
    static const u8 dup_hidden[] = "\x08VAL0\x0B\x5B\x81"
        "\x10\x1C" PCI0_PATH SA8_DEVICE;
    static const u8 base[] = PCI0_DEVICE ABS_CONTROLLER_SCOPE;
    static const u8 big_prefix[] = PCI0_DEVICE "\x10\x4D\x43\\_SB_\x10\x45\x43PCI0"
        "\x08XXXX\x0A\x10\x5B\x82\x45\x41" "ABCD\x08_ADR\x0C\x00\x00\x16\x00";
    static u8 byteconst_bigdev3[sizeof(big_prefix) - 1 + 0x405 + sizeof(SA8_DEVICE) - 1 + 0x500];
    static const struct {
        const char *name;
        const u8 *aml;
        u32 len;
        u32 owner;
    } cases[] = {
        {"hidden_bbn", hidden_bbn, sizeof(hidden_bbn) - 1, I2C_OWN_UNKNOWN},
        {"hidden_bbn_method", hidden_bbn_method, sizeof(hidden_bbn_method) - 1, I2C_OWN_UNKNOWN},
        {"byteconst_bigdev3", byteconst_bigdev3, sizeof(byteconst_bigdev3), 0xA8},
        {"name_buffer", name_buffer, sizeof(name_buffer) - 1, 0xA8},
        {"return_wordbuf", return_wordbuf, sizeof(return_wordbuf) - 1, 0xA8},
        {"fake_dev_in_buf", fake_dev_in_buf, sizeof(fake_dev_in_buf) - 1, 0xA8},
        {"dup_hidden", base, sizeof(base) - 1, I2C_OWN_UNKNOWN},
    };
    const u8 *saved_table[2];
    u32 saved_len[2];
    int i, saved_naml = acpi_naml;

    memcpy(saved_table, acpi_aml_tab, sizeof(saved_table));
    memcpy(saved_len, acpi_aml_len, sizeof(saved_len));
    memset(byteconst_bigdev3, 0xA3, sizeof(byteconst_bigdev3));
    memcpy(byteconst_bigdev3, big_prefix, sizeof(big_prefix) - 1);
    memcpy(byteconst_bigdev3 + sizeof(big_prefix) - 1 + 0x405, SA8_DEVICE, sizeof(SA8_DEVICE) - 1);
    for (i = 0; i < (int)ARRAY_SIZE(cases); i++) {
        u32 owner;
        acpi_aml_tab[0] = cases[i].aml;
        acpi_aml_len[0] = cases[i].len;
        acpi_naml = 1;
        if (cases[i].aml == base) {
            acpi_aml_tab[1] = dup_hidden;
            acpi_aml_len[1] = sizeof(dup_hidden) - 1;
            acpi_naml = 2;
        }
        i2c_bus_mode(I2C_OWN_NONE);
        i2c_resolve("\\_SB.PCI0.SA8_", &owner);
        CHECK(owner == cases[i].owner && !maps && !writes,
              "%s resolved to %lx, expected %lx without hardware changes",
              cases[i].name, (unsigned long)owner, (unsigned long)cases[i].owner);
    }
    memcpy(acpi_aml_tab, saved_table, sizeof(saved_table));
    memcpy(acpi_aml_len, saved_len, sizeof(saved_len));
    acpi_naml = saved_naml;
}

/* Load-time code (If, Else, While) and terms the walker cannot parse are
   searched, not trusted; Device (NullName) is not a namespace object. */
static void check_opaque_cases(void)
{
    static const u8 if_adr[] = "\x5B\x82\x19\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x08\x5F\x48\x49\x44\x0D\x50\x4E\x50\x30\x41\x30\x33\x00\x10\x2D\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x5B\x82\x20\x49\x32\x43\x31\x08\x5F\x48\x49\x44\x0D\x49\x4E\x54\x33\x34\x34\x32\x00\xA0\x0C\x01\x08\x5F\x41\x44\x52\x0C\x01\x00\x15\x00";
    static const u8 if_scope[] = "\x5B\x82\x19\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x08\x5F\x48\x49\x44\x0D\x50\x4E\x50\x30\x41\x30\x33\x00\x10\x1C\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x5B\x82\x0F\x53\x41\x38\x5F\x08\x5F\x41\x44\x52\x0C\x00\x00\x15\x00\xA0\x1D\x01\x10\x1A\x5C\x2F\x03\x5F\x53\x42\x5F\x50\x43\x49\x30\x53\x41\x38\x5F\x08\x5F\x41\x44\x52\x0C\x01\x00\x15\x00";
    static const u8 if_hid[] = "\x5B\x82\x19\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x08\x5F\x48\x49\x44\x0D\x50\x4E\x50\x30\x41\x30\x33\x00\x10\x1C\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x5B\x82\x0F\x53\x41\x38\x5F\x08\x5F\x41\x44\x52\x0C\x00\x00\x15\x00\xA0\x1E\x01\x5B\x82\x1A\x5C\x2F\x03\x5F\x53\x42\x5F\x50\x43\x49\x30\x54\x50\x44\x39\x08\x5F\x48\x49\x44\x0C\x41\xD0\x0C\x50";
    static const u8 if_sleep[] = "\x5B\x82\x19\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x08\x5F\x48\x49\x44\x0D\x50\x4E\x50\x30\x41\x30\x33\x00\x10\x1C\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x5B\x82\x0F\x53\x41\x38\x5F\x08\x5F\x41\x44\x52\x0C\x00\x00\x15\x00\xA0\x10\x01\x08\x5F\x53\x33\x5F\x12\x06\x04\x0A\x03\x0A\x03\x00\x00";
    static const u8 skip_other[] = "\x5B\x82\x19\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x08\x5F\x48\x49\x44\x0D\x50\x4E\x50\x30\x41\x30\x33\x00\x10\x1C\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x5B\x82\x0F\x53\x41\x38\x5F\x08\x5F\x41\x44\x52\x0C\x00\x00\x15\x00\x10\x2D\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x5B\x82\x20\x4F\x54\x48\x52\x08\x5F\x41\x44\x52\x0C\x00\x00\x16\x00\x5B\x80\x49\x43\x42\x31\x00\x72\x42\x41\x52\x30\x0A\x84\x00\x0A\x04";
    static const u8 skip_reference[] = PCI0_DEVICE ABS_CONTROLLER_SCOPE
        "\x10\x29" PCI0_PATH "\x5B\x82\x1C" "OTHR"
        "\x5B\x80" "ICB1\x00\x72" "BAR0\x0A\x84\x00\x0A\x04"
        "\x08" "SA8_\x01";
    static const u8 skip_target[] = PCI0_DEVICE ABS_CONTROLLER_SCOPE
        "\x10\x2C" PCI0_PATH "\x5B\x82\x1F" "OTHR"
        "\x5B\x80" "ICB1\x00\x72" "BAR0\x0A\x84\x00\x0A\x04"
        "\x06" "OTH0SA8_";
    static const u8 null_device[] = "\x10\x0F\x5C\x2E\x5F\x53\x42\x5F\x50\x43\x49\x30\x5B\x82\x02\x00";
    static const struct {
        const char *name, *path;
        const u8 *aml;
        u32 len;
        u32 owner;
    } cases[] = {
        {"If-wrapped _ADR", "\\_SB.PCI0.I2C1", if_adr, sizeof(if_adr) - 1, I2C_OWN_UNKNOWN},
        {"If-wrapped controller Scope", "\\_SB.PCI0.SA8_", if_scope, sizeof(if_scope) - 1, I2C_OWN_UNKNOWN},
        {"module-level If (SSx)", "\\_SB.PCI0.SA8_", if_sleep, sizeof(if_sleep) - 1, 0xA8},
        {"unsupported term in another Device", "\\_SB.PCI0.SA8_", skip_other, sizeof(skip_other) - 1, 0xA8},
        {"unrelated Name in skipped tail", "\\_SB.PCI0.SA8_", skip_reference, sizeof(skip_reference) - 1, 0xA8},
        {"Alias target in skipped tail", "\\_SB.PCI0.SA8_", skip_target, sizeof(skip_target) - 1,
         I2C_OWN_UNKNOWN},
    };
    struct acpi_hidi2c devs[2];
    struct aml_walk walk;
    struct aml_term term;
    const u8 *saved_table[2];
    u32 saved_len[2];
    int i, n, saved_naml = acpi_naml;

    memcpy(saved_table, acpi_aml_tab, sizeof(saved_table));
    memcpy(saved_len, acpi_aml_len, sizeof(saved_len));
    for (i = 0; i < (int)ARRAY_SIZE(cases); i++) {
        u32 owner;
        acpi_aml_tab[0] = cases[i].aml;
        acpi_aml_len[0] = cases[i].len;
        acpi_naml = 1;
        i2c_bus_mode(I2C_OWN_NONE);
        i2c_resolve(cases[i].path, &owner);
        CHECK(owner == cases[i].owner && !maps && !writes, "%s resolved to %lx, expected %lx",
              cases[i].name, (unsigned long)owner, (unsigned long)cases[i].owner);
    }

    acpi_aml_tab[0] = if_hid;
    acpi_aml_len[0] = sizeof(if_hid) - 1;
    acpi_naml = 1;
    n = acpi_hid_i2c_owner(devs, 2);
    CHECK(n == 1 && !strcmp(devs[0].seg, "TPD9") && devs[0].incomplete && !devs[0].nresource,
          "a conditional HID over I2C Device with no resource is named and incomplete");

    acpi_aml_walk_init(&walk, null_device, sizeof(null_device) - 1);
    CHECK(acpi_aml_next(&walk, &term) == 1 && term.op == 0x10 &&
          acpi_aml_next(&walk, &term) == 1 && term.op == AML_SKIPPED && acpi_aml_next(&walk, &term) == 0,
          "Device (NullName) is skipped, not taken as its Scope");

    memcpy(acpi_aml_tab, saved_table, sizeof(saved_table));
    memcpy(acpi_aml_len, saved_len, sizeof(saved_len));
    acpi_naml = saved_naml;
}

#define I2C0_PATH "\\_SB.PCI0.I2C0"
#define I2C1_PATH "\\_SB.PCI0.I2C1"
#define BRIDGE_HID "\x08_HID\x0C\x41\xD0\x0A\x08"
#define I2C0_DEV "\x5B\x82\x0F" "I2C0\x08_ADR\x0C\x00\x00\x15\x00"
#define I2C1_ADR "\x08_ADR\x0C\x01\x00\x15\x00"
#define I2C1_DEV "\x5B\x82\x0F" "I2C1" I2C1_ADR
#define I2C0_SCOPE_NAME "\\\x2F\x03_SB_PCI0I2C0"
#define I2C1_SCOPE_NAME "\\\x2F\x03_SB_PCI0I2C1"
#define TPMD_PRED "\x93TPMD\x01"                 /* LEqual (TPMD, One) */
#define OSYS_PRED "\x93OSYS\x0B\xDC\x07"
#define TOUCH_HID "\x08_HID\x0DPNP0C50\x00"
#define TOUCH_CID "\x08_CID\x0DPNP0C50\x00"
#define ELAN_HID "\x08_HID\x0D" "ELAN0001\x00"
#define SYNA_HID "\x08_HID\x0DSYNA0001\x00"
#define TOUCH_CRS(ctl, addr) "\x08_CRS\x11\x26\x0A\x23" \
    "\x8E\x1E\x00\x02\x00\x01\x00\x00\x00\x01\x06\x00\x80\x1A\x06\x00" \
    addr "\x00" ctl "\x00\x79\x00"
#define ELAN_PAD "\x5B\x82\x4F\x04TPD0" ELAN_HID TOUCH_CID TOUCH_CRS(I2C1_PATH, "\x15")
#define SYNA_PAD "\x5B\x82\x4F\x04TPD1" SYNA_HID TOUCH_CID TOUCH_CRS(I2C1_PATH, "\x2C")
#define TOUCH_PAD "\x5B\x82\x3FTPD0" TOUCH_HID TOUCH_CRS(I2C1_PATH, "\x15")
#define REGION_EXPR "\x5B\x80" "ICB1\x00\x72" "BAR0\x0A\x84\x00\x0A\x04"

static void check_notebook_cases(void)
{
    static const u8 controllers[] = "\x5B\x82\x37" PCI0_PATH BRIDGE_HID I2C0_DEV I2C1_DEV;
    static const u8 pad_on_i2c1[] = "\x10\x42\x05" I2C1_SCOPE_NAME TOUCH_PAD;
    static const u8 r1[] = "\x10\x42\x05" I2C0_SCOPE_NAME
        "\x5B\x82\x3FTPL1" TOUCH_HID TOUCH_CRS(I2C0_PATH, "\x10")
        "\xA0\x4B\x06" TPMD_PRED "\x10\x42\x06" I2C1_SCOPE_NAME ELAN_PAD;
    static const u8 r2[] = "\xA0\x4B\x06" TPMD_PRED "\x10\x42\x06" I2C1_SCOPE_NAME ELAN_PAD
        "\xA1\x45\x06\x10\x42\x06" I2C1_SCOPE_NAME SYNA_PAD;
    static const u8 r3[] = "\xA0\x28\x92\x93SMD1\x0A\x02"
        "\x10\x1E" I2C1_SCOPE_NAME "\x08_HID\x0DINT3443\x00";
    /* DerefOf leaves the If opaque. FMD0's byte value looks like ScopeOp. */
    static const u8 opaque_scope_hid[] = "\x5B\x82\x4A\x05" PCI0_PATH
        BRIDGE_HID I2C0_DEV I2C1_DEV
        "\xA0\x21\x83XXXX\x10\x1A" "I2C1"
        "\x08" "FMD0\x0A\x10\x08_HID\x0DINT3442\x00";
    static const u8 r4[] = "\x10\x43\x06" I2C1_SCOPE_NAME TOUCH_PAD
        "\xA0\x10" OSYS_PRED "\x08_S0W\x0A\x03";
    static const u8 r5[] = "\xA0\x48\x07\x5B\x12" I2C1_SCOPE_NAME "\x00\x00"
        "\x10\x42\x06" I2C1_SCOPE_NAME ELAN_PAD;
    static const u8 r6[] = "\x10\x4F\x06" I2C1_SCOPE_NAME "\x5B\x82\x4C\x05TPD0"
        TOUCH_HID TOUCH_CRS(I2C1_PATH, "\x15")
        "\xA0\x1B\\_OSI\x0DWindows 2012\x00\x08HIDX\x0A\x01";
    static const u8 r7[] = "\x10\x4C\x06" I2C1_SCOPE_NAME "\x5B\x82\x49\x05TPD0"
        ELAN_HID TOUCH_CRS(I2C1_PATH, "\x15") "\xA0\x17" OSYS_PRED TOUCH_CID;
    static const u8 r8[] = "\x5B\x82\x41\x05" PCI0_PATH BRIDGE_HID I2C0_DEV
        "\x5B\x82\x28" "I2C1\x5B\x82\x21" "CHLD" REGION_EXPR
        "\x08^_ADR\x0C\x01\x00\x15\x00";
    static const u8 r9[] = "\x5B\x82\x45\x05" PCI0_PATH BRIDGE_HID I2C0_DEV
        "\x5B\x82\x2C" "I2C1" I2C1_ADR REGION_EXPR "\x08\x2EXXXX_HID\x0A\x01";
    static const u8 conditional[] = "\xA0\x49\x05" TPMD_PRED
        "\x5B\x82\x4F\x04\\\x2F\x04_SB_PCI0I2C1TPD0" TOUCH_HID TOUCH_CRS(I2C1_PATH, "\x15");
    /* Unknown predicate opcode. Only the unread pad contributes a sentinel. */
    static const u8 opaque[] = "\x10\x42\x05" I2C0_SCOPE_NAME
        "\x5B\x82\x3FTPL1" TOUCH_HID TOUCH_CRS(I2C0_PATH, "\x10")
        "\xA0\x46\x06\xFE\x10\x42\x06" I2C1_SCOPE_NAME ELAN_PAD;
    /* The AML Method takes two arguments. The comparison and arithmetic
       include a Local, an Arg, a Null target, and a String. */
    static const u8 method_call[] = "\x14\x08TEST\x02\xA4\x01"
        "\xA0\x47\x06TEST\x90\x92\x93\x60\x01\x94\x72\x68\x01\x00\x01"
        "\x0Dx\x00\x10\x42\x05" I2C1_SCOPE_NAME TOUCH_PAD;
    static const u8 qualified_crs[] = "\x5B\x82\x4E\x05" PCI0_PATH BRIDGE_HID I2C0_DEV
        "\x5B\x82\x35" "I2C1" I2C1_ADR REGION_EXPR
        "\x08\\\x2F\x04_SB_PCI0I2C1_CRS\x00";
    static const u8 parent_alias[] = "\x5B\x82\x48\x05" PCI0_PATH BRIDGE_HID I2C0_DEV
        "\x5B\x82\x2F" "I2C1\x5B\x82\x28" "CHLD"
        "\x5B\x82\x21" "SUB0" REGION_EXPR "\x06SRC0^^_ADR";
    static const struct {
        const char *case_name;
        const u8 *dsdt, *ssdt;
        u32 dsdt_len, ssdt_len;
        const char *first, *second;
        u32 i2c1;
    } cases[] = {
#define NOTEBOOK_CASE(label, d, s, a, b, owner) \
        {label, d, s, sizeof(d) - 1, sizeof(s) - 1, a, b, owner}
        NOTEBOOK_CASE("R1", controllers, r1, "TPL1", "TPD0", 0xA9),
        NOTEBOOK_CASE("R2", controllers, r2, "TPD0", "TPD1", 0xA9),
        NOTEBOOK_CASE("R3", r3, pad_on_i2c1, "TPD0", NULL, I2C_OWN_UNKNOWN),
        NOTEBOOK_CASE("R4", controllers, r4, "TPD0", NULL, 0xA9),
        NOTEBOOK_CASE("R5", controllers, r5, "TPD0", NULL, 0xA9),
        NOTEBOOK_CASE("R6", controllers, r6, "TPD0", NULL, 0xA9),
        NOTEBOOK_CASE("R7", controllers, r7, "TPD0", NULL, 0xA9),
        NOTEBOOK_CASE("R8", r8, pad_on_i2c1, "TPD0", NULL, I2C_OWN_UNKNOWN),
        {"R9", r9, NULL, sizeof(r9) - 1, 0, NULL, NULL, 0xA9},
        NOTEBOOK_CASE("conditional Device", controllers, conditional, "TPD0", NULL, 0xA9),
        NOTEBOOK_CASE("opaque predicate", controllers, opaque, "TPL1", "", 0xA9),
        NOTEBOOK_CASE("AML method predicate", controllers, method_call, "TPD0", NULL, 0xA9),
        {"qualified _CRS", qualified_crs, NULL, sizeof(qualified_crs) - 1, 0,
         NULL, NULL, I2C_OWN_UNKNOWN},
        {"ancestor Alias", parent_alias, NULL, sizeof(parent_alias) - 1, 0,
         NULL, NULL, I2C_OWN_UNKNOWN},
#undef NOTEBOOK_CASE
    };
    const u8 *saved_table[3];
    u32 saved_len[3], adr, base, len;
    char hid[9];
    int i, bus0, result, saved_naml = acpi_naml;

    memcpy(saved_table, acpi_aml_tab, sizeof(saved_table));
    memcpy(saved_len, acpi_aml_len, sizeof(saved_len));
    acpi_aml_tab[0] = opaque_scope_hid;
    acpi_aml_len[0] = sizeof(opaque_scope_hid) - 1;
    acpi_naml = 1;
    result = acpi_i2c_path(I2C1_PATH, hid, &adr, &bus0, &base, &len);
    CHECK(result == -1, "X1 opaque Scope _HID returned %d, expected -1", result);

    for (i = 0; i < (int)ARRAY_SIZE(cases); i++) {
        static struct acpi_hidi2c devs[4];
        const char *names[2];
        u32 owner;
        int j, n, want;
        acpi_aml_tab[0] = cases[i].dsdt;
        acpi_aml_len[0] = cases[i].dsdt_len;
        acpi_aml_tab[1] = cases[i].ssdt;
        acpi_aml_len[1] = cases[i].ssdt_len;
        acpi_naml = cases[i].ssdt ? 2 : 1;
        if (cases[i].dsdt == r3) {
            acpi_aml_tab[2] = controllers;
            acpi_aml_len[2] = sizeof(controllers) - 1;
            acpi_naml = 3;
        }
        names[0] = cases[i].first;
        names[1] = cases[i].second;
        want = names[1] ? 2 : names[0] ? 1 : 0;
        n = acpi_hid_i2c_owner(devs, ARRAY_SIZE(devs));
        CHECK(n == want, "%s inventory count %d, expected %d", cases[i].case_name, n, want);
        for (j = 0; j < n && j < want; j++) {
            const char *path = !strcmp(names[j], "TPL1") ? I2C0_PATH : I2C1_PATH;
            CHECK(!strcmp(devs[j].seg, names[j]), "%s entry %d is '%s', expected '%s'",
                  cases[i].case_name, j, devs[j].seg, names[j]);
            if (*names[j])
                CHECK(!devs[j].incomplete && devs[j].nresource == 1 &&
                      !strcmp(devs[j].resource[0].path, path), "%s %s retains its controller resource",
                      cases[i].case_name, names[j]);
            else
                CHECK(devs[j].incomplete && !devs[j].nresource, "%s trailing incomplete marker",
                      cases[i].case_name);
        }
        i2c_bus_mode(I2C_OWN_NONE);
        i2c_resolve(I2C0_PATH, &owner);
        CHECK(owner == 0xA8, "%s I2C0 owner %lx, expected A8", cases[i].case_name, (unsigned long)owner);
        i2c_resolve(I2C1_PATH, &owner);
        CHECK(owner == cases[i].i2c1, "%s I2C1 owner %lx, expected %lx",
              cases[i].case_name, (unsigned long)owner, (unsigned long)cases[i].i2c1);
        CHECK(!maps && !writes, "%s resolver leaves hardware untouched", cases[i].case_name);
    }
    memcpy(acpi_aml_tab, saved_table, sizeof(saved_table));
    memcpy(acpi_aml_len, saved_len, sizeof(saved_len));
    acpi_naml = saved_naml;
}

static void check_legacy_reopen(struct pcidev pci)
{
    struct i2cbus *first, *firmware;
    int i, before = maps, before_psat = psat_maps;
    u32 start = config[1].bar[0];

    first = i2c_bus_pci(&pci);
    CHECK(first && maps == before + 1, "first legacy PCI open maps the BAR");
    firmware = i2c_bus_get("\\_SB.IAC1");
    CHECK(firmware && maps == before + 2 && psat_maps == before_psat + 1,
          "first legacy ACPI open maps the controller and PSAT");
    for (i = 0; i < 3; i++) {
        i2c_bus_off_one(0xA9, 0);
        i2c_bus_off_one(I2C_OWN_NONE, 0);
        psat_reg = 3;
        /* Reopen in reverse order so each controller must find its cached slot. */
        CHECK(i2c_bus_get("\\_SB.IAC1") == firmware && maps == before + 2 &&
              psat_maps == before_psat + 1 && psat_reg == 0,
              "legacy ACPI reopen reuses the controller and PSAT mappings");
        CHECK(i2c_bus_pci(&pci) == first && maps == before + 2,
              "legacy PCI reopen reuses an unchanged BAR mapping");
    }
    before = maps;
    for (i = 0; i < 4; i++) {
        i2c_bus_off_one(0xA9, 0);
        config[1].bar[0] = pci.bar[0] += 0x4000;   /* moved in the hardware */
        CHECK(i2c_bus_pci(&pci) == first && maps == before + i + 1,
              "a moved legacy BAR maps once in the same slot");
        i2c_bus_off_one(0xA9, 0);
        CHECK(i2c_bus_pci(&pci) == first && maps == before + i + 1,
              "the moved legacy BAR is reused on the next reopen");
    }
    i2c_bus_off_one(0xA9, 0);
    config[1].bar[0] = pci.bar[0] += 0x4000;   /* moved in the hardware */
    CHECK(!i2c_bus_pci(&pci) && maps == before + 4,
          "a fifth legacy BAR remap is refused without mapping");
    i2c_bus_off(0);
    config[1].bar[0] = start;
}

static void runtime_reset(const u8 *table, u32 size)
{
    acpi_aml_tab[0] = table + 36;                /* as aml_load: without the header */
    acpi_aml_len[0] = size - 36;
    acpi_naml = 1;
    memset(&rt, 0, sizeof(rt));
    memset(runtimes, 0, sizeof(runtimes));
    nruntimes = 0;
    ram_end = 0;
    nover = 0;
    memset(owned, 0, sizeof(owned));
    rt.on = 1;
    rt.nvs[0] = 1;
    rt.nvs[1] = 0xF1401000UL;
    rt.nvs[2] = 0xF1402000UL;
    rt.nvs[3] = 1;
    rt.power = 8;
    rt.tolud = 0x80000000UL;
    rt.window[IC_COMP_TYPE / 4] = DW_TYPE;
    rt.window[IC_COMP_VERSION / 4] = comp_version;
    memcpy(rt.live, rt.window, sizeof(rt.live));
    maps = psat_maps = writes = 0;
    i2c_bus_mode(I2C_OWN_NONE);
}

/* no controller; what it may have mapped, and that nothing was written */
static void runtime_refused(const char *path, const char *what, int windows)
{
    u32 before[0x1000 / 4], power = rt.power;
    int nvs;
    memcpy(before, rt.window, sizeof(before));
    CHECK(!i2c_bus_get(path) && maps == windows, "run-time address refused: %s (%d maps)", what, maps);
    nvs = rt.nvs_maps;
    CHECK(!i2c_bus_get(path) && maps == windows && rt.nvs_maps == nvs, "and not asked again: %s", what);
    CHECK(!memcmp(before, rt.window, sizeof(before)) && rt.power == power && !writes, "nothing written: %s", what);
}

/* Intel controllers in ACPI mode whose address _CRS fills in at run time */
static void check_runtime(void)
{
    static const struct { const char *name; const u8 *table; u32 size; const char *path; int gen; } shapes[] = {
        { "Bay Trail", CrsBayTrail, sizeof(CrsBayTrail), "\\_SB.I2C1", 1 },
        { "Haswell", CrsHaswell, sizeof(CrsHaswell), "\\_SB.I2C0", 2 },
        { "Sunrise Point", CrsSunrise, sizeof(CrsSunrise), "\\_SB.I2C1", 0 }
    };
    static const u32 wrong[] = { 0, 0xFFFFFFFFUL, 0xF1401800UL, 0xFFFFF800UL, 0x7FFFF000UL, 0xF1201000UL };
    static const struct { const char *what, *from, *to; int n; u32 nth; int found; } changes[] = {
        { "_CRS returns another buffer", "\xA4^RBUF", "\xA4^QBUF", 6, 1, 0 },
        { "the store names Local0", "\x70\\S1B0RBAS", "\x70\x60RBAS\xA3\xA3\xA3\xA3", 10, 1, 0 },
        { "no _PS0: no power write, the controller is used as it is", "_PS0", "_PS9", 4, 1, 1 },
        { "_PS0 does not write PSAT", "PSAT\x0C\xFC\xFF\xFF\xFFPSAT", "PSBT\x0C\xFC\xFF\xFF\xFFPSBT", 13, 1, 1 },
        { "the region ends before PSAT", "S1B1\x0A\xFF", "S1B1\x0A\x80", 6, 1, 1 },
        { "_PS0 only reads PSAT", "PSAT\x0C\xFC\xFF\xFF\xFFPSAT", "PSAT\x0C\xFC\xFF\xFF\xFF\x60\xA3\xA3\xA3", 13, 1, 1 },
        { "_PS0 sets the state bits", "PSAT\x0C\xFC\xFF\xFF\xFFPSAT", "PSAT\x0C\xFF\xFF\xFF\xFFPSAT", 13, 1, 1 },
        { "a name of the same letters", "SSCN", "S1B0", 4, 1, 0 },
        { "the address field is not in memory", "GNVS\x00\x0C", "GNVS\x01\x0C", 6, 1, 0 },
        { "the address field lies behind its region", "\x00\x00\x00\x0F\x0A\x40", "\x00\x00\x00\x0F\x0A\x06", 6, 1, 0 }
    };
    static u8 copy[sizeof(CrsBayTrail)], haswell[sizeof(CrsHaswell)];
    const u8 *saved_tab[ARRAY_SIZE(acpi_aml_tab)];
    u32 saved_len[ARRAY_SIZE(acpi_aml_len)], owner, key, at;
    int saved_naml = acpi_naml, saved_psat = psat_maps, saved_maps = maps, i;
    struct i2cbus *c;

    memcpy(saved_tab, acpi_aml_tab, sizeof(saved_tab));
    memcpy(saved_len, acpi_aml_len, sizeof(saved_len));
    for (i = 0; i < (int)ARRAY_SIZE(shapes); i++) {
        runtime_reset(shapes[i].table, shapes[i].size);
        i2c_resolve(shapes[i].path, &owner);
        CHECK(owner == I2C_OWN_NONE && !maps && !psat_maps, "%s: the address is found, no register touched", shapes[i].name);
        {   /* and its touch pad by the discovery that the start uses */
            struct acpi_hidi2c pads[4];
            int k, n = acpi_hid_i2c_owner(pads, 4), hits = 0;
            for (k = 0; k < n; k++)
                hits += !pads[k].incomplete && pads[k].nresource == 1 && pads[k].resource[0].addr == 0x2C &&
                        !strcmp(pads[k].resource[0].path, shapes[i].path);
            CHECK(hits == 1, "%s: its touch pad is found once (%d of %d)", shapes[i].name, hits, n);
        }
        rt.power = shapes[i].gen ? 0x800B : 0x0B;
        if (shapes[i].gen) memset(rt.window, 0xFF, sizeof(rt.window));  /* silent until it has power */
        c = i2c_bus_get(shapes[i].path);
        CHECK(c && maps == 1 && c->phys == 0xF1401000UL, "%s: the controller starts", shapes[i].name);
        CHECK(rt.window[(shapes[i].gen ? 0x804 : 0x204) / 4] == (u32)(shapes[i].gen ? 3 : 7),
              "%s: its private reset is released", shapes[i].name);
        CHECK(psat_maps == (shapes[i].gen != 0) && rt.power == (shapes[i].gen ? 8UL : 0x0BUL),
              "%s: power on through its own PSAT, and only if it has one", shapes[i].name);
        CHECK(i2c_bus_lookup(shapes[i].path, 0, &owner, &key) && key == 0xF1401000UL, "%s: the live bus is found", shapes[i].name);
        /* a wake: off, and started again with the same mappings */
        i2c_bus_off_one(I2C_OWN_NONE, 1);
        at = (u32)rt.nvs_maps;
        rt.power = 0x0B;
        CHECK(i2c_bus_get(shapes[i].path) == c && maps == 1 && psat_maps <= 1 && (u32)rt.nvs_maps == at,
              "%s: a wake uses the same mappings", shapes[i].name);
    }
    for (i = 0; i < (int)ARRAY_SIZE(wrong); i++) {
        runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
        rt.nvs[1] = wrong[i];
        runtime_refused("\\_SB.I2C1", "an address that cannot be one", 0);
    }
    runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
    rt.tolud = 0;
    runtime_refused("\\_SB.I2C1", "the end of memory is not known", 0);
    /* without TOLUD: the lowest BAR in use, here F1101000 */
    runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
    rt.tolud = 0;
    rt.decode = 7;
    CHECK(i2c_bus_get("\\_SB.I2C1") && memory_end() == 0xF1101000UL, "above the lowest BAR in use");
    runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
    rt.tolud = 0;
    rt.decode = 7;
    rt.nvs[1] = 0xF1100000UL;
    runtime_refused("\\_SB.I2C1", "below the lowest BAR in use", 0);
    runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
    rt.window[IC_COMP_TYPE / 4] = 0x12345678UL;
    runtime_refused("\\_SB.I2C1", "another device", 1);
    /* all component registers 0: held in reset, or nothing of the kind */
    for (i = 0; i < 4; i++) {
        runtime_reset(i & 1 ? CrsSunrise : CrsBayTrail, i & 1 ? sizeof(CrsSunrise) : sizeof(CrsBayTrail));
        memset(rt.window, 0, sizeof(rt.window));
        rt.held_at = i < 2 ? (i ? 0x204 : 0x804) / 4 : 0;
        c = i2c_bus_get("\\_SB.I2C1");
        CHECK(!c == (i >= 2), "a controller held in reset starts, a page of zeros does not (%d)", i);
        CHECK(i < 2 || (!rt.window[0x240 / 4] && !rt.window[0]), "nothing but the reset is written (%d)", i);
    }
    /* the first window stays and a BAR has come over the second: no write there */
    runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
    c = i2c_bus_get("\\_SB.I2C1");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    at = config[1].bar[0];
    config[1].bar[0] = rt.nvs[2];
    rt.power = 3;
    CHECK(c && i2c_bus_get("\\_SB.I2C1") == c && rt.power == 3, "a BAR over the power register's page");
    config[1].bar[0] = at;
    /* what a table may say and what the lookup makes of it */
    for (i = 0; i < (int)ARRAY_SIZE(changes); i++) {
        memcpy(copy, CrsBayTrail, sizeof(copy));
        for (at = 36, key = 0; at + changes[i].n <= sizeof(copy); at++)
            if (!memcmp(copy + at, changes[i].from, changes[i].n) && ++key == changes[i].nth) break;
        CHECK(at + changes[i].n <= sizeof(copy), "table change %d is made", i);
        memcpy(copy + at, changes[i].to, changes[i].n);
        runtime_reset(copy, sizeof(copy));
        rt.power = 3;
        c = i2c_bus_get("\\_SB.I2C1");
        CHECK(!c == !changes[i].found && rt.power == 3, "%s", changes[i].what);
    }
    runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
    memset(rt.window, 0xFF, sizeof(rt.window));
    runtime_refused("\\_SB.I2C1", "a silent device", 1);
    /* the power register: only as such, and only in a page of its own */
    for (i = 0; i < 4; i++) {
        static const u32 second[] = { 0xF1402000UL, 0xF1401000UL, 0x7FFFF000UL, 0xF1402010UL };
        runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
        rt.nvs[2] = second[i];
        rt.power = i ? 3 : 0xFFFFFFFFUL;
        at = rt.power;
        CHECK(i2c_bus_get("\\_SB.I2C1") && rt.power == at && psat_maps == !i, "power register %d left alone", i);
    }
    /* LPD0 that clears nothing: no power write */
    memcpy(haswell, CrsHaswell, sizeof(haswell));
    for (at = 36; at + 9 < sizeof(haswell) && memcmp(haswell + at, "\x7B\x83\x68\x0C\xFC", 5); at++) {}
    CHECK(at + 9 < sizeof(haswell), "LPD0 is in the table");
    memset(haswell + at, 0xA3, 3);
    runtime_reset(haswell, sizeof(haswell));
    rt.power = 3;
    CHECK(i2c_bus_get("\\_SB.I2C0") && rt.power == 3, "an LPD0 that changes nothing gives no power write");
    /* two sources for one address: no guess. The length's store is pointed at the address. */
    memcpy(haswell, CrsHaswell, sizeof(haswell));
    for (at = 36; at + 8 < sizeof(haswell) && memcmp(haswell + at, "\x70\x0B\x00\x10" "B0LN", 8); at++) {}
    CHECK(at + 8 < sizeof(haswell), "the store of the length is in the table");
    memcpy(haswell + at + 4, "B0AD", 4);
    runtime_reset(haswell, sizeof(haswell));
    runtime_refused("\\_SB.I2C0", "two sources for the address", 0);
    runtime_reset(CrsEndless, sizeof(CrsEndless));
    CHECK(i2c_bus_get("\\_SB.I2C1") != NULL, "no AML is run: a loop before the store does not matter");
    memcpy(copy, CrsBayTrail, sizeof(copy));
    for (at = 36; at + 9 < sizeof(copy) && memcmp(copy + at, "80860F41", 8); at++) {}
    memcpy(copy + at, "AMDI0019", 8);
    runtime_reset(copy, sizeof(copy));
    runtime_refused("\\_SB.I2C1", "an id that is not listed", 0);
    CHECK(!rt.nvs_maps, "and its firmware memory is not read");
    runtime_reset(CrsPorts, sizeof(CrsPorts));
    runtime_refused("\\_SB.I2C1", "an address from a port", 0);

    memset(&rt, 0, sizeof(rt));
    memset(owned, 0, sizeof(owned));
    memset(runtimes, 0, sizeof(runtimes));
    nruntimes = 0;
    memcpy(acpi_aml_tab, saved_tab, sizeof(saved_tab));
    memcpy(acpi_aml_len, saved_len, sizeof(saved_len));
    acpi_naml = saved_naml;
    psat_maps = saved_psat;
    maps = saved_maps;
    i2c_bus_mode(I2C_OWN_NONE);
}

#ifdef I2C_BOOT_WINDOW
/* a VxD loaded at the start of Windows: what pnpboot.c says to each page */
static int boot_answer = 1, boot_asked;
static u32 boot_refused;
static u32 off_uid = 0xFF, seen_uid;
int plat_i2c_off(const char *hid, u32 uid)
{
    seen_uid = uid;
    return uid == off_uid && !strcmp(hid, "80860F41");
}
int plat_i2c_window(u32 base, u32 len, int power)
{
    CHECK(len >= 0x1000 && !(base & 0xFFF), "pages are asked for");
    (void)power;
    boot_asked++;
    return base == boot_refused ? 0 : boot_answer;
}

static u32 route(const char *path)
{
    u32 owner;
    i2c_resolve(path, &owner);
    return owner;
}

static void check_boot_window(void)
{
    const u8 *saved_tab = acpi_aml_tab[0];
    u32 saved_len = acpi_aml_len[0];
    struct pcidev saved = config[2];
    u32 again[2];
    static struct pcidev bars[sizeof(config) / sizeof(config[0])];
    static u32 before[0x1000 / 4];
    struct i2cbus *c;
    int saved_maps = maps, saved_psat = psat_maps, i;

    for (i = 0; i < 12; i++) {
        int starts = i == 1 || i == 4 || i == 7 || i == 9 || i == 10;
        static const char *const what[] = {
            "asked, and not for us", "for us", "a function inside it", "a function inside the page of the power register",
            "a function just above", "a bridge inside it", "another device holds the page of the power register",
            "given by Windows itself, whatever lies there", "a 64-bit BAR inside it",
            "a CardBus bridge elsewhere, whose next register is no BAR", "given by Windows itself, its power page to nobody",
            "a host bridge with a BAR far down its list"
        };
        runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
        rt.power = 3;
        boot_answer = i == 0 ? 0 : i == 7 || i == 10 ? 1 : 2;
        boot_refused = i == 6 || i == 10 ? 0xF1402000UL : 0;
        bridge_type = i == 5 || i == 9 ? 2 : 0;
        config[2] = saved;
        bridge_bar = 0;
        config[2].cls = 2;                      /* no I2C function: those are looked at before */
        if (i == 2 || i == 7) config[2].bar[3] = 0xF1401800UL;
        if (i == 3) config[2].bar[3] = 0xF1402F00UL;
        if (i == 4) config[2].bar[3] = 0xF1403000UL;
        if (i == 8) config[2].bar[2] = 0xF1401004UL;
        if (i == 5) {
            memset(config[2].bar, 0, sizeof(config[2].bar));
            bridge_bar = 0xF1401000UL;
        }
        if (i == 9) bridge_bar = 0xF1410000UL;
        if (i == 11) {
            config[2].cls = 6;
            config[2].bar[5] = 0xF1401000UL;
        }
        if (i == 2) {                           /* it moves there after an earlier controller's scan */
            config[2].bar[3] = 0;
            ninventory = pci_scan(inventory, ARRAY_SIZE(inventory));
            config[2].bar[3] = 0xF1401800UL;
            i2c_busy = 1;
        }
        CHECK(!i2c_bus_get("\\_SB.I2C1") == !starts, "static load: %s", what[i]);
        CHECK(starts || (!maps && !psat_maps && !writes && rt.power == 3), "nothing touched: %s", what[i]);
        i2c_busy = 0;
    }
    /* the window itself: its size, each of its pages, and the second BAR of a bridge */
    config[2] = saved;
    config[2].cls = 2;
    bridge_bar = boot_refused = bridge_type = nover = 0;     /* each case its own PC */
    boot_answer = 2;
    CHECK(window_free("\\_SB.I2C1", 0xF1401000UL, 0x10000, 0) && !window_free("\\_SB.I2C1", 0xF1401000UL, 0x11000, 0), "64 KB at most");
    config[2].bar[3] = 0xF1402000UL;
    CHECK(window_free("\\_SB.I2C1", 0xF1401000UL, 0x1000, 0) && !window_free("\\_SB.I2C1", 0xF1401000UL, 0x2000, 0), "a BAR in the second page");
    config[2].bar[3] = nover = 0;
    bridge_type = 1;
    bridge_bar2 = 0xF1401000UL;
    CHECK(!window_free("\\_SB.I2C1", 0xF1401000UL, 0x1000, 0), "the second BAR of a bridge");
    bridge_bar2 = nover = 0;
    CHECK(window_free("\\_SB.I2C1", 0xF1401000UL, 0x1000, 0) && seen_uid, "and none");
    off_uid = seen_uid;
    CHECK(!window_free("\\_SB.I2C1", 0xF1401000UL, 0x1000, 0), "one that is disabled");
    boot_answer = 1;
    CHECK(window_free("\\_SB.I2C1", 0xF1401000UL, 0x1000, 0), "but started by Windows");
    boot_answer = 2;
    off_uid = 0xFF;

    /* a wake: the controller answers late */
    runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
    boot_answer = 2;
    CHECK(i2c_bus_get("\\_SB.I2C1") && i2c_firmware_intact(), "open, with its settings");
    rt.window[IC_FS_HCNT / 4] ^= 1;
    CHECK(!i2c_firmware_intact(), "a lost setting shows");
    rt.window[IC_FS_HCNT / 4] ^= 1;
    rt.window[IC_COMP_TYPE / 4] = 0xFFFFFFFFUL;
    CHECK(!i2c_firmware_intact(), "so does one that does not answer");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    CHECK(i2c_firmware_intact() && !i2c_bus_get("\\_SB.I2C1"), "it does not open");
    rt.window[IC_COMP_TYPE / 4] = DW_TYPE;
    CHECK(!i2c_bus_get("\\_SB.I2C1"), "and is given up");
    i2c_firmware_fresh();
    CHECK(i2c_bus_get("\\_SB.I2C1") != NULL, "until it is looked for again");
    i2c_firmware_fresh();
    CHECK(nruntimes == 1 && i2c_bus_get("\\_SB.I2C1"), "an open one is kept");
    /* a wake that leaves every BAR of the PC unset and off: the end of memory is known from before */
    runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
    boot_answer = 2;
    bridge_type = 0;
    memcpy(bars, config, sizeof(config));
    rt.tolud = 0;
    rt.decode = 7;
    CHECK(i2c_bus_get("\\_SB.I2C1") && memory_end() == 0xF1101000UL, "open before the standby");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    for (i = 0; i < nconfig; i++) {
        memset(config[i].bar, 0, sizeof(config[i].bar));
        config[i].cls = 2;                      /* no I2C function among them: one without a BAR refuses, see below */
    }
    rt.decode = 0;
    i2c_firmware_fresh();
    CHECK(i2c_bus_get("\\_SB.I2C1") && memory_end() == 0xF1101000UL, "the same address: it opens without any BAR");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    config[2].bar[0] = 0xF2000000UL;
    rt.decode = 4;
    i2c_firmware_fresh();
    CHECK(i2c_bus_get("\\_SB.I2C1") && memory_end() == 0xF1101000UL, "nor does a first BAR above it raise the end");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    config[2].bar[0] = 0xF1401000UL;
    i2c_firmware_fresh();
    rt.power = 3;
    memset(rt.window, 0xFF, sizeof(rt.window));
    CHECK(!i2c_bus_get("\\_SB.I2C1") && rt.power == 3, "a BAR over its address: no power write");
    config[2].bar[0] = 0;
    rt.decode = 0;
    memcpy(rt.window, rt.live, sizeof(rt.window));
    i2c_firmware_fresh();
    CHECK(!i2c_bus_get("\\_SB.I2C1") && rt.power == 3, "nor when that BAR is unset after the next wake");
    config[2].bar[0] = 0xF1601000UL;
    i2c_firmware_fresh();
    CHECK(i2c_bus_get("\\_SB.I2C1") && !(rt.power & 3) && !nover, "only when it is elsewhere");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    /* the same over the page of the power register, and by a 64-bit BAR that goes above 4 GB */
    config[2].bar[0] = 0xF1402004UL;
    rt.power = 3;
    i2c_firmware_fresh();
    CHECK(!i2c_bus_get("\\_SB.I2C1") && rt.power == 3, "a BAR over the power register");
    config[2].bar[0] = 4;
    i2c_firmware_fresh();
    CHECK(!i2c_bus_get("\\_SB.I2C1") && rt.power == 3, "and unset");
    config[2].bar[1] = 1;
    i2c_firmware_fresh();
    CHECK(i2c_bus_get("\\_SB.I2C1") && !(rt.power & 3), "and above 4 GB");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    config[2].bar[0] = config[2].bar[1] = 0;
    /* an I2C function: its second BAR, which can be absent, and here begins before the page */
    config[0].cls = 0x0C;
    config[0].sub = 0x80;
    config[0].bar[0] = 0xF1501000UL;
    config[0].bar[1] = 0xF1400000UL;
    rt.power = 3;
    i2c_firmware_fresh();
    CHECK(!i2c_bus_get("\\_SB.I2C1") && nover == 1, "the second BAR of an I2C function");
    config[0].bar[1] = 0;
    i2c_firmware_fresh();
    CHECK(!i2c_bus_get("\\_SB.I2C1") && rt.power == 3, "unset");
    CHECK(!independent(0xF1401000UL, 0x1000, I2C_OWN_NONE), "and for the ids that have no other check");
    config[0].bar[0] = 0xF1401004UL;
    nover = 0;
    i2c_firmware_fresh();
    CHECK(!i2c_bus_get("\\_SB.I2C1") && nover == 1, "a 64-bit BAR of an I2C function");
    config[0].bar[0] = 0xF1501004UL;
    i2c_firmware_fresh();
    CHECK(i2c_bus_get("\\_SB.I2C1") && !nover, "the same BAR elsewhere");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    note_over(0xF1401000UL, &config[0], 1);
    config[0].bar[0] = 0xF1501000UL;
    config[0].cls = 2;
    config[0].bar[1] = 0xF1502000UL;
    i2c_firmware_fresh();
    CHECK(i2c_bus_get("\\_SB.I2C1") != NULL, "elsewhere");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    config[0].bar[0] = config[0].bar[1] = 0;
    /* a function that is gone, and more of them than are kept */
    note_over(0xF1401000UL, &config[2], 0);
    config[2].bar[0] = 0xF1601000UL;
    config[2].dev ^= 1;
    i2c_firmware_fresh();
    CHECK(!i2c_bus_get("\\_SB.I2C1"), "a function that is not found");
    config[2].dev ^= 1;
    i2c_firmware_fresh();
    CHECK(i2c_bus_get("\\_SB.I2C1") && !nover, "and is");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    for (i = 0; i < MAXBUS; i++) note_over(0xF1700000UL + ((u32)i << 12), &config[2], 0);
    note_over(0xF1700000UL, &config[2], 0);
    i2c_firmware_fresh();
    CHECK(nover == MAXBUS && i2c_bus_get("\\_SB.I2C1"), "as many as are kept");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    note_over(0xF1710000UL, &config[2], 0);
    i2c_firmware_fresh();
    CHECK(!i2c_bus_get("\\_SB.I2C1"), "one more: no page is free");
    nover = 0;
    config[2].bar[0] = 0;
    /* the firmware gives another address: the old one answers nothing and is only read */
    memset(rt.window, 0xFF, sizeof(rt.window));
    rt.power = 0xFFFFFFFFUL;                    /* both state bits set: only its shape forbids the write */
    i2c_firmware_fresh();
    memcpy(before, rt.window, sizeof(before));
    CHECK(!i2c_bus_get("\\_SB.I2C1") && !memcmp(before, rt.window, sizeof(before)) && rt.power == 0xFFFFFFFFUL && !writes, "nothing at the old address: nothing written");
    rt.nvs[1] = 0xF1601000UL;
    rt.power = 3;
    memcpy(rt.window, rt.live, sizeof(rt.window));
    CHECK(!i2c_bus_get("\\_SB.I2C1"), "given up");
    i2c_firmware_fresh();
    c = i2c_bus_get("\\_SB.I2C1");
    CHECK(c && c->phys == 0xF1601000UL, "the next try takes the new address");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    /* and none at all */
    memset(rt.window, 0xFF, sizeof(rt.window));
    CHECK(!i2c_bus_get("\\_SB.I2C1"), "it does not answer");
    rt.nvs[1] = 0;
    i2c_firmware_fresh();
    runtime_refused("\\_SB.I2C1", "no address after the wake", maps);
    memcpy(config, bars, sizeof(config));
    runtime_reset(CrsBayTrail, sizeof(CrsBayTrail));
    boot_answer = 2;
    CHECK(i2c_bus_get("\\_SB.I2C1") != NULL, "as at first");
    /* and the BARs come back late */
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    CHECK(route("\\_SB.I2C1") == I2C_OWN_NONE, "its address is known");
    memcpy(bars, config, sizeof(config));
    for (i = 0; i < nconfig; i++) memset(config[i].bar, 0, sizeof(config[i].bar));
    config[0].cls = 0x0C;
    config[0].sub = 0x80;
    ninventory = -1;
    CHECK(route("\\_SB.I2C1") == I2C_OWN_UNKNOWN, "not with the BARs at 0");
    memcpy(config, bars, sizeof(config));
    i2c_busy = 1;
    CHECK(route("\\_SB.I2C1") == I2C_OWN_UNKNOWN, "nor by the old list of them");
    i2c_firmware_fresh();
    CHECK(route("\\_SB.I2C1") == I2C_OWN_NONE, "but when it is looked for again");
    /* an open one is not lost by that, when another is looked for meanwhile */
    CHECK(i2c_bus_get("\\_SB.I2C1") != NULL, "it opens");
    for (i = 0; i < nconfig; i++) memset(config[i].bar, 0, sizeof(config[i].bar));
    config[0].cls = 0x0C;
    config[0].sub = 0x80;
    i2c_firmware_fresh();
    CHECK(route("\\_SB.I2C1") == I2C_OWN_UNKNOWN, "the BARs are away again");
    memcpy(config, bars, sizeof(config));
    i2c_firmware_fresh();
    CHECK(nruntimes == 1 && route("\\_SB.I2C1") == I2C_OWN_NONE && i2c_bus_get("\\_SB.I2C1") &&
          i2c_bus_lookup("\\_SB.I2C1", 0, &again[0], &again[1]), "and it stays usable");
    i2c_busy = 0;

    config[2] = saved;
    bridge_bar = boot_refused = bridge_type = 0;
    memset(&rt, 0, sizeof(rt));
    memset(owned, 0, sizeof(owned));
    memset(runtimes, 0, sizeof(runtimes));
    nruntimes = 0;
    acpi_aml_tab[0] = saved_tab;
    acpi_aml_len[0] = saved_len;
    i2c_bus_mode(I2C_OWN_NONE);
    boot_answer = boot_asked = 0;
    CHECK(i2c_bus_get("\\_SB.AMDC") && !boot_asked, "a controller of other ids is not asked for");
    i = lpc_id;
    lpc_id = 0x31E8;
    CHECK(!i2c_bus_get("\\_SB_.PCI0.I2C5") && boot_asked, "one of the nine ids with a fixed address is");
    lpc_id = (u16)i;
    boot_asked = 0;
    memset(owned, 0, sizeof(owned));
    boot_answer = 1;
    maps = saved_maps;
    psat_maps = saved_psat;
    i2c_bus_mode(I2C_OWN_NONE);
}
#endif

int main(void)
{
    static u8 aml[2048], extra[512];
    static const u8 truncated[] = {0x10, 0x07, 0x2F, 0x02, 'A', 'B', 'C', 'D'};
    char path[64];
    struct aml_walk walk;
    struct aml_term term;
    struct acpi_hidi2c hiddevs[2];
    struct i2cbus *first;
    u32 psat;
    int i, n, m, before;
    /* the cases run as the DOS core starts, where a BAR may be sized, moved and followed;
       the ones for afterwards say so */
    FILE *f = fopen("owners.aml", "rb");
    if (!f) return 1;
    i2c_may_move = 1;
    acpi_aml_tab[0] = aml;
    acpi_aml_len[0] = (u32)fread(aml, 1, sizeof(aml), f);
    fclose(f);
    f = fopen("duplicate.aml", "rb");
    if (!f) return 1;
    acpi_aml_tab[1] = extra;
    acpi_aml_len[1] = (u32)fread(extra, 1, sizeof(extra), f);
    fclose(f);
    acpi_naml = 1;
    nconfig = 3;
    fill(0, 0, 0x15, 0, 0xF1201000);
    fill(1, 0, 0x15, 1, 0xF1203000);
    fill(2, 4, 0x11, 0, 0xF1101000);
    check_runtime();
#ifdef I2C_BOOT_WINDOW
    check_boot_window();
#endif
    check_namespace_scans();
    check_review_cases();
    check_opaque_cases();
    check_notebook_cases();
    expect("\\_SB.PCI0.CTL0", 0xA8);
    expect("\\_SB_.PCI0.I2C1", 0xA9);
    expect("\\_SB.AMDC", I2C_OWN_NONE);
    expect("\\_SB.AMDD", I2C_OWN_UNKNOWN);
    expect("\\_SB.PCI0.NOTH", I2C_OWN_UNKNOWN);
    expect("\\_SB.PCIX.I2C2", I2C_OWN_UNKNOWN);
    expect("\\_SB.PCIX.CTLX", I2C_OWN_UNKNOWN);
    expect("\\_SB.OTHER.I2C1", I2C_OWN_UNKNOWN);
    expect("\\_SB.PCI0.ALS1", I2C_OWN_UNKNOWN);
    expect("I2C1", I2C_OWN_UNKNOWN);

    /* the usual function map follows the PCH of the LPC bridge */
    CHECK(pch_kind(0x9D48) == 1 && pch_kind(0xA143) == 1 && pch_kind(0xA2C4) == 1, "Sunrise Point and Kaby Lake LPC ids");
    CHECK(pch_kind(0x5AE8) == 2 && pch_kind(0x31E8) == 2, "Apollo Lake and Gemini Lake LPC ids");
    CHECK(pch_kind(0x9D84) == 0 && pch_kind(0x0000) == 0, "a Cannon Lake LPC id keeps the plain map");
    CHECK(usual_devfn(0, 2) == 0xB0 && usual_devfn(3, 2) == 0xB3 && usual_devfn(4, 2) == 0xB8 &&
          usual_devfn(7, 2) == 0xBB, "Apollo Lake and Gemini Lake: I2C0-3 at 16.0-3, I2C4-7 at 17.0-3");
    CHECK(usual_devfn(4, 1) == 0xCA && usual_devfn(4, 0) == 0xC8, "Skylake moves I2C4 to 19.2, Cannon Lake does not");
    nconfig = 4;
    fill(3, 0, 0x16, 1, 0xF1601000);
    config[3].cls = 0x11;
    config[3].device = 0x31AE;
    lpc_id = 0x31E8;
    expect("\\_SB_.PCI0.I2C1", 0xB1);          /* Gemini Lake: I2C1 is function 16.1 of class 1180h */
    lpc_id = 0x5AE8;
    expect("\\_SB_.PCI0.I2C1", 0xB1);
    lpc_id = 0x9D84;
    expect("\\_SB_.PCI0.I2C1", 0xA9);          /* Cannon Lake: the plain map, 15.1 */
    nconfig = 5;
    fill(4, 0, 0x17, 1, 0xF1409000);
    config[4].cls = 0x11;
    config[4].device = 0x31BC;                  /* class 1180h, not a listed I2C id */
    lpc_id = 0x31E8;
    expect("\\_SB_.PCI0.I2C5", I2C_OWN_UNKNOWN);   /* _HID 80865AAC, no _ADR, _CRS = the BAR of that 31BC: not claimed through ACPI */
    config[4].device = 0x31B0;
    expect("\\_SB_.PCI0.I2C5", 0xB9);
    lpc_id = 0;
    nconfig = 3;
    acpi_aml_walk_init(&walk, truncated, sizeof(truncated));
    CHECK(acpi_aml_next(&walk, &term) == -1, "truncated MultiNamePrefix is rejected");
    for (i = 0; i < 6; i++) {
        sprintf(path, "\\_SB.DYN%d", i);
        expect(path, I2C_OWN_UNKNOWN);
    }
    config[0].vendor = 0x1234;
    expect("\\_SB.PCI0.CTL0", I2C_OWN_UNKNOWN);
    config[0].vendor = 0x8086;
    nconfig = 4;
    fill(3, 0, 0x15, 3, 0xF1501000);
    config[3].vendor = 0x1234;
    expect("\\_SB.PCI0.I2C3", I2C_OWN_NONE);
    config[3].bar[0] = 0xF1401000;
    expect("\\_SB.PCI0.I2C3", I2C_OWN_UNKNOWN);
    nconfig = 3;
    acpi_naml = 2;
    expect("\\_SB.PCI0.I2C1", I2C_OWN_UNKNOWN);
    acpi_naml = 1;
    config[2].bar[0] = 0xF1302000;  /* 8 KB bound overlaps the tail of the ACPI window */
    expect("\\_SB.AMDC", I2C_OWN_UNKNOWN);
    config[2].bar[0] = 0;
    expect("\\_SB.AMDC", I2C_OWN_UNKNOWN);
    config[2].bar[0] = 0xF1202000;  /* 8 KB bound overlaps I2C1 on another bus */
    expect("\\_SB.PCI0.I2C1", I2C_OWN_UNKNOWN);
    config[2].bar[0] = 0xF1101000;
    config[1].bar[0] = 0;
    expect("\\_SB.PCI0.I2C1", I2C_OWN_UNKNOWN);
    config[1].bar[0] = 0xF1203000;
    scan_full = 1;
    expect("\\_SB.AMDC", I2C_OWN_UNKNOWN);
    scan_full = 0;
    n = acpi_hid_i2c_owner(hiddevs, 2);
    CHECK(n == 1 && hiddevs[0].nresource == 1, "the DSDT child has one controller resource");
    f = fopen("scope.aml", "rb");
    if (!f) return 1;
    acpi_aml_len[1] = (u32)fread(extra, 1, sizeof(extra), f);
    fclose(f);
    acpi_naml = 2;
    n = acpi_hid_i2c_owner(hiddevs, 2);
    CHECK(n == 1 && hiddevs[0].nresource == 2 &&
          hiddevs[0].resource[0].addr == hiddevs[0].resource[1].addr &&
          strcmp(hiddevs[0].resource[0].path, hiddevs[0].resource[1].path),
          "an SSDT Scope retains an alternate ResourceSource for the same address");
    f = fopen("speed.aml", "rb");
    if (!f) return 1;
    acpi_aml_len[1] = (u32)fread(extra, 1, sizeof(extra), f);
    fclose(f);
    n = acpi_hid_i2c_owner(hiddevs, 2);
    CHECK(n == 1 && hiddevs[0].incomplete && hiddevs[0].nresource == 1,
          "invalid I2C speed marks the resource collection incomplete");
    f = fopen("scope-hid.aml", "rb");
    if (!f) return 1;
    acpi_aml_len[1] = (u32)fread(extra, 1, sizeof(extra), f);
    fclose(f);
    n = acpi_hid_i2c_owner(hiddevs, 2);
    CHECK(n == 2 && !strcmp(hiddevs[1].seg, "EXT0") && !strcmp(hiddevs[1].hid, "ELAN0001") &&
          hiddevs[1].nresource == 1, "an SSDT Scope supplies both HID-over-I2C identity and resource");
    if (n == 2 && hiddevs[1].nresource == 1) expect(hiddevs[1].resource[0].path, I2C_OWN_UNKNOWN);
    CHECK(acpi_hid_i2c(hiddevs, 2) == 1 && !strcmp(hiddevs[0].seg, "MIX0"),
          "legacy discovery keeps the original Device-body matches");
    acpi_naml = 1;

    i2c_bus_mode(I2C_OWN_NONE);
    first = i2c_bus_get("\\_SB.AMDC");
    CHECK(first && i2c_bus_owner(first) == I2C_OWN_NONE && maps == 1 && !writes,
          "ACPI-only open uses the verified owner and does not program PCI");
    CHECK(!i2c_bus_get("\\_SB.PCI0.I2C1") && maps == 1, "AML lookup cannot open a PCI-owned controller");
    i2c_bus_off_one(I2C_OWN_NONE, 0);
    CHECK(i2c_bus_get("\\_SB.AMDC") == first && maps == 1, "ACPI-only slot reuses an unchanged window");
    i2c_bus_off_one(I2C_OWN_NONE, 0);

    CHECK(!acpi_dev_field("\\_SB.IAC0", "PSAT", &psat) && psat == 0xF1201000,
          "the legacy field lookup finds the same-named region in the PCI window");
    CHECK(i2c_bus_get("\\_SB.IAC0") && !psat_maps && psat_reg == 3,
          "Intel ACPI-only open cannot map or write PSAT in the PCI window");
    before = maps;
    for (i = 0; i < 6; i++) {
        intel_registers[0x7FC / 4] = 0x13;
        CHECK(i2c_bus_get("\\_SB.IAC1") && maps == before + 1 && !psat_maps &&
              intel_registers[0x7FC / 4] == 0x10, "Intel ACPI-only reopen clears PSAT through the cached page");
        i2c_bus_off_one(I2C_OWN_NONE, 0);
    }

    i2c_bus_mode(0xA8);
    before = maps;
    bad_component = 1;
    CHECK(!i2c_bus_pci(&config[0]) && maps == before + 1, "failed initialization retains its mapping");
    bad_component = 0;
    registers[0xFC / 4] = 0x44570140;
    config[0].device = 0xA368;                  /* a listed Cannon Lake controller, 216 MHz input clock */
    first = i2c_bus_pci(&config[0]);
    CHECK(first != NULL && maps == before + 1, "retry reuses the mapping");
    CHECK(registers[0x1C / 4] == 191 && registers[0x20 / 4] == 345 && registers[0x7C / 4] == 65,
          "no firmware counts: fast mode SCL counts and SDA hold come from the 216 MHz clock (%lu %lu %lu)",
          (unsigned long)registers[0x1C / 4], (unsigned long)registers[0x20 / 4], (unsigned long)registers[0x7C / 4]);
    if (first) {
        u8 command = 0x42;
        interrupted_bus = first;
        interrupt_transfer = 1;
        registers[IC_RAW_INTR / 4] = INTR_STOP_DET;
        CHECK(i2c_xfer(first, 0x15, &command, 1, NULL, 0) == -1 &&
              !interrupt_transfer && !first->transferring && !retired_accesses,
              "revoked DesignWare transfer aborts without accessing the old BAR");
        i2c_bus_off_one(0xA8, 0);
        bar_retired = 0;
        CHECK(i2c_bus_pci(&config[0]) == first &&
              i2c_xfer(first, 0x15, &command, 1, NULL, 0) == 0,
              "reopening the bus restores transfers");
        {
            unsigned ack = 0;
            registers[IC_RXFLR / 4] = 1;
            registers[IC_RAW_INTR / 4] = INTR_STOP_DET;
            CHECK(!i2c_discovery_probe(first, 0x15), "one-byte STOP-complete read proves ACK");
            registers[IC_RAW_INTR / 4] = INTR_TX_ABRT;
            registers[IC_TX_ABRT_SOURCE / 4] = 1;
            CHECK(i2c_discovery_probe(first, 0x15) == 1, "address NACK is a classified negative");
            registers[IC_TX_ABRT_SOURCE / 4] = (3UL << 23) | 1;
            CHECK(i2c_discovery_probe(first, 0x15) == 1,
                  "address NACK remains classified with a FIFO flush count");
            registers[IC_TX_ABRT_SOURCE / 4] = 0x1000;
            CHECK(i2c_discovery_probe(first, 0x15) < 0, "arbitration loss is inconclusive");
            i2c_store_fallback(first, 1, 1);
            CHECK(i2c_cached_fallback(0xA8, 0xA8, &ack) && ack == 1,
                  "published controller exposes cached ACK bits");
            i2c_bus_off_one(0xA8, 0);
            CHECK(i2c_bus_pci(&config[0]) == first &&
                  !i2c_cached_fallback(0xA8, 0xA8, &ack) && !ack,
                  "reopened controller discards old discovery evidence");
        }
        i2c_bus_off_one(0xA8, 0);
        bar_retired = 1;
        CHECK(i2c_xfer(first, 0x15, &command, 1, NULL, 0) == -1 && !retired_accesses,
              "retired DesignWare slot rejects a transfer without register access");
        bar_retired = 0;
    }
    /* only the standard mode pair from firmware: fast mode still comes from the clock */
    sscn[0] = 500; sscn[1] = 600;
    registers[0x7C / 4] = 0;
    CHECK(i2c_bus_pci(&config[0]) == first && registers[0x14 / 4] == 500 && registers[0x18 / 4] == 600 &&
          registers[0x1C / 4] == 191 && registers[0x20 / 4] == 345,
          "only SSCN from firmware: fast mode counts from the 216 MHz clock (%lu %lu)",
          (unsigned long)registers[0x1C / 4], (unsigned long)registers[0x20 / 4]);
    i2c_bus_off_one(0xA8, 0);
    /* a controller older than 1.11a has no SDA hold register: it is not written */
    comp_version = 0x3131302A; registers[0xF8 / 4] = comp_version;
    registers[0x7C / 4] = 0;
    CHECK(i2c_bus_pci(&config[0]) == first && registers[0x7C / 4] == 0, "SDA hold not written before component version 1.11a");
    i2c_bus_off_one(0xA8, 0);
    comp_version = 0x3131332A; registers[0xF8 / 4] = comp_version;
    sscn[0] = 500; sscn[1] = 0;
    CHECK(i2c_bus_pci(&config[0]) == first && registers[0x14 / 4] == 926 && registers[0x18 / 4] == 1079,
          "incomplete SSCN: both standard mode counts from the 216 MHz clock (%lu %lu)",
          (unsigned long)registers[0x14 / 4], (unsigned long)registers[0x18 / 4]);
    i2c_bus_off_one(0xA8, 0);
    sscn[0] = sscn[1] = 0;
    CHECK(i2c_bus_pci(&config[0]) == first, "reopened with the newer component version");
    i2c_bus_off_one(0xA8, 0);
    CHECK(i2c_bus_pci(&config[0]) == first && maps == before + 1, "same BAR reuses the same slot");
    for (i = 0; i < 4; i++) {
        i2c_bus_off_one(0xA8, 0);
        config[0].bar[0] += 0x4000;
        i2c_bus_mode(0xA8);
        CHECK(i2c_bus_pci(&config[0]) == first && maps == before + i + 2, "moving BAR maps in the same slot");
    }
    i2c_bus_off_one(0xA8, 0);
    config[0].bar[0] += 0x4000;
    m = maps;
    CHECK(!i2c_bus_pci(&config[0]) && maps == m, "fifth remap fails without allocating");
    {
        struct pcidev c = config[0];
        /* class 0C80h as before; class 1180h only for an Intel I2C controller id (Gemini Lake 31AC..31BA) */
        c.cls = 0x0C; c.sub = 0x80; c.vendor = 0x8086; c.device = 0x0F41;
        CHECK(i2c_pci_class(&c), "class 0C80h accepted");
        c.cls = 0x11; c.device = 0x31AC;
        CHECK(i2c_pci_class(&c), "class 1180h, Gemini Lake 31AC accepted");
        c.device = 0x31BA;
        CHECK(i2c_pci_class(&c), "class 1180h, Gemini Lake 31BA accepted");
        c.device = 0xA368;
        CHECK(i2c_pci_class(&c), "class 1180h, Cannon Lake A368 accepted");
        c.device = 0x5AAC;
        CHECK(i2c_pci_class(&c), "class 1180h, Broxton 5AAC accepted");
        c.device = 0x9D31;
        CHECK(!i2c_pci_class(&c), "class 1180h, Sunrise Point thermal 9D31 refused");
        c.device = 0x31BC;
        CHECK(!i2c_pci_class(&c), "class 1180h, 31BC (not an I2C function) refused");
        c.device = 0x1234;
        CHECK(!i2c_pci_class(&c), "class 1180h, an unlisted id refused");
        c.device = 0x31AC; c.sub = 0x00;
        CHECK(!i2c_pci_class(&c), "class 1100h refused");
        c.sub = 0x80; c.vendor = 0x1022;
        CHECK(!i2c_pci_class(&c), "class 1180h of another vendor refused");
    }
    legacy_open = 1;
    i2c_bus_mode(I2C_OWN_ALL);
    first = i2c_bus_pci(&config[0]);
    CHECK(first && i2c_bus_owner(first) == 0xA8 && i2c_bus_live(0xA8, 0xA8) == first,
          "legacy PCI setup and interface lookup use the same owner");
    if (first) {
        struct i2cbus *firmware = i2c_bus_get("\\_SB.AMDC");
        u8 command = 0x42;
        u32 f = irq_save();
        i2c_bus_revoke(0xA8);
        irq_restore(f);
        CHECK(firmware && i2c_bus_owner(firmware) == I2C_OWN_NONE,
              "legacy firmware setup uses the firmware owner");
        i2c_bus_off_one(0xA8, 0);
        CHECK(!i2c_bus_live(0xA8, 0xA8) && firmware &&
              i2c_bus_live(I2C_OWN_NONE, firmware->phys) == firmware,
              "legacy software STOP retires only its own bus slot");
        CHECK(i2c_bus_pci(&config[0]) == first, "legacy START reopens the retired slot");
        registers[IC_RAW_INTR / 4] = INTR_STOP_DET;
        CHECK(i2c_xfer(first, 0x15, &command, 1, NULL, 0) == 0,
              "reopening the legacy bus restores transfers");
    }
    i2c_bus_off(0);
    {
        u32 bar0 = config[0].bar[0], bar1 = config[0].bar[1];
        int w, m;
        nleft = 0;
        i2c_may_move = 1;
        CHECK(i2c_bus_pci(&config[0]), "the DOS start opens 00:15.0");
        i2c_bus_off(0);
        i2c_may_move = 0;                       /* the start is over */
        config[0].bar[0] = bar0 + 0x10000;
        w = writes; m = maps;
        bar_calls = said = enables = 0;
        CHECK(!i2c_bus_pci(&config[0]) && !bar_calls && writes == w && maps == m && said == 1 &&
              !strcmp(said_line,
              "i2c: 00:15.0: registers moved since the start, controller left alone\n"),
              "a BAR that is not where it was: nothing is written, the controller is left alone");
        config[0].bar[0] = bar0;
        said = 0;
        CHECK(i2c_bus_pci(&config[0]) && !said, "the BAR back where it was: the controller opens");
        i2c_bus_off(0);

        {
            struct pcidev stale = config[0];    /* the caller's copy from the start */
            config[0].bar[0] = bar0 + 0x10000;
            w = writes; m = maps;
            said = enables = 0;
            CHECK(!i2c_bus_pci(&stale) && writes == w && maps == m && !enables && said == 1 &&
                  !strcmp(said_line,
                  "i2c: 00:15.0: registers moved since the start, controller left alone\n"),
                  "a move that the caller's copy does not show is seen: nothing is written");
            config[0].bar[0] = bar0;
        }

        nleft = 0;                              /* a controller not started before */
        config[0].bar[0] = bar0 | 4;            /* a 64-bit window above 4 GB */
        config[0].bar[1] = 1;
        cb->opts2 = OPT2_NORELOC;
        i2c_may_move = 1;                       /* the DOS start: only the switch holds it */
        w = writes; m = maps;
        bar_calls = said = 0;
        CHECK(!i2c_bus_pci(&config[0]) && !bar_calls && writes == w && maps == m && said == 1 &&
              !strcmp(said_line,
              "i2c: 00:15.0: registers above 4 GB, controller left alone\n"),
              "/NORELOC: nothing is written, the controller is left alone and named");
        cb->opts2 = 0;
        i2c_may_move = 0;
        said = 0;
        CHECK(!i2c_bus_pci(&config[0]) && !bar_calls && writes == w && maps == m && said == 1,
              "after the start, and in PLAT.386, a window above 4 GB is not moved");
        config[0].bar[0] = bar0;                /* later put below 4 GB by someone else */
        config[0].bar[1] = 0;
        said = enables = 0;
        CHECK(!i2c_bus_pci(&config[0]) && !bar_calls && writes == w && maps == m && !enables &&
              said == 1 && !strcmp(said_line,
              "i2c: 00:15.0: registers moved since the start, controller left alone\n"),
              "a controller left alone at the start is not taken at another address later");
        nleft = 0;
        config[0].bar[0] = bar0 | 4;
        config[0].bar[1] = 1;
        i2c_may_move = 1;
        bar_refuse = 1;
        said = enables = 0;
        CHECK(!i2c_bus_pci(&config[0]) && bar_calls == 1 && !enables && maps == m && said == 1,
              "a window that cannot be moved: I2C startup stops after the helper reports failure");
        bar_refuse = 0;
        bar_moves_to = bar0 & ~15UL;
        said = 0;
        CHECK(i2c_bus_pci(&config[0]) && bar_calls == 2 && !said && !config[0].bar[1],
              "while the DOS core starts, the window is moved below 4 GB and opens");
        i2c_bus_off(0);
        i2c_may_move = 0;
        CHECK(i2c_bus_pci(&config[0]) && !said, "where the start's move put it, it opens again");
        i2c_bus_off(0);
        for (nleft = 0; nleft < MAXBUS; nleft++) left[nleft].bdf = (u16)(0x1000 + nleft);
        config[0].bar[0] = bar0;
        config[0].bar[1] = 0;
        w = writes; m = maps;
        said = enables = bar_calls = 0;
        CHECK(!i2c_bus_pci(&config[0]) && !bar_calls && writes == w && maps == m && !enables &&
              said == 1 && !strcmp(said_line,
              "i2c: 00:15.0: no room to note its registers, controller left alone\n"),
              "a ninth function: what cannot be noted is left alone after the start");
        i2c_may_move = 1;
        said = 0;
        CHECK(i2c_bus_pci(&config[0]) && !said, "during the start it opens");
        i2c_bus_off(0);
        i2c_may_move = 0;
        nleft = 0;
        config[0].bar[1] = bar1;
        CHECK(i2c_bus_pci(&config[0]) && !said, "a window below 4 GB opens as before");
        i2c_bus_off(0);
    }
    i2c_may_move = 1;                           /* a moved BAR is followed during the start */
    check_legacy_reopen(config[1]);
    check_transfer_trace();
    check_deciding_transfer_trace();
    check_scoped_transfer_trace();
    printf("I2C resolver and mappings: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
