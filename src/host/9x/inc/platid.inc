; platid.inc - the host's identifiers, for NASM. src/host/9x/inc/platid.h is
; the same id list for C. The capabilities match winapi.h.

PLAT_PM_MOUSE_ASYNC equ 4D50h          ; PM function 1 opt-in in BX
PLAT_PM_MOUSE_PENDING equ 1            ; PM function 1 result in AX
PLAT_MOUSE_PS2_READY equ 2             ; mouse callback DI, PS/2 status in BX

PLAT_VXD_ID     equ 6D41h               ; PLAT.386, PLAT.VXD
PLAT_WINHID_VXD_ID equ 6D42h           ; winhid VxD id (decided)
%define PLAT_WINHID_DDB_NAME 'RDCHID  ' ; winhid DDB name
PLAT_WINHID_POINTER_CLOSED equ 6D428002h ; HID_Pointer_Deliver EAX: RDCHID closing
PLAT_GET_VERSION equ 0000h              ; PLAT service index
PLAT_GET_BUS_INTERFACE equ 0001h        ; PLAT service index
PLAT_API_GET_BUS_TABLE equ 0020h        ; PLAT V86 API function
PLAT_QUERY_MSG  equ 70005243h           ; used by the guest probe only
PLAT_QUERY_SIG  equ 50434452h           ; bytes R D C P
WIN_VERSION     equ 0122h               ; Windows 9x VxD API
WIN_386_VERSION equ 0123h               ; Enhanced-mode VxD API
WIN_DOS_VERSION equ 0123h               ; DOS loader and core
PLAT_MX_PEER    equ 0Bh                 ; publish or clear the DOS peer slot
PLAT_MX_FIRST   equ 0C0h                ; multiplex ids scanned, first
PLAT_MX_LAST    equ 0FFh                ; and last
PLAT_MX_BX      equ 'PL'                ; installation answer in BX
PLAT_MX_CX      equ 'AT'                ; and in CX

PLAT_CAP_VALID  equ 80000000h
PLAT_CAP_INPUT  equ 00000001h
PLAT_CAP_BUS    equ 00000002h
PLAT_CAP_RING   equ 00000004h
PLAT_CAP_EXT    equ 00000008h
PLAT_CAP_INTREE_I2C equ 00000010h       ; in-tree HID over I2C client is present in this build
PLAT_CAP_I2C_SUFFIX equ 00000020h
PLAT_CAP_ACPI_IDS equ 00000040h
; The image build passes the value from platpublish.h.
%ifndef PLAT_I2C_SUFFIX_PUBLISHED
%define PLAT_I2C_SUFFIX_PUBLISHED 0
%endif
%ifndef PLAT_ACPI_IDS_PUBLISHED
%define PLAT_ACPI_IDS_PUBLISHED 0
%endif
PLAT_IDENT_CAP equ PLAT_I2C_SUFFIX_PUBLISHED * PLAT_ACPI_IDS_PUBLISHED * PLAT_CAP_ACPI_IDS
PLAT_SUFFIX_CAP equ PLAT_I2C_SUFFIX_PUBLISHED * PLAT_CAP_I2C_SUFFIX
PLAT_CAPS_VXD_PREFIX equ 80000012h
PLAT_CAPS_386_PREFIX equ 80000002h
PLAT_CAPS_VXD equ PLAT_CAPS_VXD_PREFIX | PLAT_SUFFIX_CAP | PLAT_IDENT_CAP
PLAT_CAPS_386 equ PLAT_CAPS_386_PREFIX | PLAT_SUFFIX_CAP | PLAT_IDENT_CAP
PLAT_CAPS_DOS_PREFIX equ 8000000Eh
PLAT_CAPS_DOS equ PLAT_CAPS_DOS_PREFIX | PLAT_SUFFIX_CAP | PLAT_IDENT_CAP
PLAT_CORE_CAP_SIG equ 50414352h         ; 'RCAP'

; winring.h header constants and C field offsets (checked by ringcheck.py).
WIN_RING_SIGNATURE equ 52434452h
WIN_RING_VERSION equ 0001h
WIN_RING_HEADER equ 0020h
WIN_RING_ENTRY  equ 0010h
WIN_RING_COUNT  equ 0040h
WIN_RING_RESET  equ 0001h
WIN_RING_OVERFLOW equ 0002h
WR_SIGNATURE    equ 00h
WR_VERSION      equ 04h
WR_HEADER_SIZE  equ 06h
WR_ENTRY_SIZE   equ 08h
WR_COUNT        equ 0Ah
WR_GENERATION   equ 0Ch
WR_FLAGS        equ 0Eh
WR_LOST         equ 10h
WR_HEAD         equ 14h
WR_TAIL         equ 16h
WR_PADDING      equ 18h
WRE_KIND        equ 00h
WRE_SOURCE      equ 01h
WRE_FLAGS       equ 02h
WRE_BUTTONS     equ 03h
WRE_X           equ 04h
WRE_Y           equ 06h
WRE_WHEEL       equ 08h
WRE_HWHEEL      equ 09h
WRE_KEY         equ 0Ah
WRE_RESERVED    equ 0Ch

WINUSB_MPLEX    equ 0D4h                ; WINUSB.SYS
WINUSB_MX_BX    equ 3357h               ; its installation answer in BX
; RDCUDOS.SYS and RDCUWAPI.COM of rdc-usb-dos give the same answer (platid.h)
RDCU_WAPI_CX    equ 4157h               ; RDCUWAPI.COM: CX 'WA', where WINUSB.SYS keeps CX
RDCU_HDR_NAME   equ 0Bh                 ; RDCUDOS.SYS: 'RDCUSB' here in the block's drvseg
RDCU_NAME_LO    equ 55434452h
RDCU_NAME_HI    equ 4253h
WINUSB_VXD_ID   equ 3D34h               ; WINUSB.386, WINUSB.VXD
