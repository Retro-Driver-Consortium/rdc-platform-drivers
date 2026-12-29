/* platid.h - the host's identifiers, for C (16- and 32-bit Open Watcom).
   src/host/9x/inc/platid.inc is the same list for NASM; the two must agree.

   Design record 0001, section 11, question 1: the VxD device id is 6D41h, a
   self-chosen, unregistered id (rdc-usb-dos has 6D40h). The INT 2Fh
   multiplex id is not fixed: PLATDRV.SYS takes the first id from C0h to FFh
   that no program answers at its INIT, and every caller finds it by scanning
   C0h to FFh with AL 00h, BX 0 and CX 0 for the answer AL FFh, BX 'PL',
   CX 'AT', ES:DI the control block (WIN_MAGIC at its start).

   WINUSB 1.4's own driver answers multiplex D4h with BX 3357h and has the
   VxD id 3D34h (inc/winapi.h); the host checks them to stand down
   (record 0001, section 6). */
#ifndef PLATID_H
#define PLATID_H

#define PLAT_PM_MOUSE_ASYNC  0x4D50   /* PM function 1 opt-in in BX */
#define PLAT_PM_MOUSE_PENDING 1       /* PM function 1 result in AX */
#define PLAT_MOUSE_PS2_READY 2        /* mouse callback DI, PS/2 status in BX */

/* First reduced and client-free PLAT.VXD versions (MS:LS packed in 64 bits). */
#define PLAT_FIRST_REDUCED_FILE_VERSION     0x0000000200000000
#define PLAT_FIRST_CLIENT_FREE_FILE_VERSION 0x0000000300000000

#define PLAT_VXD_ID        0x6D41      /* PLAT.386, PLAT.VXD */
#define PLAT_WINHID_VXD_ID 0x6D42     /* winhid VxD id (decided) */
#define PLAT_WINHID_DDB_NAME "RDCHID  " /* winhid DDB name */
/* HID_Pointer_Deliver EAX with CF set: RDCHID closing, no buttons held
   (winhid record 0007 section 2) */
#define PLAT_WINHID_POINTER_CLOSED 0x6D428002UL
#define PLAT_GET_VERSION   0x0000     /* PLAT service index */
#define PLAT_GET_BUS_INTERFACE 0x0001 /* PLAT service index */
#define PLAT_API_GET_BUS_TABLE 0x0020 /* PLAT V86 API function */
#define PLAT_API_PS2_RESTORE_RULE 0x0021 /* returns PLAT_PS2_RESTORE_RULE */
#define PLAT_PS2_RESTORE_RULE 0x5250    /* ownership-checked restore is available */
#define PLAT_QUERY_MSG     0x70005243UL /* used by the guest probe only (also in host tests) */
#define PLAT_QUERY_SIG     0x50434452UL /* bytes R D C P */
#define PLAT_MX_FIRST      0xC0        /* multiplex ids scanned, first */
#define PLAT_MX_LAST       0xFF        /* and last */
#define PLAT_MX_BX         0x4C50      /* 'PL' as NASM stores dw 'PL' */
#define PLAT_MX_CX         0x5441      /* 'AT' */
#define PLAT_MX_PEER       0x0B        /* publish or clear the DOS peer slot */

#define WINUSB_MPLEX       0xD4        /* WINUSB.SYS */
#define PLAT_PS2_LEFT      0xFFFB      /* V86 function 4 left PS/2 to its current driver */
#define PLAT_PS2_STAND_IN  0xFFFC      /* V86 function 4 restored stand-in values */

#define WINUSB_MX_BX       0x3357      /* its installation answer in BX */
/* RDCUDOS.SYS and RDCUWAPI.COM of rdc-usb-dos give the same answer, for sound programs
   written for WINUSB, and own none of the parts of record 0001, section 6 */
#define RDCU_WAPI_CX       0x4157      /* RDCUWAPI.COM: CX 'WA', where WINUSB.SYS keeps CX */
#define RDCU_HDR_NAME      0x0B        /* RDCUDOS.SYS: 'RDCUSB' here in the segment that */
#define RDCU_NAME_LO       0x55434452UL /* the block's drvseg holds */
#define RDCU_NAME_HI       0x4253
#define WINUSB_VXD_ID      0x3D34      /* WINUSB.386, WINUSB.VXD */

#endif
