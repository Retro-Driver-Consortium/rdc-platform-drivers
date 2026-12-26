#ifndef PLATSMB_H
#define PLATSMB_H

#include "platimg.h"

void NtSmbClaimInit(PDRIVER_OBJECT Drv);

#if defined(PLAT_SMB_LEGACY) || defined(PLAT_SMB_WDM)
#include "plat_smb_bus.h"

#define NT_SMB_MAX_HOSTS 4

typedef struct {
    PLAT_SMB_HOST Host;
    PLAT_SMB_WINDOW Registers, Pm, Imc;
    ULONG Bdf;
    USHORT Base;
#ifdef PLAT_SMB_WDM
    UCHAR Revision;
#endif
    BOOLEAN PmMemory;
} NT_SMB_BINDING;

#ifdef PLAT_SMB_WDM
int WdmSmbBind(ULONG Bdf, ULONG Id, NT_SMB_BINDING *Binding);
ULONG WdmSmbIdentity(ULONG Bdf);
void WdmSmbUnwind(ULONG Bdf, UCHAR Reason);
#else
void NtSmbOwnerInit(void);
BOOLEAN NtSmbEnabled(void);
BOOLEAN NtSmbClaimsCurrent(void);
BOOLEAN NtSmbClaimRanges(ULONG Slot, ULONG Base, ULONG Span, ULONG Pm, BOOLEAN PmMemory, BOOLEAN Imc);
int NtSmbBind(ULONG Bdf, ULONG Id, NT_SMB_BINDING *Binding);
void NtSmbUnwind(ULONG Bdf, UCHAR Reason);
void NtSmbShutdown(void);
#endif
#endif

#endif
