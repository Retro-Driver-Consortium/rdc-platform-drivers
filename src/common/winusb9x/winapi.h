/* winapi.h - structures shared by WINDISK.SYS / WINUSB.SYS, the driver cores (DOS/VxD) and Windows tools.
   Must compile with both 16-bit and 32-bit Open Watcom compilers. */
/* The setup planner can include the capability words without the wire structs. */
#ifndef WINAPI_CAPABILITIES_H
#define WINAPI_CAPABILITIES_H

#define WIN_VERSION      0x0122
#define WIN_386_VERSION  0x0123
#define WIN_DOS_VERSION  0x0123

/* platform capabilities (wincb.caps, VxD PM API function 0 and PLAT_Get_Version) */
#define PLAT_CAP_VALID  0x80000000UL  /* capability word is valid */
#define PLAT_CAP_INPUT  0x00000001UL  /* input code is present */
#define PLAT_CAP_BUS    0x00000002UL  /* bus interface is exported */
#define PLAT_CAP_RING   0x00000004UL  /* event ring is present */
#define PLAT_CAP_EXT    0x00000008UL  /* extension is present */
#define PLAT_CAP_INTREE_I2C 0x00000010UL  /* an in-tree HID over I2C client is present in this build */
#define PLAT_CAP_I2C_SUFFIX 0x00000020UL  /* complete I2C suffix is published */
#define PLAT_CAP_ACPI_IDS 0x00000040UL  /* ACPI identity queries are published */
#include "platpublish.h"
#define PLAT_SUFFIX_CAP (PLAT_I2C_SUFFIX_PUBLISHED * PLAT_CAP_I2C_SUFFIX)
#define PLAT_IDENT_CAP (PLAT_ACPI_IDENT_ENABLED * PLAT_CAP_ACPI_IDS)
/* Default image capabilities. The client-disabled VxD variant clears bit 4. */
#define PLAT_CAPS_VXD_PREFIX 0x80000012UL
#define PLAT_CAPS_VXD (PLAT_CAPS_VXD_PREFIX | PLAT_SUFFIX_CAP | PLAT_IDENT_CAP)
#define PLAT_CAPS_386_PREFIX 0x80000002UL
#define PLAT_CAPS_386 (PLAT_CAPS_386_PREFIX | PLAT_SUFFIX_CAP | PLAT_IDENT_CAP)
#define PLAT_CAPS_DOS_PREFIX 0x8000000EUL
#define PLAT_CAPS_DOS (PLAT_CAPS_DOS_PREFIX | PLAT_SUFFIX_CAP | PLAT_IDENT_CAP)

#endif

#ifndef WINAPI_CAPABILITIES_ONLY
#ifndef WINAPI_H
#define WINAPI_H

#pragma pack(push, 1)

#define WIN_MAGIC        0x42433357UL    /* 'WINCB' */
#define WIN_RING_MIN_VERSION 0x0121
#define WIN_CB_PEER      448             /* 32 bytes at the start of reserved448 */
#define WIN_KQLEN        20
#define WIN_MPLEX_DISK   0xD3            /* INT 2Fh multiplex id of WINDISK.SYS */
#define WIN_MPLEX_USB    0xD4            /* INT 2Fh multiplex id of WINUSB.SYS */
#define WIN_VXD_DISK     0x3D33          /* VxD device id of WINDISK.386 */
#define WIN_VXD_USB      0x3D34          /* VxD device id of WINUSB.386 */
#define WIN_MPLEX_AUDIO  0xD5            /* INT 2Fh multiplex id of WINAUDIO.SYS */
#define WIN_VXD_AUDIO    0x3D35          /* VxD device id of WINAUDIO.386 */
#if !defined(WIN_USB) && !defined(WIN_AUDIO) && !defined(WIN_DISK)
#define WIN_DISK
#endif
#if defined(WIN_USB)
#define WIN_MPLEX        WIN_MPLEX_USB
#define WIN_VXD_ID       WIN_VXD_USB
#elif defined(WIN_AUDIO)
#define WIN_MPLEX        WIN_MPLEX_AUDIO
#define WIN_VXD_ID       WIN_VXD_AUDIO
#else
#define WIN_MPLEX        WIN_MPLEX_DISK
#define WIN_VXD_ID       WIN_VXD_DISK
#endif

/* control block flags */
#define CBF_VXD         0x0001  /* VxD active, route requests to vxd_entry */
#define CBF_DOSCORE     0x0002  /* DOS core image loaded */
#define CBF_REINIT      0x0004  /* hardware must be re-initialized by DOS core */
#define CBF_USB         0x0008  /* DOS core runs USB */
#define CBF_BUSY        0x0010  /* DOS core executing */
#define CBF_VCPI        0x0020  /* DOS core entered through VCPI */
#define CBF_NOCORE      0x0040  /* DOS core failed to start */
#define CBF_KICK        0x0080  /* poll requested */
#define CBF_WHEEL4      0x0100  /* inject IntelliMouse 4-byte packets */
#define CBF_PS2INJ      0x0200  /* 8042 injection available */
#define CBF_AUXWIN      0x0400  /* WINMOUSE.DRV reads the aux port (standard mode) */
#define CBF_AUXBIOS     0x0800  /* BIOS pointing device enabled (DOS mouse driver) */
#define CBF_MBOX        0x1000  /* WINMOUSE.DRV reads the mouse mailbox (standard mode) */
#define CBF_HAVEDISK    0x2000  /* WINDISK found disks: stays resident even without drive letters */
#define CBF_CHARDEV     0x4000  /* WINDISK.SYS resident as a character device (no drive letters) */
#define CBF_FWREQ       0x8000  /* WINAUDIO: the core asks for firmware files (wincb fw table) */
#define CBF_QUIET       0x00010000UL    /* /Q: only error messages on the screen at the start */
#define CBF_WINSTD      0x00020000UL    /* Windows standard mode runs (INT 2Fh 1605h / 1606h, DX bit 0) */

/* WINAUDIO: firmware files of the Intel audio DSP, loaded into XMS by WINAUDIO.SYS from its
   directory before the core starts the sound devices; the table takes the place of the
   (unused) drive units of the control block */
struct winfw {
    char           name[13];    /* 8.3 */
    unsigned char  state;       /* WFW_* */
    unsigned short emb;         /* XMS handle */
    unsigned long  phys;        /* 4K aligned */
    unsigned long  size;
};
#define WFW_REQ         1
#define WFW_OK          2
#define WFW_MISSING     3
#define WIN_MAXFW       16
#define CB_FWTAB        448

/* options parsed from CONFIG.SYS line */
#define OPT_USB         0x0001  /* /USB  : USB in DOS and standard mode */
#define OPT_NOAHCI      0x0002  /* /NOAHCI */
#define OPT_NONVME      0x0004  /* /NONVME */
#define OPT_ALL         0x0008  /* /ALL  : also mount partitions on BIOS disks */
#define OPT_VERBOSE     0x0010  /* /V */
#define OPT_DEBUG       0x0020  /* /D    : debug log to port E9 / COM */
#define OPT_NOVXD       0x0040  /* /NOVXD: do not auto-load WINCORE.386 */
#define OPT_NOHID       0x0080  /* /NOHID */
#define OPT_NOMSC       0x0100  /* /NOMSC */
#define OPT_COM1        0x0200  /* /COM1 : debug log on COM1 instead of port E9 */
#define OPT_NOKBC       0x0400  /* /NOKBC: DOS ring pointer delivery with no 8042 injection */
#define OPT_NVME        0x0800  /* /NVME : take over NVMe controllers the BIOS initialized */
#define OPT_NOIDE       0x1000  /* /NOIDE */
#define OPT_PIO         0x2000  /* /PIO  : no IDE bus-master DMA */
#define OPT_WINONLY     0x4000  /* /WIN  : USB only in Windows 386 enhanced mode */
#define OPT_ISA         0x8000  /* /ISA  : also probe the ISA IDE ports 1E8h and 168h */
#define OPT_SCREEN      0x00010000UL    /* /S      : core log on the text screen too */
#define OPT_POLL        0x00020000UL    /* /POLL   : no controller interrupts, polling only */
#define OPT_NOXHCI      0x00040000UL    /* /NOXHCI : leave xHCI controllers to the BIOS */
#define OPT_NOEHCI      0x00080000UL    /* /NOEHCI */
#define OPT_NOOHCI      0x00100000UL    /* /NOOHCI */
#define OPT_NOUHCI      0x00200000UL    /* /NOUHCI */
#define OPT_NOROUTE     0x00400000UL    /* /NOROUTE: no Intel EHCI -> xHCI port switching */
#define OPT_NOHDA       0x00800000UL    /* /NOHDA  : (WINAUDIO) no HD Audio controllers */
#define OPT_NOAC97      0x01000000UL    /* /NOAC97 : no AC'97 controllers */
#define OPT_INVEAPD     0x02000000UL    /* /EAPD   : AC'97 external amplifier on with EAPD = 1 */
#define OPT_NOGENERIC   0x04000000UL    /* /NOGEN  : do not try unknown 04/01 functions as AC'97 */
#define OPT_HDAIMM      0x08000000UL    /* /IMM    : HD Audio immediate commands instead of CORB/RIRB */
#define OPT_NOSYNTH     0x10000000UL    /* /NOSYNTH: no MIDI synthesizer */
#define OPT_POSBUF      0x20000000UL    /* /POSBUF : HD Audio DMA position buffer instead of LPIB */
#define OPT_HDAGPIO     0x40000000UL    /* /GPIO   : HD Audio codec GPIO 0-3 as outputs, high (amplifiers) */
#define OPT_NOI2C       0x80000000UL    /* /NOI2C  : (WINUSB) no HID over I2C touchpads */
/* second option word (wincb.opts2) */
#define OPT2_NOTB       0x0001  /* /NOTB     : (WINUSB) no Thunderbolt / USB4 host support */
#define OPT2_NOTBPCIE   0x0002  /* /NOTBPCIE : no PCIe tunnels (NVMe, xHCI behind a dock) */
#define OPT2_NOTBUSB    0x0004  /* /NOTBUSB  : no USB3 tunnels on USB4 links */
#define OPT2_PCIHP      0x0008  /* /PCIHP    : PCIe hot plug on every hot plug capable port, Thunderbolt or not */
#define OPT2_DOSDISK    0x0010  /* /DOSDISK  : (WINUSB) drive letters from the DOS driver on MS-DOS 7 too */
#define OPT2_NODISK     0x0020  /* set by the DOS driver: no DOS drive letters (Windows 95/98 own the disks) */
#define OPT2_DSP        0x0080  /* /DSP      : (WINAUDIO) HD Audio codecs through the Intel DSP (SST/SOF) too */
#define OPT2_DMIC       0x0100  /* /DMIC     : digital microphones without an NHLT table (IPC3 firmware) */
#define OPT2_NODSP      0x0200  /* /NODSP    : never start the Intel DSP */
#define OPT2_NORELOC    0x0040  /* /NORELOC  : no relocation pass at the start; a BAR above 4G is moved when its driver starts */
#define OPT2_ALL4G      0x0800  /* /ALL4G    : the relocation pass moves every device and bridge window, not only WINDRV's */
#define OPT2_NOPS2      0x0400  /* /NOPS2    : (WINUSB) leave the PS/2 mouse to Windows / the BIOS in 386 enhanced mode */
#define OPT2_NOTP       0x1000  /* /NOTP     : (WINUSB) PS/2 touchpads stay in their mouse mode, no SMBus touchpads */
#define OPT2_NOSMB      0x2000  /* /NOSMB    : (WINUSB) touchpads on PS/2 only, not on SMBus */
#define OPT2_NOTPVOL    0x4000  /* /NOTPVOL  : (WINAUDIO) leave the ThinkPad volume / mute switch alone */
#define OPT2_USBSB      0x8000  /* /USBSB    : (WINAUDIO) the Sound Blaster emulation plays on WINUSB's USB Audio device */

struct wincb {                   /* 2048 bytes, lives in WINDISK.SYS / WINUSB.SYS memory */
    unsigned long  magic;       /* 0 */
    unsigned short version;     /* 4 */
    unsigned short size;        /* 6 */
    unsigned long  vxd_entry;   /* 8   V86 seg:off of VxD callback */
    unsigned long  flags;       /* 12  CBF_* */
    unsigned long  caps;        /* 16  PLAT_CAP_* */
    unsigned long  opts;        /* 20  OPT_* */
    unsigned long  core_phys;   /* 24 */
    unsigned long  core_size;   /* 28 */
    unsigned short irqmask;     /* 32  IRQs the DOS core wants */
    unsigned short drvseg;      /* 36-2=34 */
    unsigned short mplex;       /* 36 */
    unsigned short dosver;      /* 38 */
    unsigned char  reserved40[67]; /* 40 .. 107 */
    unsigned char  kbcstat;     /* reserved in the 0123h DOS pair */
    unsigned char  reserved108[176]; /* 108 .. 284 */
    unsigned long  cb_lin;      /* 284 linear address seen by DOS core */
    unsigned long  ticks;       /* 288 */
    unsigned long  pollcnt;     /* 292 */
    unsigned long  irqcnt;      /* 296 */
    unsigned short wheel_ctl;   /* reserved in the 0123h DOS pair */
    unsigned short shirq;       /* 302 IRQs shared with devices of other drivers */
    short          mb_dx;       /* reserved in the 0123h DOS pair */
    short          mb_dy;       /* reserved in the 0123h DOS pair */
    signed char    mb_dz;       /* reserved in the 0123h DOS pair */
    unsigned char  mb_btn;      /* reserved in the 0123h DOS pair */
    unsigned char  mb_seq;      /* reserved in the 0123h DOS pair */
    unsigned char  mb_flags;    /* reserved in the 0123h DOS pair */
    unsigned short ideown[8];   /* 312 IDE channels (command port) owned by the DOS core */
    unsigned short hcbdf[8];    /* 328 USB controllers (bus << 8 | dev << 3 | fn) .. */
    unsigned char  hcirq[8];    /* 344 .. and their IRQs (0xFF none), for the real-mode IRQ code */
    unsigned long  tsc_khz;     /* 352 TSC frequency measured by the DOS core */
    char           vxdpath[92]; /* 356 .. 448 */
    unsigned char  reserved448[1536]; /* 448 .. 1983, starts with the DOS peer slot */
    unsigned short nvmeown[8];  /* 1984 NVMe controllers (bus<<8|devfn)+1 owned by the DOS core */
    unsigned char  kq_head;     /* reserved in the 0123h DOS pair */
    unsigned char  kq_tail;     /* reserved in the 0123h DOS pair */
    unsigned short kq[20];      /* reserved in the 0123h DOS pair */
    unsigned short mb_absx;     /* reserved in the 0123h DOS pair */
    unsigned short mb_absy;     /* reserved in the 0123h DOS pair */
    unsigned short opts2;       /* 2046 OPT2_* */
};

/* follows wincb in WINUSB.SYS (DOS mode with /USB): the bytes of a PS/2 touchpad that the
   core drives in its own protocol, caught on IRQ 12, and the packets the core makes for the
   pointing device BIOS callback of the DOS mouse driver */
#define WIN_CBSIZE      2048
/* WINUSB: the firmware table (struct winfw[WIN_MAXFW], the vendor USB audio devices) after
   the BPBs; WINAUDIO keeps it at CB_FWTAB, where WINUSB has its units */
#define CB_FWTAB_USB    3840
#define WIN_AUXQ        64
#define WIN_AUXPK       16
/* Fields reserved in the DOS platform driver. Keep the historical layout. */
struct wincbx {
    unsigned char  mode;        /* 0 bit 0: aux bytes go to q */
    unsigned char  bios;        /* 1 inside a pointing device BIOS call: aux bytes to the BIOS */
    unsigned char  qhead;       /* 2 written on IRQ 12 */
    unsigned char  qtail;       /* 3 read by the core */
    unsigned char  bioscnt;     /* 4 pointing device BIOS calls so far */
    unsigned char  phead;       /* 5 packets: written by the core */
    unsigned char  ptail;       /* 6 delivered by WINUSB.SYS */
    unsigned char  psize;       /* 7 packet size the DOS driver asked for (C205h BH) */
    unsigned long  cbfn;        /* 8 its callback (C207h ES:BX) */
    unsigned char  q[WIN_AUXQ]; /* 12 */
    unsigned char  pk[WIN_AUXPK][4];    /* 76 status, X, Y, Z */
};

/* WINUSB, WINDISK: DOS data the core needs, at this offset from the control block (WINAUDIO
   has struct winsb there) */
#define WIN_DOSOFF      2192
struct windos {
    unsigned char  reserved[5];
    unsigned char  mspeed;      /* 5  WINUSB /SPEED:n: pointer speed of the mice and touchpads, n / 2 percent (0: 100) */
};

/* Sound Blaster emulation (WINAUDIO; SB16, SB Pro, SB 2.0 or 1.x): settings and the state the
   real-mode code of WINAUDIO.SYS works with, at this offset from the control block */
#define WIN_SBOFF       2192
struct winsb {
    unsigned short base;        /* 0  DSP base port (220h), 0: no emulation */
    unsigned short mpu;         /* 2  MPU-401 port (330h), 0: none */
    unsigned char  irq;         /* 4  5 or 7 (2, 10 too) */
    unsigned char  dma8;        /* 5  0, 1 or 3 */
    unsigned char  dma16;       /* 6  5, 6 or 7 (the 8-bit channel when 0) */
    unsigned char  flags;       /* 7  SBF_* */
    unsigned char  irqedge;     /* 8  set by the core when the interrupt line rises */
    unsigned char  irqline;     /* 9  interrupt line */
    unsigned char  rdstat;      /* 10 DSP read buffer status (bit 7: data to read) */
    unsigned char  mpustat;     /* 11 MPU-401 status (bit 7 clear: data to read) */
    unsigned char  oplidx[2];   /* 12 OPL register index, bank 0 / 1 */
    unsigned char  t1, t2;      /* 14 OPL timer counts */
    unsigned char  tctl;        /* 16 OPL timer control (register 4) */
    unsigned char  tstat;       /* 17 OPL status bits 7-5 */
    unsigned char  pic;         /* 18 DOS: OCW3 read register command seen during a simulated IRQ */
    unsigned char  inirq;       /* 19 DOS: a simulated IRQ handler runs */
    unsigned long  t1lo, t1hi;  /* 20 TSC at the start of OPL timer 1 */
    unsigned long  t2lo, t2hi;  /* 28 TSC at the start of OPL timer 2 */
    unsigned long  tsc80;       /* 36 TSC ticks in 80 us */
    unsigned long  qpi;         /* 40 DOS: QPI entry (seg:off), 0 none */
    unsigned short ntraps;      /* 44 DOS: ports trapped */
    unsigned short irqs;        /* 46 interrupts raised */
    unsigned long  tticks;      /* 48 DOS: RTC ticks */
    char           spec[24];    /* 52 /SB:A220,I5,D1,H5,P330 as given */
    unsigned char  xflags;      /* 76 SBX_* */
    unsigned char  type;        /* 77 card type, the T of BLASTER: 1 SB 1.x, 2 SB Pro, 3 SB 2.0,
                                   4 / 5 SB Pro 2, 6 SB16 (/Tn, /SB:..,Tn; 0: 6) */
    unsigned char  wrstat;      /* 78 DSP write buffer status (bit 7: busy) */
};
#define SBF_ON          0x01    /* emulation runs */
#define SBF_NOOPL       0x02    /* no FM synthesizer ports */
#define SBF_NOMPU       0x04    /* no MPU-401 */
#define SBF_DOSTRAP     0x08    /* DOS: ports trapped through the QPI of QEMM / JEMM + QPIEMU */
#define SBF_RTC         0x10    /* DOS: driven by the RTC periodic interrupt */
#define SBF_VXD         0x20    /* Windows: the VxD emulates it in MS-DOS boxes */
#define SBF_V86         0x40    /* DOS: the built-in V86 monitor of WINAUDIO.SYS traps the ports */
#define SBF_OFF         0x80    /* /NOSB */
#define SBX_HWFM        0x04    /* /HWFM: the FM ports reach the real OPL3 of a PCI sound card */
#define SBX_NOMODE      0x01    /* DOS: the DMA mode and mask registers stay with QEMM's DMA
                                   translation (not trapped): the card's channel is taken as
                                   auto-init and unmasked */
#define SBX_USBMIDI     0x02    /* /USBMIDI: the MPU-401 plays on the USB MIDI output of WINUSB
                                   (through the sound bridge), the synthesizer when there is none */
#define SBX_USBMIDIIN   0x08    /* /USBMIDIIN: USB MIDI input of WINUSB to the MPU-401 (UART mode),
                                   through the sound bridge; implies /USBMIDI */
#define SBX_HWMIDI      0x80    /* /SB:...,M1: the MPU-401 / DSP MIDI bytes go to the sound card's
                                   own MIDI port (MPU-401 UART of a Live! / Audigy), not the synthesizer */

/* Sound bridge between WINAUDIO and WINUSB, at this offset from the control block of both:
   the Sound Blaster emulation and the synthesizer of WINAUDIO play on a USB Audio device of
   WINUSB. WINAUDIO (the producer) mixes into a ring in its memory; WINUSB (the consumer)
   plays that ring as a stream of its own. DOS: the drivers link their control blocks at
   their start (peer); VxDs of Windows 95/98/ME find each other through Get_DDB (WINDRV's
   DDB is followed by 'WBRG' and the address of this block). */
#define WIN_BROFF       2272
#define WINBR_MAGIC     0x47524257UL    /* 'WBRG' */
struct winbridge {
    unsigned long  magic;       /* 0  WINBR_MAGIC: the block is in use */
    unsigned long  peer;        /* 4  DOS: seg:off of the other driver's control block */
    unsigned long  phys;        /* 8  producer: ring (struct winring + data), physical */
    unsigned long  lin;         /* 12 producer: ring, linear in the VxD (VMM's address space) */
    unsigned long  size;        /* 16 producer: ring data bytes */
    unsigned long  rate;        /* 20 producer: 16-bit stereo at this rate */
    unsigned short seq;         /* 24 producer: changes when the ring is set up again */
    unsigned char  state;       /* 26 producer: 1 the ring runs; consumer: 1 it plays the ring */
    unsigned char  outs;        /* 27 consumer: USB Audio outputs present (bits 6-0), bit 7
                                   (WINBR_HASMIDI) a USB MIDI output */
    unsigned long  beat;        /* 28 consumer: counts its services of the ring */
};
#define WINBR_HASMIDI   0x80
/* MIDI bytes for the consumer's USB MIDI output (WINAUDIO /USBMIDI: the MPU-401 of the Sound
   Blaster emulation): when the producer's ring has rsv[0] = WINBR_MIDI, this queue follows
   its data (ring + 32 + size) */
#define WINBR_MIDI      0x4944494DUL    /* 'MIDI' */
#define WINBR_MQ        496
struct winbrmidi {
    unsigned long  magic;       /* 0  WINBR_MIDI */
    unsigned long  wr;          /* 4  producer: bytes written */
    unsigned long  rd;          /* 8  consumer: bytes taken */
    unsigned long  rsv;         /* 12 producer: WINBR_MIDIIN when struct winbrmidiin follows and
                                   it wants USB MIDI input (/USBMIDIIN) */
    unsigned char  q[WINBR_MQ]; /* 16 the bytes, at wr / rd modulo WINBR_MQ */
};
/* USB MIDI input for the producer (the MPU-401 of the Sound Blaster emulation): the consumer
   reads its first USB MIDI input into this queue, right after struct winbrmidi */
#define WINBR_MIDIIN    0x4E44494DUL    /* 'MIDN' */
struct winbrmidiin {
    unsigned long  magic;       /* 0  WINBR_MIDIIN */
    unsigned long  wr;          /* 4  consumer: bytes written */
    unsigned long  rd;          /* 8  producer: bytes taken */
    unsigned long  rsv;         /* 12 */
    unsigned char  q[WINBR_MQ]; /* 16 the bytes, at wr / rd modulo WINBR_MQ */
};

/* WINAUDIO: the ISA sound cards found, at this offset from the control block (WINAUDIO has no
   drive units: the space after the firmware table). The DOS core fills it in; the VxD of
   Windows 3.x finds the cards again (their ISA Plug and Play configuration stays). */
#define WIN_ISAOFF      1600
#define WIN_MAXISA      7
struct winisacard {             /* 48 bytes */
    char           name[24];    /* 0  "Sound Blaster 16", "CS4232", "GUS MAX" ... */
    char           pnp[8];      /* 24 ISA PnP logical device id ("CTL0031"), "" not PnP */
    unsigned short io0;         /* 32 main port */
    unsigned short io1;         /* 34 second port (codec, control ...), 0 none */
    unsigned short mpu;         /* 36 MPU-401 UART, 0 none */
    unsigned short opl;         /* 38 OPL FM synthesizer, 0 none */
    unsigned char  irq;         /* 40 0xFF none */
    unsigned char  dma8;        /* 41 0xFF none */
    unsigned char  dma16;       /* 42 0xFF none */
    unsigned char  kind;        /* 43 ISAK_* */
    unsigned char  flags;       /* 44 ISAC_* */
    unsigned char  dev;         /* 45 sound device of the engine + 1, 0 none */
    unsigned char  csn;         /* 46 ISA PnP card select number, 0 not PnP */
    unsigned char  ldn;         /* 47 ISA PnP logical device */
};
#define ISAK_SB         1       /* Sound Blaster family and its clones */
#define ISAK_WSS        2       /* Windows Sound System: AD1848 / CS4231 / CS423x / OPL3-SA ... */
#define ISAK_GUS        3       /* Gravis UltraSound family */
#define ISAK_ESS        4       /* ESS AudioDrive */
#define ISAK_FW         5       /* cards with a DSP that needs firmware (MultiSound, SoundScape, WaveFront) */
#define ISAK_OTHER      6
#define ISAK_XMIDI      24      /* standalone MIDI port, OPL or PC speaker (extmidi.c, pcsp.c) */
#define ISAC_SBCOMPAT   0x01    /* serves DOS programs as a Sound Blaster itself */
#define ISAC_OPL        0x02    /* a real OPL2 / OPL3 at the opl port */
#define ISAC_MPU        0x04    /* an MPU-401 UART at the mpu port */
#define ISAC_PNP        0x08    /* ISA Plug and Play */
#define ISAC_OURS       0x10    /* configured / activated by WINAUDIO */
#define ISAC_NOPCM      0x20    /* found, but no sound device (no DMA channel, firmware missing ...) */
struct winisa {
    char           spec[28];    /* 0  /ISA:... as given */
    unsigned char  n;           /* 28 cards found */
    unsigned char  flags;       /* 29 WISA_* */
    unsigned char  rsv[2];
    struct winisacard card[WIN_MAXISA];  /* 32 */
};
#define WISA_SBOFF      0x01    /* the Sound Blaster emulation stepped aside for a real card */

/* WINAUDIO.SYS: the built-in V86 monitor (no EMM386 / JEMM needed), VCPI server and DPMI host,
   at this offset from the control block (WINAUDIO has no BPBs there). WINAUDIO.SYS fills in
   the offsets of its real-mode pieces before FN_VMSTART. */
#define WIN_VMOFF       2304
/* WINAUDIO.SYS: the PC speaker (pcsp.c), at this offset from the control block: on (byte 0,
   set by the core), the tick divider (1), the index of the next count (word 2), the 2048
   PIT counts (8 ..) that its INT 70h handler writes to PIT channel 2, one per RTC tick */
#define WIN_PCSPOFF     2368
#define WIN_PCSPCNT     2048
struct winvm {
    unsigned short flags;       /* 0  VMF_* */
    unsigned short drvseg;      /* 2  segment of WINAUDIO.SYS */
    unsigned long  xms;         /* 4  XMS driver entry (seg:off) */
    unsigned short o_ret;       /* 8  return of the monitor's real-mode calls (hypercall) */
    unsigned short o_rawpm;     /* 10 DPMI raw switch real -> protected mode (hypercall) */
    unsigned short o_cbs;       /* 12 DPMI real-mode callbacks, 2 bytes each */
    unsigned short o_rmnull;    /* 14 DPMI state save / restore in real mode (RETF) */
    unsigned short o_rm16;      /* 16 16-bit protected-mode code back to real mode */
    unsigned short o_term;      /* 18 INT 21h (program termination with AX) */
    unsigned short o_callret;   /* 20 call_ret of the core call (dword) */
    unsigned short o_vret;      /* 22 V86 return point of the core call */
    unsigned short o_savess;    /* 24 its real-mode SS (word) */
    unsigned short o_saveesp;   /* 26 and ESP (dword) */
    unsigned short o_gw;        /* 28 VCPI gateway data (VMGW_*) */
    unsigned short o_gwpm;      /* 30 VCPI protected-mode entry */
    unsigned short o_gwvc;      /* 32 switch into a VCPI client */
    unsigned short o_rmss;      /* 34 real-mode exit: SS, SP (words) */
    unsigned char  cpu;         /* 36 CPU family for DPMI (3..6) */
    unsigned char  ncb;         /* 37 real-mode callbacks */
    unsigned short o_iret;      /* 38 IRET (INT 67h without an EMS driver) */
    unsigned long  bios70;      /* 40 INT 70h vector at the start (the BIOS) */
    unsigned long  traps;       /* 44 port accesses trapped */
    unsigned long  ints;        /* 48 interrupts reflected to real mode */
    unsigned short clients;     /* 52 DPMI clients started */
    unsigned short vcpis;       /* 54 VCPI mode switches */
    unsigned short o_rmtgt;     /* 56 real-mode exit: far pointer to the real-mode part */
    unsigned char  pmode;       /* 58 a DPMI client is active */
    unsigned char  ems_mb;      /* 59 /EMS:n: expanded memory offered, MB (0: 16) */
    unsigned short o_vmon;      /* 60 vm_on (byte): core calls go through the monitor */
    unsigned short o_sbpsp;     /* 62 the PSP of the program that writes to the card (word, for
                                   its reset when that program ends), the DOS SDA after it (dword) */
};
#define VMF_ON          0x0001  /* the monitor runs (DOS in V86 mode) */
#define VMF_NODPMI      0x0002  /* /NODPMI */
#define VMF_NOVCPI      0x0004  /* /NOVCPI */
#define VMF_NOVME       0x0008  /* /NOVME: virtual-8086 mode extensions not used */
#define VMF_VME         0x0010  /* VME in use */
#define VMF_WIN         0x0020  /* switched back to real mode for Windows 386 enhanced mode */
#define VMF_NOV86       0x0040  /* /NOV86 */
#define VMF_DEBUG       0x0080  /* /VMDEBUG: log to the debug port */
#define VMF_WINSTD      0x0100  /* Windows standard mode runs (it needs VCPI) */
#define VMF_VCPI        0x0200  /* /VCPI: VCPI for every program (else only without DPMI) */
#define VMF_USEVME      0x0400  /* /VME: use the virtual-8086 mode extensions (faster INT n) */
#define VMF_NOEMS       0x0800  /* /NOEMS: no expanded memory from the monitor */
#define VMF_EMS         0x1000  /* the monitor offers expanded memory (EMMXXXX0) */
/* VCPI gateway data in WINAUDIO.SYS (offsets from o_gw) */
#define VMGW_CR3        0
#define VMGW_CR4        4
#define VMGW_GDTR       8
#define VMGW_IDTR       14
#define VMGW_TSSD       20
#define VMGW_ESP0P      24
#define VMGW_EXIT       28
#define VMGW_LDT        34
#define VMGW_TR         36
#define VMGW_DS         38
#define VMGW_CCR3       40
#define VMGW_CGDTR      44
#define VMGW_CIDTR      50
#define VMGW_CLDT       56
#define VMGW_CTR        58
#define VMGW_CEIP       60
#define VMGW_CCS        64
#define VMGW_REGS       68
#define VMGW_FRAME      100

/* parameters passed by the platform to core_init */
struct core_params {
    unsigned long pool_lin;
    unsigned long pool_phys;
    unsigned long pool_size;
    unsigned long cb_lin;
    unsigned long mode;         /* 1 DOS, 2 VxD */
    unsigned long flags;
    unsigned long reserved[2];  /* DOS: [0] is the ring address, [1] the optional module window */
    unsigned long options_lin; /* DOS: linear address of the DEVICE= option tail */
};

/* ---- application API (INT 2Fh AH=mplex AL=01h, ES:BX -> winapireq) ---- */
#define WINF_INFO        0x0001
#define WINF_USBTREE     0x0010
#define WINF_USBDESC     0x0011
#define WINF_USBEJECT    0x0012
#define WINF_TBTREE      0x0013  /* buf: wintbnode array (Thunderbolt / USB4 host, routers, tunnels) */
#define WINF_DISKS       0x0020
#define WINF_RAWREAD     0x0021
#define WINF_CDREQ       0x0023  /* buf: DOS request header for the CD-ROM device (WINCD.SYS) */
#define WINF_RAWIO       0x0024  /* arg0 disk | 80000000h write, arg1:arg2 LBA, buf/buflen: sectors */
#define WINF_BIOSMAP     0x0025  /* buf: winbiosmap: the BIOS disks on controllers the driver took */
#define WINF_UNITS       0x0022  /* legacy disk query: returns an empty list */
#define WINF_LOG         0x0030
#define WINF_SETOPT      0x0040  /* arg0 4: debug level arg1; 5: pointer speed arg1 percent (25..400,
                                   0xFFFFFFFF only asks) -> retlen percent */
#define WINF_FLUSH       0x0041

#define WINF_AUD_DEVS    0x0050  /* buf: winauddev array */
#define WINF_AUD_OPEN    0x0051  /* arg0 dev | dir << 8, arg1 rate, arg2 bits | ch << 8 | float << 16,
                                   buf: winring (seg:off) -> retlen stream id */
#define WINF_AUD_CTL     0x0052  /* arg0 stream, arg1 AC_*, arg2 value */
#define WINF_AUD_MIX     0x0053  /* arg0 dev, arg1 MX_* (| 0x80000000 set), arg2 value -> retlen value */
#define WINF_AUD_SB      0x0055  /* buf: winsb (Sound Blaster emulation settings and state);
                                   arg0 1: the card becomes type arg1 (1-6, BLASTER T) first */
#define WINF_AUD_MIDI    0x0054  /* arg0 dev (0xFF synthesizer), arg1 short message or buf/buflen */
#define WINF_AUD_VOLS    0x0056  /* the saved mixer settings: arg0 0 get (buf: winvolrec array, retlen
                                   bytes), 1 set (buf/buflen: winvolrec array, kept and applied) */
#define WINF_AUD_DSNODE  0x0057  /* Windows 95/98/ME: arg0 dev -> retlen devnode of its DirectSound
                                   driver (WINSOUND.DRV: DRV_QUERYDEVNODE) */
#define WINF_AUD_MIDIIN  0x0058  /* arg0 dev, arg1 1 open / 2 close / 0 read: buf/buflen gets the MIDI
                                   bytes that arrived -> retlen bytes */
#define WINF_AUD_ISA     0x0059  /* buf: winisa (the ISA sound cards); arg0 1: buf/buflen hold
                                   "BLASTER=... ULTRASND=..." hints and the cards are probed again */

/* USB video class cameras (WINUSB) */
#define WINF_CAM_DEVS    0x0060  /* buf: wincamdev array */
#define WINF_CAM_MODES   0x0061  /* arg0 camera: buf: wincammode array */
#define WINF_CAM_START   0x0062  /* arg0 camera, arg1 mode */
#define WINF_CAM_STOP    0x0063  /* arg0 camera */
#define WINF_CAM_FRAME   0x0064  /* arg0 camera, arg1 offset into the frame: offset 0 takes the newest
                                   frame (winframe header, then data), later offsets continue it;
                                   WINE_BUSY when no new frame is there */

/* generic USB transfers for programs and drivers outside the core (WINUSB, core/usbgen.c).
   arg0 is always the device id of WINF_USBTREE (winusbnode.id). */
#define WINF_USB_OPEN    0x0070  /* take a device no class driver has; WINE_BUSY otherwise */
#define WINF_USB_CLOSE   0x0071  /* give it back, pending transfers are cancelled */
#define WINF_USB_CONTROL 0x0072  /* arg1 bmRequestType | bRequest << 8 | wValue << 16, arg2 wIndex,
                                   buf/buflen: the data stage (wLength = buflen, at most 4096)
                                   -> retlen bytes moved.  SET_CONFIGURATION and SET_INTERFACE
                                   are followed by the core (descriptors, open pipes) */
#define WINF_USB_XFER    0x0074  /* arg1 endpoint address (bit 7: IN), arg2 time-out in ms,
                                   buf/buflen (at most 65536) -> retlen.  OUT waits (0: 5 s).
                                   IN: WINE_BUSY when nothing arrived in time - the transfer
                                   stays queued and the next call continues it (0: poll) */
#define WINF_USB_RESETEP 0x0075  /* arg1 endpoint address: clear a halt, data toggle to 0 */

#define WINE_OK          0
#define WINE_BADFN       1
#define WINE_NODEV       2
#define WINE_IO          3
#define WINE_SMALL       4
#define WINE_BUSY        5
#define WINE_NOCORE      6

struct winbiosmap {              /* WINF_BIOSMAP: BIOS disk 80h + k is our disk disk[k] - 1 */
    unsigned char  disk[8];
    unsigned long  sectors[8];  /* 512-byte sectors (low 32 bits) */
    unsigned long  sectorshi[8];
};

struct winapireq {               /* 32 bytes */
    unsigned short fn;
    unsigned short status;
    unsigned long  arg0;
    unsigned long  arg1;
    unsigned long  arg2;
    unsigned long  buflen;
    unsigned long  retlen;
    unsigned long  buf;         /* real-mode seg:off (or linear when called inside the VxD) */
    unsigned long  rsv;
};

/* ---- sound ---- */
#define WINRING_MAGIC    0x47523357UL    /* 'WINRG' */
struct winring {                 /* 32-byte header + data, in conventional memory */
    unsigned long  magic;
    unsigned long  size;        /* data bytes, multiple of the frame size */
    unsigned long  wr;          /* producer: total bytes written */
    unsigned long  rd;          /* consumer: total bytes taken */
    unsigned long  pos;         /* playback: bytes heard so far; capture: bytes recorded */
    unsigned long  flags;       /* RF_* */
    unsigned long  rsv[2];
};
#define RF_UNDERRUN     0x0001
#define RF_OVERRUN      0x0002
#define RF_GONE         0x0004  /* device removed */

#define WINAC_OUT        0x01    /* winauddev.caps */
#define WINAC_IN         0x02
#define WINAC_MIDI       0x04    /* MIDI output (USB MIDI) */
#define WINAC_SYNTH      0x08    /* built-in synthesizer on this device */
#define WINAC_MIDIIN     0x10    /* MIDI input (USB MIDI) */

#define AS_MIC          0x01    /* input sources */
#define AS_LINE         0x02
#define AS_CD           0x04
#define AS_AUX          0x08
#define AS_MIX          0x10

#define MX_MASTER       0       /* volumes: left | right << 16, 0..65535 */
#define MX_WAVE         1
#define MX_SYNTH        2
#define MX_INGAIN       3
#define MX_CD           4
#define MX_LINE         5
#define MX_COUNT        6
#define MX_SRC          0x100   /* WINF_AUD_MIX: input source (AS_*) */
#define MX_MUTE         0x101   /* WINF_AUD_MIX: master mute */

/* mixer settings of one device, kept by the driver (WINF_AUD_VOLS): Windows 95/98/ME keep them
   in the registry, DOS in WINAUDIO.VOL (AUDTEST MIX writes it, WINAUDIO.SYS loads it) */
struct winvolrec {
    unsigned long  key;         /* CRC of the device name, USB / PCI ids */
    unsigned long  vol[6];      /* MX_MASTER .. MX_LINE */
    unsigned char  insrc;       /* recording source (AS_*), 0 none */
    unsigned char  mute;
    unsigned char  rsv[2];
};

#define AC_START        1       /* WINF_AUD_CTL */
#define AC_PAUSE        2
#define AC_RESET        3       /* stop and forget queued data */
#define AC_CLOSE        4
#define AC_VOLUME       5       /* stream volume: left | right << 16 */

struct winauddev {               /* 64 bytes */
    unsigned char  id;
    unsigned char  type;        /* 1 HDA 2 AC'97 3 USB */
    unsigned char  caps;        /* WINAC_* */
    unsigned char  insrcs;      /* AS_* */
    unsigned long  rate;        /* hardware sample rate */
    unsigned short vid, pid;
    unsigned char  insrc;
    unsigned char  hwvol;
    unsigned char  gone;
    unsigned char  rsv;
    char           name[48];
};

struct wininfo {                 /* WINF_INFO */
    unsigned short version;
    unsigned short mode;        /* 1 DOS core, 2 VxD */
    unsigned long  flags;
    unsigned char  ndisks;
    unsigned char  nunits;
    unsigned char  firstdrive;
    unsigned char  nhc;
    unsigned char  nusbdev;
    unsigned char  ncd;         /* CD/DVD drives (WINDISK: DOS CD-ROM device units) */
    unsigned char  rsv[2];
    unsigned long  poolfree;
    unsigned long  uptime_ms;
    char           build[32];
};

struct windiskinfo {             /* WINF_DISKS, one per disk */
    unsigned char  index;
    unsigned char  kind;        /* 1 AHCI 2 NVMe 3 USB 4 IDE */
    unsigned char  present;
    unsigned char  shared;
    unsigned long  sectors_lo;
    unsigned long  sectors_hi;
    unsigned long  ssize;
    unsigned long  key;
    unsigned long  reads;
    unsigned long  writes;
    unsigned long  errors;
    char           model[41];
    char           serial[21];
    char           letters[10];
    unsigned short usbdev;      /* USB device id (winusbnode.id) of a USB disk, 0 otherwise */
};

#define CAM_YUY2        1       /* wincammode.type */
#define CAM_MJPEG       2
#define CAM_NV12        3

struct wincamdev {               /* 72 bytes */
    unsigned char  id;
    unsigned char  nmodes;
    unsigned char  gone;
    unsigned char  active;      /* streaming, mode + 1 */
    unsigned short usbdev;      /* winusbnode.id */
    char           name[64];    /* "<manufacturer> <product>" */
};

struct wincammode {              /* 16 bytes */
    unsigned char  fmt, frame, type, rsv;
    unsigned short w, h;
    unsigned long  interval;    /* 100 ns units */
    unsigned long  maxsize;     /* bytes of a frame, 0: too large for the driver */
};

struct winframe {                /* 16 bytes in front of the frame data */
    unsigned long  seq;
    unsigned long  size;
    unsigned short w, h;
    unsigned char  type, rsv[3];
};

/* Thunderbolt / USB4 node, WINF_TBTREE returns an array of these; the first is the host */
#define TN_HOST     1           /* bw_up: host interface version, bw_down: firmware mode / security level */
#define TN_ROUTER   2           /* nhops: adapter count */
#define TN_ADAPTER  3           /* tunnel: 0 lane (src: lane state) 1 PCIe 2 USB3 14 DisplayPort, dst: remote router */
#define TN_TUNNEL   4           /* tunnel: 1 PCIe 2 USB3, src/dst adapters, bw: USB3 Mb/s */
#define TN_ICMDEV   5           /* device known to the firmware CM: bw_up/bw_down first UUID words */
#define TNF_USB4     0x01
#define TNF_ACTIVE   0x02
#define TNF_FIRMWARE 0x04       /* tunnel built by the firmware / BIOS; ICM device: boot device */
#define TNF_APPROVED 0x08
#define TNF_MODE(f)  (((f) >> 4) & 3)   /* host: 1 software CM, 2 firmware CM */

struct wintbnode {               /* 64 bytes */
    unsigned char  type;        /* TN_* */
    unsigned char  depth;
    unsigned char  port;        /* adapter number / parent lane of a router / ICM link */
    unsigned char  flags;       /* TNF_* */
    unsigned short vendor, device;
    unsigned long  route_lo, route_hi;  /* host: PCI bus<<8|devfn */
    unsigned char  tunnel, src, dst, nhops;
    unsigned long  bw_up, bw_down;
    char           name[36];
};

/* USB tree node, WINF_USBTREE returns an array of these */
#define UN_HC       1
#define UN_DEV      2
#define UN_PORT     3

#define UD_NONE     0
#define UD_HUB      1
#define UD_KBD      2
#define UD_MOUSE    3
#define UD_BOT      4
#define UD_UAS      5
#define UD_HIDOTHER 6
#define UD_AUDIO    7
#define UD_MIDI     8
#define UD_TABLET   9
#define UD_VIDEO    10
#define UD_WDM      11          /* given to its Windows driver through the WDM bridge (98 / ME) */
#define UD_APP      12          /* opened by a program or driver through WINF_USB_OPEN */

struct winusbnode {              /* 160 bytes */
    unsigned char  type;        /* UN_* */
    unsigned char  depth;
    unsigned char  speed;       /* 0 low 1 full 2 high 3 super 4 super+ */
    unsigned char  port;        /* port on parent (1-based) */
    unsigned short id;
    unsigned short parent;
    unsigned short vid, pid, bcd, bcdusb;
    unsigned char  cls, sub, proto, addr;
    unsigned char  nports;
    unsigned char  driver;      /* UD_* */
    unsigned char  hctype;      /* 1 UHCI 2 OHCI 3 EHCI 4 xHCI */
    unsigned char  config;
    unsigned short maxpower;    /* mA */
    unsigned short iface_count;
    unsigned long  portstatus;
    unsigned long  errors;
    unsigned long  xfers;
    unsigned long  pciloc;      /* controllers: bus<<8|devfn */
    unsigned long  mmio;
    unsigned char  irq;
    unsigned char  luns;
    unsigned char  slot;        /* xHCI slot id */
    unsigned char  rsv;         /* driver detail: USB Audio class version (1, 2) */
    char           letters[8];
    char           manuf[32];
    char           product[40];
    char           serial[24];
};

#pragma pack(pop)

#endif
#endif /* WINAPI_CAPABILITIES_ONLY */
