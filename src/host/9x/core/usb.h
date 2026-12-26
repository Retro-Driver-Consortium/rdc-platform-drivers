/* usb.h - the host's interface to the HID mouse, gesture engine, ps2tp, kbc and smbtp
   modules. It holds only WINUSB's core/usb.h declarations (lines 293-345), with the
   include guard USB_H and no USB type; the modules include it by this name unchanged.
   The u8 / s32 / u32 types come from core.h, which WINUSB's usb.h included too. */
#ifndef USB_H
#define USB_H

#include "core.h"

struct hiddev;
struct hiddev *hid_mouse_new(const u8 *rd, int n);
void hid_mouse_input(struct hiddev *h, const u8 *r, u32 len);
void hid_mouse_free(struct hiddev *h);
/* ptp.c: precision touchpads */
struct ptp;
int ptp_is_touchpad(const u8 *rd, int n);
struct ptp *ptp_new(const u8 *rd, int n);
void ptp_free(struct ptp *p);
int ptp_feature(struct ptp *p, int which, u8 *buf, int max);
void ptp_input(struct ptp *p, const u8 *r, u32 len);
void ptp_tick(void);
int ptp_physical_buttons(struct ptp *p);
void ptp_relative(struct ptp *p, int b, int dx, int dy, int dz);
struct ptp_contact {
    u8 id;
    s32 x, y;                   /* y grows downwards */
};
struct ptp *ptp_new_abs(s32 xmin, s32 xmax, s32 ymin, s32 ymax, u32 xum, u32 yum,
                        void (*out)(int dx, int dy, int dz, int dw, int buttons));
void ptp_contacts(struct ptp *p, const struct ptp_contact *c, int n, int buttons);
void ptp_set_buttons(struct ptp *p, int separate);
/* ps2tp.c: Synaptics / ELAN touchpads on the PS/2 aux port */
struct ps2io {
    int (*cmd)(u8 c);           /* a byte to the aux device: 0 when acknowledged */
    int (*read)(u32 ms);        /* the next aux byte, -1 after ms */
};
int ps2tp_probe(const struct ps2io *io, void (*out)(int dx, int dy, int dz, int dw, int buttons));
int ps2tp_reprogram(const struct ps2io *io);
int ps2tp_active(void);
int ps2tp_kind(u8 *smbaddr);
const char *ps2tp_name(void);
void ps2tp_off(void);
void ps2tp_byte(u8 b);
void ps2tp_tick(void);
u32 ps2tp_stats(u32 *bad);
/* kbc.c: the 8042 from the aux side (commands polled, aux interrupt off) */
extern void (*kbc_stray)(u8 b);
extern void (*kbc_kbd_sink)(const u8 *b, int n);
extern const struct ps2io kbc_io;
int kbc_wait_in(void);
int kbc_cmd(u8 c);
int kbc_write(u8 c, u8 d);
int kbc_read(int aux, u32 ms);
void kbc_flush(void);
void kbc_kbd_restore(void);
void kbc_kbd_forget(void);
int kbc_begin(u8 *ccb);
void kbc_end(u8 ccb, int aux_int);
int aux_cmd(u8 c);
int aux_read(u32 ms);
/* smbtp.c: touchpads on SMBus (Synaptics RMI4, ELAN) */
int smbtp_start(int kind, u8 addr, void (*out)(int dx, int dy, int dz, int dw, int buttons));
void smbtp_stop(void);
void smbtp_poll(void);
int smbtp_active(void);

#endif
