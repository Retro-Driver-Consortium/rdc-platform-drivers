/* Shared NT SMBus catalog, power capability and FCH decode rules.
   SMB_PCI_READ names the owner's width-preserving config reader. */
#ifndef SMB_OWNER_NT_H
#define SMB_OWNER_NT_H

static ULONG SMB_PCI_READ(ULONG bdf, ULONG off, int width)
{
    return OsPciRead((UCHAR)(bdf >> 8), (UCHAR)((bdf >> 3) & 31), (UCHAR)(bdf & 7), off, width);
}

static UCHAR SmbProfile(ULONG id)
{
    switch (id) {
#define SMB_INTEL(Device) case (0x##Device##8086UL):
#define SMB_FCH(Vendor, Device)
#include "smbpci.h"
#undef SMB_INTEL
#undef SMB_FCH
        return SMB_OWNER_I801;
#define SMB_INTEL(Device)
#define SMB_FCH(Vendor, Device) case ((0x##Device##UL << 16) | 0x##Vendor):
#include "smbpci.h"
#undef SMB_INTEL
#undef SMB_FCH
        return SMB_OWNER_FCH;
    case 0x71138086UL:
        return SMB_OWNER_PIIX4;
    }
    return 0;
}

/* Discover the standard PMCSR without changing the firmware power state. */
static UCHAR SmbPowerOffset(ULONG bdf)
{
    ULONG cap, header, i;

    if (!(SMB_PCI_READ(bdf, 6, 2) & 0x10)) return 0;
    cap = SMB_PCI_READ(bdf, 0x34, 1) & 0xfc;
    for (i = 0; i < 48 && cap >= 0x40 && cap <= 0xf8; ++i) {
        header = SMB_PCI_READ(bdf, cap, 2);
        if ((header & 0xff) == 1) return (UCHAR)(cap + 4);
        cap = (header >> 8) & 0xfc;
    }
    return 0;
}

static USHORT SmbFchBase(UCHAR offset, UCHAR lo, UCHAR hi)
{
    if (lo == 0xff && hi == 0xff) return 0;
    if (offset == 0) return lo & 0x10 ? (USHORT)(hi << 8) : 0;
    return lo & 1 ? (USHORT)(((hi << 8) | lo) & 0xffe0) : 0;
}

#endif
