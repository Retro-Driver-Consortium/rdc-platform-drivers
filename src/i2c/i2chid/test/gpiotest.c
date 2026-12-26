/* Trace checked GPIO using the shipped 32-bit pad register accessors. */
#include "tp.h"
#include "pciraw.h"
#undef ACPI_H
#undef I2CBUS_H
#include "../../../core/i2cbus.h"
#include "../../../core/i2cif_private.h"

static u32 regs[0x5000 / 4], range_len = sizeof(regs);
static int maps, accesses, writes, revoked, loss, masked, writable = 1;
static u32 offsets[8];
static const char *controller = "INTC105F";
static u32 controller_uid;
static int range_count = 1;

static u32 trace_save(void) { return masked++; }
static void trace_restore(u32 f) { masked = (int)f; }
static u32 read_reg(u8 *p)
{
    CHECK(masked && !revoked, "G GPIO read is authorized under IRQ gate");
    if (accesses < (int)ARRAY_SIZE(offsets)) offsets[accesses] = (u32)(p - (u8 *)regs);
    accesses++;
    if (loss) revoked = 1;
    if ((u32)(p - (u8 *)regs) > range_len - 4) {
        CHECK(0, "G traced read stays inside the advertised range");
        return 0;
    }
    if ((u32)(p - (u8 *)regs) & 3) {
        CHECK(0, "G traced read is dword aligned");
        return 0;
    }
    return *(u32 *)p;
}
static void write_reg(u8 *p, u32 value)
{
    CHECK(masked && !revoked, "G GPIO write is authorized under IRQ gate");
    if (accesses < (int)ARRAY_SIZE(offsets)) offsets[accesses] = (u32)(p - (u8 *)regs);
    accesses++;
    writes++;
    *(u32 *)p = value;
}
static void *plat_mmio(u32 phys, u32 len)
{
    CHECK(!masked && phys == 0xF1000000UL && len == range_len, "G maps only the granted range");
    maps++;
    return regs;
}

plat_u32 PLAT_CALL pci_rd32(int a, int b, int c, int d)
{ (void)a; (void)b; (void)c; (void)d; CHECK(0, "G has no sideband grant"); return 0; }
void PLAT_CALL pci_wr8(int a, int b, int c, int d, plat_u8 e)
{ (void)a; (void)b; (void)c; (void)d; (void)e; CHECK(0, "G has no sideband grant"); }
int acpi_name_int(const char *name, u32 *v) { (void)name; (void)v; return -1; }
int acpi_dev_info(const char *p, char *hid, u32 *uid, u32 *mem, int max)
{ (void)p; (void)hid; (void)uid; (void)mem; (void)max; return -1; }
int acpi_dev_mem(const char *p, u32 *base, u32 *len, int max)
{ (void)p; (void)base; (void)len; (void)max; return -1; }

#undef RD32
#undef WR32
#define RD32(p) read_reg((u8 *)(p))
#define WR32(p, v) write_reg((u8 *)(p), (v))
#define irq_save trace_save
#define irq_restore trace_restore
#include "../../../core/gpio.c"

#ifdef I2C_TARGET_GPIO_G
int acpi_gpio_ranges(const char *path, char *hid, u32 *uid,
                     struct gpio_range *ranges, unsigned max)
{
    CHECK(!masked && max, "G resolves metadata outside the IRQ gate");
    if (strcmp(path, "GPO0")) return 0;
    strcpy(hid, controller);
    *uid = controller_uid;
    ranges[0].base = 0xF1000000UL;
    ranges[0].length = range_len;
    ranges[0].writable = (u8)writable;
    if (max > 1) ranges[1] = ranges[0];
    return range_count;
}

static int live(void *ctx) { (void)ctx; CHECK(masked, "G checks scope under IRQ gate"); return !revoked; }

static void check_registers(void)
{
    struct gpio_grant grant;
    struct gpio_pin_resource pin;
    u8 value = 0;
    int before;
    memset(&grant, 0, sizeof(grant));
    memset(&pin, 0, sizeof(pin));
    strcpy(pin.path, "GPO0");
    pin.pin = 5;
    regs[0] = 0x940000;
    regs[3] = 0x100;
    regs[0x150 / 4] = 2;
    range_len = 8;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_NO_TARGET &&
          !maps && !accesses, "G short range is unavailable before any metadata read");
    range_len = sizeof(regs);
    CHECK(!gpio_grant_prepare(&grant, &pin, 7, live, NULL), "G resolves authorized pin");
    accesses = 0;
    CHECK(!gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_INTERRUPT, &value, live, NULL) &&
          value == 1 && accesses == 1 && offsets[0] == 0x150, "G dword IRQ pad read");
    before = accesses;
    CHECK(gpio_grant_access(&grant, 8, PLAT_I2C_GPIO_INTERRUPT, &value, live, NULL) ==
          PLAT_I2C_NOT_READY && accesses == before, "G foreign generation has no pad access");
    gpio_grant_drop(&grant);
    pin.output = 1;
    writable = 0;
    before = accesses;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_DENIED &&
          accesses == before, "G read-only range refuses reset before register access");
    writable = 1;
    CHECK(!gpio_grant_prepare(&grant, &pin, 7, live, NULL) && maps == 1,
          "G checked mapping reuse across grants");
    accesses = 0;
    CHECK(!gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_RESET_ASSERT, NULL, live, NULL) &&
          accesses == 2 && writes == 1 && offsets[0] == 0x150 && offsets[1] == 0x150 &&
          regs[0x150 / 4] == 3, "G reset uses one dword read and one dword write");
    CHECK(!gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_RESET_RELEASE, NULL, live, NULL) &&
          writes == 2 && regs[0x150 / 4] == 2, "G valid reset release");
    regs[0x150 / 4] = 1UL << 13;
    CHECK(gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_RESET_ASSERT, NULL, live, NULL) ==
          PLAT_I2C_DENIED && writes == 2, "G four-bit native mode denies reset with zero writes");
    regs[0x150 / 4] = PADCFG0_TXDIS;
    before = writes;
    CHECK(gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_RESET_ASSERT, NULL, live, NULL) ==
          PLAT_I2C_DENIED && writes == before, "G disabled TX denies reset with zero writes");
    regs[0x150 / 4] = 2;
    loss = 1;
    CHECK(gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_RESET_RELEASE, NULL, live, NULL) ==
          PLAT_I2C_NOT_READY && writes == before, "G stop during RMW prevents its write");
    before = accesses;
    CHECK(gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_RESET_ASSERT, NULL, live, NULL) ==
          PLAT_I2C_NOT_READY && accesses == before, "G stop before access has zero trace");
    gpio_grant_drop(&grant);
    revoked = 0;
    before = accesses;
    CHECK(gpio_grant_prepare(&grant, &pin, 9, live, NULL) == PLAT_I2C_NOT_READY &&
          accesses == before + 1 && !grant.map, "G stop during PADBAR discovery fences later reads");
}
/* One checked read and write at the translated dword, with a mux read
   before each Bay Trail operation. Use active-low for both pin roles. */
static void check_layout(const char *hid, u32 uid, u32 rev, unsigned pad,
                         u32 rx, u32 tx, u32 input, u32 output)
{
    struct gpio_grant grant;
    struct gpio_pin_resource pin;
    unsigned byt = !strcmp(hid, "INT33FC");
    int before = writes;
    u8 value = 9;
    controller = hid;
    controller_uid = uid;
    memset(regs, 0, sizeof(regs));
    regs[0] = rev;
    regs[3] = 0x100;
    memset(&grant, 0, sizeof(grant));
    memset(&pin, 0, sizeof(pin));
    strcpy(pin.path, "GPO0");
    pin.pin = !strcmp(hid, "INTC105E") ? 4 : 5;
    pin.polarity = 1;
    regs[pad / 4] = input;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_OK,
          "%s input prepare", hid);
    accesses = 0;
    CHECK(gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_INTERRUPT, &value, live, NULL) ==
          PLAT_I2C_OK && value == 1 && accesses == 1 + byt && offsets[byt] == pad &&
          (!byt || offsets[0] == pad - 8), "%s active-low dword input", hid);
    regs[pad / 4] |= rx;
    CHECK(gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_INTERRUPT, &value, live, NULL) ==
          PLAT_I2C_OK && value == 0, "%s inactive input", hid);
    if (byt) {
        accesses = 0;
        value = 0;
        loss = 1;
        CHECK(gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_INTERRUPT, &value, live, NULL) ==
              PLAT_I2C_NOT_READY && accesses == 1 && offsets[0] == pad - 8 &&
              writes == before && !value, "G BYT CONF0 loss stops before the pad read");
        revoked = loss = 0;
    }
    if (rev) {
        int four = rev == 0x940000;
        regs[pad / 4] |= 1UL << 13;
        CHECK(gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_INTERRUPT, &value, live, NULL) ==
              (four ? PLAT_I2C_DENIED : PLAT_I2C_OK), "%s uses the matching mode field", hid);
        regs[pad / 4] &= ~(1UL << 13);
    }
    gpio_grant_drop(&grant);
    pin.output = 1;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_DENIED &&
          writes == before && !grant.map, "%s refuses input-only pad for reset", hid);
    regs[pad / 4] = output | tx;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_OK,
          "%s output prepare", hid);
    accesses = 0;
    CHECK(gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_RESET_ASSERT, NULL, live, NULL) ==
          PLAT_I2C_OK && regs[pad / 4] == output && accesses == 2 + byt &&
          offsets[byt] == pad && offsets[byt + 1] == pad, "%s reset assert trace", hid);
    accesses = 0;
    CHECK(gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_RESET_RELEASE, NULL, live, NULL) ==
          PLAT_I2C_OK && regs[pad / 4] == (output | tx) && accesses == 2 + byt &&
          offsets[byt] == pad && offsets[byt + 1] == pad && writes == before + 2,
          "%s reset release trace", hid);
    gpio_grant_drop(&grant);
}

static void check_prepare_boundaries(void)
{
    struct gpio_grant grant;
    struct gpio_pin_resource pin;
    int before, mapped, written, polarity;
    const unsigned byt_conf = 102 * 16;
    memset(&grant, 0, sizeof(grant));
    memset(&pin, 0, sizeof(pin));
    strcpy(pin.path, "GPO0");
    pin.pin = 5;
    controller = "INTC105F";
    controller_uid = 0;
    regs[0] = 0x940000;
    regs[3] = 0x100;
    for (polarity = 2; polarity <= 3; polarity++) {
        pin.polarity = (u8)polarity;
        before = accesses;
        mapped = maps;
        CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_UNSUPPORTED &&
              !grant.map && accesses == before && maps == mapped,
              "G polarity %d refuses without mapping or access", polarity);
        gpio_grant_drop(&grant);
    }
    pin.polarity = 0;
    before = accesses;
    regs[3] = range_len;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_NO_TARGET &&
          !grant.map && accesses == before + 2, "G out-of-range PADBAR stops after metadata");
    gpio_grant_drop(&grant);
    before = accesses;
    regs[3] = 0x101;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_NO_TARGET &&
          !grant.map && accesses == before + 2, "G misaligned PADBAR stops after metadata");
    gpio_grant_drop(&grant);
    regs[3] = 0x100;

    before = accesses;
    mapped = maps;
    range_len -= 4;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_NO_TARGET &&
          !grant.map && accesses == before && maps == mapped,
          "G overlapping aperture with different bounds is unavailable");
    gpio_grant_drop(&grant);
    range_len += 4;

    /* Supply backing data for the second BAR without advertising it. This
       makes an accidental read past the reported count deterministic. */
    controller = "INT344B";
    pin.pin = 48;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_NO_TARGET &&
          !grant.map && accesses == before, "G absent community BAR has no access");
    gpio_grant_drop(&grant);
    pin.pin = 5;
    controller = "INTC1020";
    controller_uid = 0xFFFFFFFFUL;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_NO_TARGET &&
          !grant.map && accesses == before, "G unknown UID on HID with per-UID entries");
    gpio_grant_drop(&grant);
    controller = "INTC105F";
    controller_uid = 0;
    range_count = 2;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_NO_TARGET &&
          !grant.map && accesses == before, "G INTC105F requires exactly one aperture");
    gpio_grant_drop(&grant);
    range_count = 1;
    controller = "AMD0030";
    pin.pin = 256;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_NO_TARGET &&
          !grant.map && accesses == before, "G AMD pin 256 is unavailable");
    gpio_grant_drop(&grant);
    pin.pin = 5;
    controller = "INT33FC";
    regs[byt_conf / 4] = regs[(byt_conf + 8) / 4] = 0;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_NO_TARGET &&
          !grant.map && accesses == before, "G out-of-range BYT UID is unavailable");
    gpio_grant_drop(&grant);

    controller_uid = 1;
    pin.output = 1;
    written = writes;
    regs[byt_conf / 4] = 1;
    CHECK(gpio_grant_prepare(&grant, &pin, 7, live, NULL) == PLAT_I2C_DENIED &&
          !grant.map && writes == written, "G BYT mux mismatch denies preparation");
    gpio_grant_drop(&grant);
    regs[byt_conf / 4] = 0;
    CHECK(!gpio_grant_prepare(&grant, &pin, 7, live, NULL), "G BYT output grant with matching mux");
    regs[byt_conf / 4] = 1;
    CHECK(gpio_grant_access(&grant, 7, PLAT_I2C_GPIO_RESET_ASSERT, NULL, live, NULL) ==
          PLAT_I2C_DENIED && writes == written, "G BYT mux change denies reset with zero writes");
    gpio_grant_drop(&grant);
}

#endif

int main(void)
{
#ifdef I2C_TARGET_GPIO_G
    check_registers();
    revoked = loss = 0;
    check_layout("INT344B", 0, 0x930000, 0x128, 2, 1, 0x100, 0x200);
    check_layout("INT3452", 1, 0x930000, 0x128, 2, 1, 0x100, 0x200);
    check_layout("INT3453", 1, 0x930000, 0x128, 2, 1, 0x100, 0x200);
    check_layout("INT3450", 0, 0x940000, 0x150, 2, 1, 0x100, 0x200);
    check_layout("INTC105E", 0, 0x940000, 0x140, 2, 1, 0x100, 0x200);
    check_layout("INTC105F", 0, 0x940000, 0x150, 2, 1, 0x100, 0x200);
    check_layout("INT33FC", 1, 0, 102 * 16 + 8, 1, 1, 2, 4);
    check_layout("INT33FF", 1, 0, 0x4428, 1, 2, 0x8200, 0x8100);
    check_layout("AMD0030", 0, 0, 20, 0x10000UL, 0x400000UL, 0, 0x800000UL);
    check_prepare_boundaries();
#else
    CHECK(0, "G checked GPIO register trace has no target grant entry points");
#endif
    if (!fails) puts("G checked GPIO register trace: passed");
    return fails != 0;
}
