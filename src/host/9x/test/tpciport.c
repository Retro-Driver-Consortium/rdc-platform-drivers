/* tpciport.c - PCI configuration accesses leave the address port as they found it. */
#include <stdio.h>
#include "core.h"
#include "pci.c"

static unsigned failures;
static u32 addr, data[4], flags = 0x202;
static int touched, open_irq;

static void check(int ok, const char *what, u32 was)
{
    if (!ok) { failures++; printf("FAIL: %s, %08lx before\n", what, was); }
}

/* ---- two ports and the interrupt flag ---- */
u32 irq_save(void) { u32 f = flags; flags &= ~0x200UL; return f; }
void irq_restore(u32 f) { flags = f; }
static void port(u16 p)
{
    if (flags & 0x200) open_irq = 1;
    if (p < 0xCF8 || p > 0xCFF) touched = 1;
}
u32 inl(u16 p) { port(p); return p == 0xCF8 ? addr : data[(addr >> 2) & 3]; }
void outl(u16 p, u32 v) { port(p); if (p == 0xCF8) addr = v; else data[(addr >> 2) & 3] = v; }
void outw(u16 p, u16 v)
{
    int s = (p & 2) * 8;
    u32 *d = &data[(addr >> 2) & 3];
    port(p);
    *d = (*d & ~(0xFFFFUL << s)) | (u32)v << s;
}
void outb(u16 p, u8 v)
{
    int s = (p & 3) * 8;
    u32 *d = &data[(addr >> 2) & 3];
    port(p);
    *d = (*d & ~(0xFFUL << s)) | (u32)v << s;
}
u8 inb(u16 p) { port(p); return 0xFF; }
u16 inw(u16 p) { port(p); return 0xFFFF; }

/* ---- what else pci.c needs ---- */
struct wincb *cb;
void kprintf(const char *fmt, ...) { (void)fmt; }
void mdelay(u32 ms) { (void)ms; }
u32 cpu_features(void) { return 0; }
u32 cpu_rdmsr(u32 msr) { (void)msr; return 0; }
void *acpi_table(const char *sig, int idx) { (void)sig; (void)idx; return NULL; }
void *plat_mmio(u32 phys, u32 len) { (void)phys; (void)len; return NULL; }

int main(void)
{
    /* an address of another driver, one with bit 31 clear, none, and all ones */
    static const u32 before[] = { 0x80000920UL, 0x00000904UL, 0, 0xFFFFFFFFUL };
    int i;
    for (i = 0; i < (int)ARRAY_SIZE(before); i++) {
        u32 was = addr = before[i];
        data[0] = 0x12378086UL;
        data[1] = data[2] = data[3] = 0;
        check(pci_rd32(0, 0, 0, 0) == 0x12378086UL && addr == was, "read, 32 bits", was);
        check(pci_rd16(0, 0, 0, 2) == 0x1237 && addr == was, "read, 16 bits", was);
        check(pci_rd8(0, 0, 0, 1) == 0x80 && addr == was, "read, 8 bits", was);
        pci_wr32(0, 1, 1, 0x04, 0x11223344UL);
        check(data[1] == 0x11223344UL && addr == was, "write, 32 bits", was);
        pci_wr16(0, 1, 1, 0x0A, 0x5566);
        check(data[2] == 0x55660000UL && addr == was, "write, 16 bits", was);
        pci_wr8(0, 1, 1, 0x0F, 0x77);
        check(data[3] == 0x77000000UL && addr == was, "write, 8 bits", was);
    }
    check(!open_irq && flags == 0x202, "interrupts off for all of it, and as before after it", 0);
    check(!touched, "no other port", 0);
    if (failures) return 1;
    printf("tpciport: PASS\n");
    return 0;
}
