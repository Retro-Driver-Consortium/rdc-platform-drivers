/* Exercise the production DOS entry points with no external input client. */
#include <stdio.h>
#include "core.h"
#include "evring.h"
#include "i2cif_private.h"
#include "modload.h"

u32 __cdecl ent_init(struct core_params *p);
u32 __cdecl ent_poll(u32 arg);
u32 __cdecl ent_irq(u32 irq);
u32 __cdecl ent_shutdown(u32 how);
u32 __cdecl ent_resume(u32 arg);

static unsigned port8042, module_polls, pointer_polls, owner_pumps, failures;
static u32 cycles;
static struct wincb control;
static struct {
    struct win_event_ring header;
    struct win_event_entry entry[WIN_RING_COUNT];
} events;
static struct win_event_entry untouched[WIN_RING_COUNT];

static void access_port(u16 port)
{
    if (port == 0x60 || port == 0x64) port8042++;
}

u8 inb(u16 port) { access_port(port); return port == 0x61 ? 0x20 : 0; }
u16 inw(u16 port) { access_port(port); return 0; }
u32 inl(u16 port) { access_port(port); return 0; }
void outb(u16 port, u8 value) { access_port(port); (void)value; }
void outw(u16 port, u16 value) { access_port(port); (void)value; }
void outl(u16 port, u32 value) { access_port(port); (void)value; }

u32 rdtsc_lo(void) { return cycles += 10000; }
u64 rdtsc64(void) { return cycles; }
u32 bios_ticks(void) { return 0; }
void reload_cr3(void) {}
void cpu_pause(void) { rdtsc_lo(); }
u32 irq_save(void) { return 0; }
void irq_restore(u32 f) { (void)f; }

/* Keep the DOS core and ring live. No PCI, I2C or external modules present. */
volatile int i2c_busy;
u32 dbg_level;
void mouse_speed(int *dx, int *dy) { (void)dx; (void)dy; }
void kprintf(const char *fmt, ...) { (void)fmt; }
void log_init(void) {}
void log_copy(char *p, u32 n, u32 *out) { (void)p; (void)n; *out = 0; }
void strlcpy(char *d, const char *s, u32 n)
{
    while (n > 1 && *s) { *d++ = *s++; n--; }
    if (n) *d = 0;
}
void pool_init(u32 lin, u32 phys, u32 size) { (void)lin; (void)phys; (void)size; }
u32 pool_free_bytes(void) { return 0; }
void *kmalloc_align(u32 n, u32 align) { (void)n; (void)align; return NULL; }
u32 vphys(const void *p) { (void)p; return 0; }
void pci_relocate_all(int all) { (void)all; }
int pci_scan(struct pcidev *p, int n) { (void)p; (void)n; return 0; }
int i2c_pci_class(const struct pcidev *p) { (void)p; return 0; }
int i2c_start_owner(struct pcidev *p, int n, u32 owner) { (void)p; (void)n; (void)owner; return 1; }
int i2c_stop_owner(u32 owner, int hw) { (void)owner; (void)hw; return 0; }
int i2c_suspend_owner(u32 owner) { (void)owner; return 0; }
void i2c_poll(void) {}
void i2cif_pump(void) { owner_pumps++; }
void i2cif_dos_mode(void) {}
void i2cif_pool_start(void) {}
int i2cif_poll_context(int active) { (void)active; return 0; }
void i2c_suspend(void) {}
void i2c_shutdown(void) {}
void ptp_tick(void) { pointer_polls++; }
void mod_window(u32 base) { (void)base; }
int mod_load(const void *p, u32 n) { (void)p; (void)n; return 0; }
void mod_poll(void) { module_polls++; }
void mod_shutdown(void) {}
void mod_resume(void) {}

static void check(int ok, const char *message)
{
    if (!ok) {
        printf("FAIL: %s\n", message);
        failures++;
    }
}

int main(void)
{
    struct core_params p = {0};
    control.version = 0x0123;
    control.size = WIN_CBSIZE;
    control.caps = 0x8000000eUL;
    p.cb_lin = (u32)&control;
    p.reserved[0] = (u32)&events;
    check(ent_init(&p) == 0, "DOS core initializes");
    check(events.header.signature == WIN_RING_SIGNATURE, "event ring stays available");
    memcpy(untouched, events.entry, sizeof(untouched));

    /* The reserved bytes never become an active keyboard queue. */
    control.kq_tail = 0;
    control.kq_head = 1;
    control.kq[0] = 0xd21e;
    control.flags |= CBF_KICK;
    ent_poll(0);
    ent_irq(12);
    check(module_polls == 1, "DOS poll reaches the module service");
    check(owner_pumps != 0, "DOS poll reaches the I2C owner");
    check(control.pollcnt != 0, "DOS entry points account for polls");
    check(!pointer_polls, "DOS poll does not tick an in-tree pointer client");
    check(!port8042 && control.kq_tail == 0 && control.kq_head == 1 &&
          control.kq[0] == 0xd21e, "DOS poll and IRQ leave reserved KQ and 8042 alone");

    ent_shutdown(0);
    ent_resume(0);
    check(events.header.generation == 1 && (events.header.flags & WIN_RING_RESET),
          "DOS resume still requests ring reset");
    events.header.flags = 0;
    control.flags |= CBF_KICK;
    ent_poll(0);
    check(!port8042, "DOS entry points never access ports 60h or 64h");
    check(!events.header.tail && !memcmp(untouched, events.entry, sizeof(untouched)),
          "DOS entry points produce no ring records without a module");
    return failures != 0;
}
