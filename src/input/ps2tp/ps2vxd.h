/* The retained PS/2 mouse engine requires these services from an input host.
   Separate input hosts supply the IRQ and INT 15h bridges and mouse sink. */
#ifndef PS2VXD_H
#define PS2VXD_H
#include "vxd.h"

extern void __cdecl thk_hwint(void);
extern void __cdecl thk_int15(void);
extern u32 __cdecl vmm_hook_v86_int(u32 n, void *f);
extern u32 __cdecl vmm_unhook_v86_int(u32 n, void *f);

struct vid {                    /* VPICD_IRQ_Descriptor */
    u16 irq, options;
    u32 hw_int, virt_int, eoi, mask_change, iret, iret_timeout;
};
extern u32 __cdecl vpicd_virtualize(struct vid *v);
extern void __cdecl vpicd_phys_eoi(u32 h);
extern void __cdecl vpicd_force_default(u32 h);
extern void __cdecl vpicd_unmask(u32 h);

void vxd_input_init(void);
void vxd_ps2_mouse(int dx, int dy, int dz, int dw, int buttons);

#endif
