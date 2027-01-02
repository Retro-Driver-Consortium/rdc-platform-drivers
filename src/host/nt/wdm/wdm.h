/*
 * wdm.h - Windows 2000 / XP (x86 and x64) Plug and Play host.
 * Reduced from WINUSB 1.4 to platform function devices, filters and children.
 */
#ifndef PLAT_WDM_H
#define PLAT_WDM_H

#include "../ntdrv.h"
#include "platimg.h"

#define WDM_CHILD_PDO  0x504C4154
#define WDM_FUNCTION   10
#define WDM_FILTER     14
#define WDM_BUS        15
#define WDM_INPUT_PORT 16
#define WDM_CONTROL    17

typedef struct _WDM_EXT WDM_EXT;
typedef struct _WDM_ROLE {
    const WCHAR *Id;
    ULONG Kind;
    ULONG ExtensionBytes;
    NTSTATUS (*Attach)(WDM_EXT *X);
    NTSTATUS (*Start)(WDM_EXT *X);
    void (*Stop)(WDM_EXT *X);
    void (*Suspend)(WDM_EXT *X);
    void (*Resume)(WDM_EXT *X);
    NTSTATUS (*Ioctl)(WDM_EXT *X, PIRP Irp);
    void (*Gone)(WDM_EXT *X);           /* surprise removal, before anything else, no lock held */
} WDM_ROLE;

struct _WDM_EXT {
    NT_EXT Nt;
    PDEVICE_OBJECT Lower;
    PDEVICE_OBJECT Pdo;
    const WDM_ROLE *Role;
    IO_REMOVE_LOCK RemoveLock;
    LIST_ENTRY Link;
    LIST_ENTRY Children;
    WDM_EXT *Parent;
    const WCHAR *ChildId;
    PCM_RESOURCE_LIST Raw;
    PCM_RESOURCE_LIST Translated;
    NTSTATUS (*QueryInterface)(WDM_EXT *X, PIRP Irp);
    volatile ULONG ChildContext;
    BOOLEAN HidInstance;
    ULONG Capacity;                     /* parent: next child instance number */
    volatile BOOLEAN Started;
    volatile BOOLEAN Active;                     /* admitted before the start barrier closed */
    volatile BOOLEAN Sleeping;
    volatile BOOLEAN Gone;
    BOOLEAN Reported;
    BOOLEAN ShutdownRegistered;
    BOOLEAN RoleStarted;
    BOOLEAN QueryPending;
};

extern const WDM_ROLE WdmRoles[];        /* NULL Id terminates the table */
extern const WCHAR *const WdmEnumerators[];
const WDM_ROLE *WdmFindRole(const WCHAR *Ids, ULONG Bytes);
ULONG WdmCandidateCount(void);          /* ULONG_MAX if inventory is unavailable */
NTSTATUS WdmPdoRole(PDEVICE_OBJECT Pdo, const WDM_ROLE **Role);

PCM_FULL_RESOURCE_DESCRIPTOR WdmNextResources(PCM_FULL_RESOURCE_DESCRIPTOR Full);
void WdmLock(void);
void WdmUnlock(void);
WDM_EXT *WdmNextActive(WDM_EXT *Previous);
NTSTATUS WdmComplete(PIRP Irp, NTSTATUS St, ULONG_PTR Info);
NTSTATUS WdmPass(WDM_EXT *X, PIRP Irp);
NTSTATUS WdmForwardSync(PDEVICE_OBJECT Lower, PIRP Irp);

NTSTATUS WdmCreateChild(WDM_EXT *Parent, const WCHAR *Id, DEVICE_TYPE Type,
                        PDEVICE_OBJECT *Child);
NTSTATUS WdmCreateHidChild(WDM_EXT *Parent, const WCHAR *Id, DEVICE_TYPE Type,
                           PDEVICE_OBJECT *Child, NTSTATUS (*Query)(WDM_EXT *, PIRP),
                           ULONG Context, ULONG Address);
NTSTATUS WdmBusRelations(WDM_EXT *Parent, PIRP Irp);
void WdmBusOff(WDM_EXT *Parent, BOOLEAN Surprise);
NTSTATUS WdmPdoPnp(WDM_EXT *X, PIRP Irp);
NTSTATUS WdmPdoPower(WDM_EXT *X, PIRP Irp);

#ifdef PLAT_SMB_WDM
BOOLEAN WdmSmbPrepare(void);
BOOLEAN WdmSmbAdmit(void);
void WdmSmbWait(PKEVENT Wake, PLARGE_INTEGER Delay);
void WdmSmbOwnerInit(PDRIVER_OBJECT Driver);
void WdmSmbGone(WDM_EXT *X);
BOOLEAN WdmSmbHeld(WDM_EXT *X);
#endif

#endif
