/* vxd.h - VMM / VxD services (vxdent.asm) shared by the VxD platform files */
#ifndef VXD_H
#define VXD_H
#include "core.h"

struct crs {                    /* Client_Reg_Struc */
    u32 edi, esi, ebp, esp0, ebx, edx, ecx, eax, err, eip;
    u16 cs, cs_p;
    u32 eflags, esp;
    u16 ss, ss_p, es, es_p, ds, ds_p, fs, fs_p, gs, gs_p;
    u32 alt[9];
};

extern u32 __cdecl vmm_sys_vm(void);
extern u32 __cdecl vmm_cur_vm(void);
extern u32 __cdecl vmm_system_time(void);
extern u32 __cdecl vmm_version(void);
#ifdef WIN9X
extern u32 __cdecl vmm_get_system_init_state(void); /* guarded against IF clear */
#define SYSSTATE_IF_CLEAR       0xFFFFFFFEUL
#define SYSSTATE_KERNEL32INITED     0x50000000UL    /* Windows 98 DDK VMM.H */
#define SYSSTATE_KERNEL32TERMINATED 0xA0000000UL
#endif
extern u32 __cdecl vmm_set_timeout(u32 ms, void *func, u32 ref);
extern void __cdecl vmm_cancel_timeout(u32 h);
extern void __cdecl vmm_begin_crit(void);
extern void __cdecl vmm_end_crit(void);
extern void * __cdecl vmm_heap_alloc(u32 size);
extern void __cdecl vmm_heap_free(void *p);
#ifdef WIN9X
extern void __cdecl thk_cmconfig(void);
extern void __cdecl thk_cmenum(void);
extern void __cdecl thk_appy(void);
#endif

/* Raw IFSMgr_Ring0_FileIO outputs for diagnostics. */
struct ifs_r0_regs { u32 eax, ecx; };
extern u32 __cdecl ifs_r0io(u32 func, u32 rbx, u32 rcx, u32 rdx, const void *rsi,
                           const void *rdi, u32 *err, struct ifs_r0_regs *regs);

/* ---- Configuration Manager (Windows 95/98/ME) ---- */
#define CR_SUCCESS              0
#define CR_DEFAULT              1
#define CR_INVALID_DEVNODE      0x05
#define CR_NO_SUCH_DEVNODE      0x0D
#define CR_FAILURE              0x13
#define CR_BUFFER_SMALL         0x1A
#define CR_NO_SUCH_VALUE        0x25
#define CR_WRONG_TYPE           0x26
#define CONFIG_FILTER           0
#define CONFIG_START            1
#define CONFIG_STOP             2
#define CONFIG_TEST             3
#define CONFIG_REMOVE           4
#define CONFIG_ENUMERATE        5
#define CONFIG_SETUP            6
#define CONFIG_CALLBACK         7
#define CONFIG_APM              8
#define CONFIG_TEST_FAILED      9
#define CONFIG_TEST_SUCCEEDED   0x0A
#define CONFIG_VERIFY_DEVICE    0x0B
#define CONFIG_PREREMOVE        0x0C
#define CONFIG_SHUTDOWN         0x0D
#define CONFIG_PREREMOVE2       0x0E
#define CONFIG_READY            0x0F
#define CONFIG_PRESHUTDOWN      0x12
#define CM_REGISTER_DEVICE_DRIVER_DISABLEABLE 1
#define CM_REGISTER_DEVICE_DRIVER_REMOVABLE   2
#define CM_CREATE_DEVNODE_NORMAL 0
#define CM_REGISTER_ENUMERATOR_HARDWARE 1
#define CR_ALREADY_SUCH_DEVNODE 0x10
#define CM_REMOVE_UI_OK         0
#define CM_REGISTRY_HARDWARE    0
#define CM_REGISTRY_SOFTWARE    1
#define DN_STARTED              0x08
#define DN_HAS_PROBLEM          0x400
#define REG_SZ                  1
#define REG_BINARY              3
#define DLVXD_LOAD_DEVLOADER    1
#define DLVXD_LOAD_DRIVER       2

#define MAX_MEM_REGISTERS 9
#define MAX_IO_PORTS 20
#define MAX_IRQS 7
#define MAX_DMA_CHANNELS 7
#pragma pack(push, 1)
struct cmconfig {               /* CMCONFIG of CM_Get_Alloc_Log_Conf */
    u16 nmem;
    u32 membase[MAX_MEM_REGISTERS];
    u32 memlen[MAX_MEM_REGISTERS];
    u16 memattr[MAX_MEM_REGISTERS];
    u16 nio;
    u16 iobase[MAX_IO_PORTS];
    u16 iolen[MAX_IO_PORTS];
    u16 nirq;
    u8 irq[MAX_IRQS];
    u8 irqattr[MAX_IRQS];
    u16 ndma;
    u8 dma[MAX_DMA_CHANNELS];
    u16 dmaattr[MAX_DMA_CHANNELS];
    u8 rsv[3];
};
#pragma pack(pop)

extern u32 __cdecl cm_get_version(void);
extern u32 __cdecl cm_locate_devnode(u32 *pdn, const char *id, u32 flags);
extern u32 __cdecl cm_get_parent(u32 *pdn, u32 dn, u32 flags);
extern u32 __cdecl cm_get_child(u32 *pdn, u32 dn, u32 flags);
extern u32 __cdecl cm_get_sibling(u32 *pdn, u32 dn, u32 flags);
extern u32 __cdecl cm_get_device_id(u32 dn, char *buf, u32 len, u32 flags);
extern u32 __cdecl cm_create_devnode(u32 *pdn, const char *id, u32 parent, u32 flags);
extern u32 __cdecl cm_remove_subtree(u32 dn, u32 flags);
extern u32 __cdecl cm_register_device_driver(u32 dn, void *handler, u32 ref, u32 flags);
extern void __cdecl mmdevldr_register(u32 dn, void *handler, u32 ref);   /* MMDEVLDR_Register_Device_Driver */
extern u32 __cdecl cm_register_enumerator(u32 dn, void *handler, u32 flags);
extern u32 __cdecl cm_call_at_appy_time(void *handler, u32 ref, u32 flags);
extern u32 __cdecl cm_get_devnode_status(u32 *status, u32 *problem, u32 dn, u32 flags);
extern u32 __cdecl cm_get_alloc_log_conf(struct cmconfig *c, u32 dn, u32 flags);
extern u32 __cdecl cm_read_registry_value(u32 dn, const char *subkey, const char *name, u32 type, void *buf,
                                          u32 *len, u32 flags);
extern u32 __cdecl cm_write_registry_value(u32 dn, const char *subkey, const char *name, u32 type,
                                           const void *buf, u32 len, u32 flags);
#define CM_SETUP_PROP_CHANGE    3
extern u32 __cdecl cm_setup_devnode(u32 dn, u32 flags);
extern u32 __cdecl cm_set_private_problem(u32 dn, u32 ref, u32 flags);

/* ---- platvxd.c ---- */
int vxd_standalone_cb(const char *options);     /* control block without a DOS driver */
#ifdef WIN9X
int vxd_coexist_check(void);            /* -1 if the system VM probe must be deferred */
#endif
/* VMM.H priority event flags. */
#define PEF_WAIT_FOR_STI          0x01
#define PEF_WAIT_NOT_CRIT         0x02
#define PEF_ALWAYS_SCHED          0x08
#define PEF_WAIT_NOT_NESTED_EXEC  0x40
/* The above flags plus WAIT_NOT_TIME_CRIT. */
#define PEF_SYSTEM_WORK 0x6B
void __cdecl vmm_cancel_priority_event(u32 event, u32 vm);
#ifdef WIN9X
void __cdecl shell_cancel_appy_event(u32 event);
u32 __cdecl shell_appy_event(void (__cdecl *func)(u32), u32 ref);
#endif
u32 __cdecl vmm_priority_event(u32 boost, u32 vm, u32 flags, u32 ref, void *func, u32 timeout);
int vxd_core_up(void);
#ifdef WIN9X
int pnp_shutting_down(void);            /* Windows 9x shutdown admission is closed */
#define PNP_START_RETRY 1
/* The synchronous entry returns PNP_START_RETRY if the Windows 98/Me static core is down. */
int vxd_core_start_pnp_appy(void);
int vxd_core_start_pnp(void);
#endif

/* ---- pnp.c ---- */
void pnp_init(void);
u32 pnp_new_devnode(u32 dn, u32 loadtype);
void pnp_tick(void);           /* at appy time */
void pnp_exit(void);
int pnp_batch_vm_pending(void);
void pnp_poll_suspended(void);
int pnp_validate_owners(int force);
int pnp_live_owner(void);
void pnp_retry_cold_batch(void);
void pnp_new_lifecycle_state(void);
void pnp_park_owners(int suspend);
void vxd_retry_poll(void);
extern volatile int i2c_busy;
int i2c_stop_owner(u32 owner, int hw);
#endif
