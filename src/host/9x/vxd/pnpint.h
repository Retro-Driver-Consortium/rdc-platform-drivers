/* pnpint.h - Windows 95/98/ME Plug and Play inside the VxD: the generic part (pnp.c: devnode
   table, Configuration Manager callbacks, child devnodes) and the package part (pnpin.c:
   which devnodes are ours, the PS/2 keyboard and mouse). */
#ifndef PNPINT_H
#define PNPINT_H
#include "vxd.h"
#include "winapi.h"

#define PK_PCI      1           /* PCI function: controller (DevLoader = this VxD) */
#define PK_CHILD    2           /* child devnode served by this VxD (DevLoader = this VxD) */
#define PK_LEGACY   4           /* devnode of another enumerator (BIOS / ACPI) we drive */

#define PK_ACPI_I2C 6           /* firmware-managed controller: no resources owned by this devnode */

#define MAXNODE 64

struct pnode {
    u32 dn;
    u32 parent;                 /* devnode of the parent (children) */
    u32 bdf;                    /* PCI function (PK_PCI); package key otherwise */
    u8 kind, started, registered, gone;
    u16 usbid;                  /* child devnode id of a package child (0 without one) */
    u16 seen;                   /* child still present in the last scan */
    u32 laststatus;
    u32 key;                    /* package key of a child */
    u8 state;                   /* package state of a child */
    u8 mm;                      /* loaded by MMDEVLDR.VXD (DevLoader) */
    u8 retry_pci;               /* failed refresh/start, still enabled (PCI only) */
    u8 apm_parked;              /* PCI owner was retired for a power transition */
    u32 window;                 /* BAR0 when this PCI I2C devnode started */
    char id[96];
};
extern struct pnode pnp_nodes[MAXNODE];
extern int pnp_nnodes;

struct pnode *pnp_node_by_dn(u32 dn);
struct pnode *pnp_node_by_bdf(u32 bdf);                 /* started or not, PK_PCI */
/* Static Windows 98/Me core startup is reserved for the Appy batch. */
int vxd_deferred_boot(void);
int vxd_static_start_pending(void);
int vxd_pnp_start_gate(int *tries); /* -1: teardown, 0: ready, 1: wait */
void pnp_queue_boot_start(void);
void pnp_close_start_admission(void);
/* Restore returns the count with this flag if stand-ins were restored. */
#define PS2_RESTORE_STAND_IN 0x10000
#define PS2_RESTORE_LEFT     0x20000  /* ownership moved and nothing was restored */
int pnp_ps2_restore(void);
int vxd_ps2_reg_path(char *path, u32 max);
struct pnode *pnp_node_alloc(void);
u32 pnp_hexval(const char *s, int n);
const char *pnp_findstr(const char *s, const char *key);
/* a child devnode under 'parent' (created now or kept when it exists): hardware and
   compatible ids comma separated, desc may be NULL */
struct pnode *pnp_child(struct pnode *parent, const char *id, const char *hwids, const char *compat,
                        const char *desc, u8 kind, u32 key);
struct pnode *pnp_child_by_key(u8 kind, u32 key);        /* an existing child, marked seen */
void pnp_set_desc(u32 dn, const char *desc);             /* DeviceDesc of the hardware key */

/* package hooks */
int pkg_devnode_kind(const char *id);   /* PK_* for a devnode this package serves, 0 not ours */
int pkg_enumerates(void);               /* the PCI devnodes are enumerators of children */
int pkg_boot_wanted(void);              /* pnpboot.c: a static load finds a controller for it */
void pkg_boot_started(u32 dn, const char *id);          /* CONFIG_START of an ACPI controller */
#define PLAT_IOCTL_NAMED 0x222040UL     /* DeviceIoControl of a setup program: pkg_boot_named() */
int pkg_boot_named(void);               /* does the firmware name one? */
int vxd_boot_load(void);                /* platvxd.c: loaded at the start of Windows */
void pkg_boot_stopped(u32 dn);
int pkg_boot_holds(u32 dn);             /* Windows started it and has not stopped it */
void pkg_sync(void);                    /* call pnp_child() for every child that exists now */
const char *pkg_desc(u32 bdf);          /* Device Manager name of a controller, NULL: the INF's */

#endif
