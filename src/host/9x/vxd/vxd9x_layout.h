/* The 9x compiler assigns private BSS offsets using its declaration table.
   Keep the legacy declaration set in the two affected translation units
   so that rebuilding the provider preserves the shipped image bytes. */
#ifndef VXD9X_LAYOUT_H
#define VXD9X_LAYOUT_H
#include "vxd.h"

extern void __cdecl thk_hwint(void);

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
void ps2_release(void);

u32 __cdecl vmm_global_event(void *func, u32 ref);
void __cdecl vpicd_mask(u32 h);
u32 __cdecl vkd_force_keys(u8 *buf, u32 n);
u32 __cdecl vkd_kbd_owner(void);
void vxd_mouse_update(void);
void vxd_mouse_stop(void);
void vxd_mouse_release(void);
int ps2_start(int irq);
void ps2_stop(void);
int ps2_held(void);
int ps2_is_irq(u32 h);
u32 ps2_hwint(u32 h);
u32 ps2_status(void);
void ps2_reclaim(void);
int plat_smbus_allowed(u32 bdf, u16 port);

#endif
