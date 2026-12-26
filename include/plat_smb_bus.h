#ifndef PLAT_SMB_BUS_H
#define PLAT_SMB_BUS_H

#include "plat_types.h"

#define PLAT_SMB_BUS_VERSION 1

#pragma pack(push, 4)
struct pcidev {
    plat_u8 bus, dev, fn, irq;
    plat_u16 vendor, device;
    plat_u8 cls, sub, prog, rev;
    plat_u32 bar[6];
};
#pragma pack(pop)

#define PCI_BDF(p) (((plat_u32)(p)->bus << 8) | ((p)->dev << 3) | (p)->fn)

/* Native NT callers include the public kit types before enabling the declarations. */
#ifdef __cplusplus
extern "C" {
#endif

int PLAT_CALL pci_fill(struct pcidev *, int bus, int dev, int fn);
plat_u32 PLAT_CALL pci_rd32(int bus, int dev, int fn, int off);
plat_u16 PLAT_CALL pci_rd16(int bus, int dev, int fn, int off);
plat_u8 PLAT_CALL pci_rd8(int bus, int dev, int fn, int off);
#ifdef PLAT_SMB_RAW_STAGING
void PLAT_CALL pci_enable(struct pcidev *, int mem, int io, int master);
void PLAT_CALL pci_wr8(int bus, int dev, int fn, int off, plat_u8 value);
#endif
#ifdef PLAT_SMB_NATIVE_NT
ULONG PLAT_NT_CALL OsPciRead(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, int Size);
#ifdef PLAT_SMB_RAW_STAGING
void PLAT_NT_CALL OsPciWrite(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, ULONG Val, int Size);
#endif
#endif

/* Zero is invalid for either handle. */
typedef plat_u32 PLAT_SMB_HOST;
typedef plat_u32 PLAT_SMB_WINDOW;

#define PLAT_SMB_IO 0
#define PLAT_SMB_MMIO 1
#define PLAT_SMB_PM_INDEXED 2
#define PLAT_SMB_PM_MMIO 3
#define PLAT_SMB_IMC 4

#define PLAT_SMB_OK 0
#define PLAT_SMB_NOT_READY (-23)
#define PLAT_SMB_NO_TARGET (-24)
#define PLAT_SMB_DENIED (-25)
#define PLAT_SMB_UNSUPPORTED (-27)
#define PLAT_SMB_BUSY (-30)
#define PLAT_SMB_NACK (-31)
#define PLAT_SMB_ERR (-32)
#define PLAT_SMB_TIMEOUT (-33)
#define PLAT_SMB_PROTO (-34)
#define PLAT_SMB_INVALID (-35)
#define PLAT_SMB_NO_MEMORY (-36)

#define PLAT_SMB_CLAIM_CONFIGMGR 1
#define PLAT_SMB_CLAIM_LEGACY 2
#define PLAT_SMB_CLAIM_WDM_TRANSLATED 3

int PLAT_CALL PlatSmbOpenHost(plat_u32 bdf, plat_u8 ClaimSource, PLAT_SMB_HOST *);
int PLAT_CALL PlatSmbHandBack(PLAT_SMB_HOST);
int PLAT_CALL PlatSmbPacedBlock(PLAT_SMB_WINDOW, plat_u8 Address, plat_u8 Command,
                          const plat_u8 *Write, plat_u8 WriteLength,
                          plat_u8 *Read, plat_u8 ReadCapacity,
                          plat_u8 *WireCount, plat_u8 *Used);
int PLAT_CALL PlatSmbEnumerate(PLAT_SMB_HOST, plat_u16 index, plat_u32 *bdf);
int PLAT_CALL PlatSmbProbeI801(PLAT_SMB_HOST, plat_u32 bdf, plat_u32 *base, plat_u8 *may_change_mode);
int PLAT_CALL PlatSmbPciRead(PLAT_SMB_HOST, plat_u32 bdf, plat_u16 off, plat_u8 width, plat_u32 *value);
int PLAT_CALL PlatSmbPciWrite(PLAT_SMB_HOST, plat_u32 bdf, plat_u16 off, plat_u8 width, plat_u32 value);
int PLAT_CALL PlatSmbClaimWindow(PLAT_SMB_HOST, plat_u32 bdf, plat_u8 kind,
                           plat_u32 base, plat_u16 extent, PLAT_SMB_WINDOW *);
int PLAT_CALL PlatSmbClaimPm(PLAT_SMB_HOST, plat_u32 bdf, plat_u8 kind, PLAT_SMB_WINDOW *);
int PLAT_CALL PlatSmbClaimImc(PLAT_SMB_HOST, plat_u32 bdf, PLAT_SMB_WINDOW *);
int PLAT_CALL PlatSmbRead8(PLAT_SMB_WINDOW, plat_u16 off, plat_u8 *value);
int PLAT_CALL PlatSmbWrite8(PLAT_SMB_WINDOW, plat_u16 off, plat_u8 value);
int PLAT_CALL PlatSmbPmRead8(PLAT_SMB_WINDOW, plat_u8 index, plat_u8 *value);
int PLAT_CALL PlatSmbPmWrite8(PLAT_SMB_WINDOW, plat_u8 index, plat_u8 value);
int PLAT_CALL PlatSmbImcRead8(PLAT_SMB_WINDOW, plat_u8 index, plat_u8 *value);
int PLAT_CALL PlatSmbImcWrite8(PLAT_SMB_WINDOW, plat_u8 index, plat_u8 value);
int PLAT_CALL PlatSmbRestorePciDecode(PLAT_SMB_HOST, plat_u32 bdf);
int PLAT_CALL PlatSmbReleaseWindow(PLAT_SMB_WINDOW);

#ifdef __cplusplus
}
#endif

#endif /* PLAT_SMB_BUS_H */
