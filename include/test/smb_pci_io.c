/* Keep privileged operations out of the flat console fixture. */
#include "../../src/common/winusb9x/core.h"

static u32 address;

u32 irq_save(void) { return 0; }
void irq_restore(u32 flags) { (void)flags; }
void outl(u16 port, u32 value) { if (port == 0xcf8) address = value; }
u32 inl(u16 port)
{
    unsigned off = (unsigned)(address & 0xfc);
    if (port == 0xcf8) return address;
    if (off == 0x0c) return 0;
    return 0xf0000000UL | (address & 0xffffffUL);
}

void outw(u16 port, u16 value) { (void)port; (void)value; }
void outb(u16 port, u8 value) { (void)port; (void)value; }
void *acpi_table(const char *sig, int idx) { (void)sig; (void)idx; return NULL; }
void *plat_mmio(u32 phys, u32 len) { (void)phys; (void)len; return NULL; }
u32 cpu_features(void) { return 0; }
u32 cpu_rdmsr(u32 msr) { (void)msr; return 0; }
void kprintf(const char *format, ...) { (void)format; }
void mdelay(u32 us) { (void)us; }
