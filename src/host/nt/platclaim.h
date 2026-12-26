#ifndef PLATCLAIM_H
#define PLATCLAIM_H

BOOLEAN PlatClaimFunction(PDRIVER_OBJECT Drv, UCHAR Bus, UCHAR Dev, UCHAR Fn,
                          ULONG MemSize);
void PlatClaimSetDriver(PDRIVER_OBJECT Drv);
BOOLEAN PlatClaimGpioWindow(ULONG Base, ULONG Length);

#if defined(PLAT_SMB_LEGACY) && !defined(PLAT_SMB_ONLY)
BOOLEAN PlatClaimReportCurrent(void);
PCM_FULL_RESOURCE_DESCRIPTOR NtSmbAppendClaims(PCM_RESOURCE_LIST Report,
                                               PCM_FULL_RESOURCE_DESCRIPTOR End);
#endif

#ifdef PLAT_I2C_WDM
ULONG PlatClaimGpioCount(void);
void PlatClaimTruncateGpioWindows(ULONG Count);
#endif
#endif
