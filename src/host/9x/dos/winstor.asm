; winstor.asm - PLATDRV.SYS: DOS character device driver front end of the 32-bit driver
; core of the 9x host (design record 0001)
;
; Resident part: device header, strategy/interrupt, control block (CB),
; protected-mode thunk (raw switch or VCPI) into the 32-bit core image that
; lives in an XMS block, INT 2Fh API / Windows startup handover, timer and
; DOS idle hooks, and module peer publication.
;
; Build: nasm -f bin -DPKG_PLAT -o PLATDRV.SYS winstor.asm

%include "../inc/platid.inc"
%include "winmod.inc"

        bits 16
        org 0

%ifdef PKG_PLAT
%define DRVNAME         'PLATDRV'
%define HDRNAME         'PLATDRV$'
%define BANNER          'PLATDRV - platform services - DOS, Windows 1.x/2.x/3.x/95/98/ME'
%define COREFILE        'PLATCORE.BIN'
%define VXDFILE         'PLAT.386'
%define DOSACTIVE       'core active in DOS / standard mode'
%endif

CBF_VXD         equ 0001h
CBF_DOSCORE     equ 0002h
CBF_USB         equ 0008h
CBF_VCPI        equ 0020h
CBF_NOCORE      equ 0040h
CBF_WHEEL4      equ 0100h
CBF_AUXWIN      equ 0400h
CBF_AUXBIOS     equ 0800h
CBF_MBOX        equ 1000h
CBF_QUIET       equ 00010000h
CBF_WINSTD      equ 00020000h

OPT_USB         equ 0001h
OPT_NOAHCI      equ 0002h
OPT_NONVME      equ 0004h
OPT_ALL         equ 0008h
OPT_VERBOSE     equ 0010h
OPT_DEBUG       equ 0020h
OPT_NOVXD       equ 0040h
OPT_NOHID       equ 0080h
OPT_NOMSC       equ 0100h
OPT_COM1        equ 0200h
OPT_NOKBC       equ 0400h
OPT_NVME        equ 0800h
OPT_NOIDE       equ 1000h
OPT_PIO         equ 2000h
OPT_WINONLY     equ 4000h
OPT_ISA         equ 8000h
OPT_SCREEN      equ 00010000h
OPT_POLL        equ 00020000h
OPT_NOXHCI      equ 00040000h
OPT_NOEHCI      equ 00080000h
OPT_NOOHCI      equ 00100000h
OPT_NOUHCI      equ 00200000h
OPT_NOROUTE     equ 00400000h
OPT_NOHDA       equ 00800000h
OPT_NOAC97      equ 01000000h
OPT_INVEAPD     equ 02000000h
OPT_NOGENERIC   equ 04000000h
OPT_HDAIMM      equ 08000000h
OPT_NOSYNTH     equ 10000000h
OPT_POSBUF      equ 20000000h
OPT_HDAGPIO     equ 40000000h
OPT_NOI2C       equ 80000000h
OPT2_NOTB       equ 0001h
OPT2_NOTBPCIE   equ 0002h
OPT2_NOTBUSB    equ 0004h
OPT2_PCIHP      equ 0008h
OPT2_DOSDISK    equ 0010h
OPT2_NODISK     equ 0020h
OPT2_NORELOC    equ 0040h
OPT2_NOPS2      equ 0400h
OPT2_NOTP       equ 1000h
OPT2_NOSMB      equ 2000h
OPT2_ALL4G      equ 0800h
OPT2_DSP        equ 0080h
OPT2_DMIC       equ 0100h
OPT2_NODSP      equ 0200h
OPT2_NOTPVOL    equ 4000h
OPT2_USBSB      equ 8000h

FN_INIT         equ 0
INIT_AGAIN      equ 2                   ; FN_INIT: call again (platdos.c)
CPF_AGAIN       equ 2                   ; core_params.flags, as in core.h
CPF_NOCLOCK     equ 4
FN_POLL         equ 2
FN_API          equ 4
FN_SHUTDOWN     equ 5
FN_RESUME       equ 6
WIN_DOSOFF      equ 2192            ; struct windos (WINUSB, WINDISK)
CB_TSCKHZ       equ 352

SEL_CODE32      equ 08h
SEL_DATA32      equ 10h
SEL_CODE16      equ 18h
SEL_DATA16      equ 20h
SEL_TSS         equ 28h
SEL_VCPI        equ 30h

; Return from an interrupt handler that called the previous handler: the caller gets the
; result flags (CF, PF, AF, ZF, SF, OF) and keeps its own IF, TF and DF. A plain RETF 2
; would return with the interrupt flag of the handler (cleared by the INT).
%macro IRETRES 0
        push bp
        mov bp, sp
        push ax
        pushf
        pop ax
        and ax, 08D5h
        and word [bp+6], 0F72Ah
        or [bp+6], ax
        pop ax
        pop bp
        iret
%endmacro

; control block field offsets (see winapi.h)
CB_MAGIC        equ 0
CB_VXDENTRY     equ 8
CB_FLAGS        equ 12
CB_CAPS         equ 16
CB_OPTS         equ 20
CB_COREPHYS     equ 24
CB_CORESIZE     equ 28
CB_IRQMASK      equ 32
CB_DRVSEG       equ 34
CB_MPLEX        equ 36
CB_DOSVER       equ 38
CB_CBLIN        equ 284
CB_TICKS        equ 288
CB_VXDPATH      equ 356
CB_OPTS2        equ 2046
CB_PEER         equ 448
CB_KQHEAD       equ 2000
CB_KQTAIL       equ 2001
CB_KQ           equ 2002

; ---------------------------------------------------------------------------
; device header
hdr:    dd -1
        dw 8000h                ; character device
        dw strategy
        dw interrupt
        db HDRNAME               ; eight-character name distinct from PLATDRV.SYS

; ---------------------------------------------------------------------------
; resident data
reqptr          dd 0
old2f           dd 0
old08           dd 0
old13           dd 0
old28           dd 0
old19           dd 0
tick16          dw 0FFFFh
xmsentry        dd 0
emb_handle      dw 0
emb_phys        dd 0
pd_phys         dd 0
drv_lin         dd 0
corefn          times 12 dd 0
core_stack      dd 0
call_fn         dd 0
call_arg        dd 0
call_ret        dd 0
save_cr0        dd 0
save_cr3        dd 0
save_ss         dw 0
save_sp         dw 0
save_esp        dd 0
rm_gdtr         dw 0
                dd 0
rm_idtr         dw 03FFh
                dd 0
busy            db 0
mode_vcpi       db 0
core_ok         db 0
handover        db 0            ; Windows enhanced mode owns the hardware
dos_poll        db 0
a20_local       db 0            ; 1: XMS local enable, 2: port 92h, to be undone
a20_p92         db 0
mplex           db 0            ; the INT 2Fh multiplex id, found at INIT
mplex_free      db 0            ; the first free id, kept while the scan looks for a duplicate
tickdiv         db 0

; the option tail of the DEVICE= line (upper cased), parsed by the core (hostopt.c); the
; driver also sets /NOKBC from it before entering the core
optline         times 96 db 0

pm_target       dd 0            ; linear of pm32
                dw SEL_CODE32
rm_target       dw rm_real
rm_seg          dw 0
vcpi_pmentry    dd 0
                dw SEL_VCPI
vcpi_sw_lin     dd 0

; VCPI switch structure
                align 4
vcpi_sw:
vsw_cr3         dd 0
vsw_gdtr        dd 0
vsw_idtr        dd 0
vsw_ldtr        dw 0
vsw_tr          dw SEL_TSS
vsw_eip         dd 0
vsw_cs          dw SEL_CODE32

                align 8
gdt:            times 9 dq 0
gdt_end:
gdtr            dw gdt_end - gdt - 1
                dd 0
                align 8
pm_idt:         times 32 dq 0
pm_idtr         dw 32 * 8 - 1
                dd 0
                align 4
tss:            times 104 db 0

; Win386 startup information structure
sis:            db 3, 0
sis_next        dd 0
sis_path        dd 0
sis_ref         dd 0
sis_inst        dd 0

                align 16
cb:             times 2048 db 0
; wincbx, right after the control block. Reserved in PLATDRV.SYS.
cbx_mode        db 0
cbx_bios        db 0
cbx_head        db 0
cbx_tail        db 0
cbx_bioscnt     db 0
cbx_ph          db 0
cbx_pt          db 0
cbx_psize       db 0
cbx_fn          dd 0
cbx_q           times 64 db 0
cbx_pk          times 16*4 db 0
                times WIN_DOSOFF + 6 - ($ - cb) db 0 ; shared DOS pointer settings

; These blocks follow the existing control block, wincbx and DOS settings.
                align 4, db 0
event_ring:     times WIN_RING_HEADER + WIN_RING_COUNT * WIN_RING_ENTRY db 0
plat_ext:
.ext_signature  dd 0
.ext_version    dw 1
.ext_size       dw plat_ext_end - plat_ext
.ext_instance   dd 0
.ext_table      dd 0
.ext_checksum   dw 0
                times 32 - ($ - plat_ext) db 0
plat_ext_end:

; The counter lives with the resident extension and skips zero on wrap.
ext_load:
        mov dword [cs:plat_ext.ext_signature], 0
        inc dword [cs:plat_ext.ext_instance]
        jnz ext_clear_table
        inc dword [cs:plat_ext.ext_instance]
ext_clear_table:
        pushf
        push ax
        push edx
        xor edx, edx
        call ext_set_table
        pop edx
        pop ax
        popf
        ret

ext_set_table:
        mov dword [cs:plat_ext.ext_signature], 0
        mov [cs:plat_ext.ext_table], edx
        mov word [cs:plat_ext.ext_checksum], 0

; The sum of all sixteen little-endian words, including the checksum,
; is zero modulo 65536. Include the final signature in the sum and
; publish it last so a reader can detect an update in progress.
ext_publish:
        push bx
        mov ax, (PLAT_QUERY_SIG & 0FFFFh) + (PLAT_QUERY_SIG >> 16)
        mov bx, plat_ext + 4
.sum:   add ax, [cs:bx]
        add bx, 2
        cmp bx, plat_ext_end
        jb .sum
        neg ax
        mov [cs:plat_ext.ext_checksum], ax
        mov dword [cs:plat_ext.ext_signature], PLAT_QUERY_SIG
        pop bx
        ret

; CF set on an 8086/80186 or a 286 (only 16-bit instructions here): FLAGS bits 12-15
; are always set on an 8086/80186 and always clear on a 286 in real mode
is386:
        push ax
        push bx
        pushf
        pop bx
        mov ax, bx
        and ax, 0FFFh
        push ax
        popf
        pushf
        pop ax
        and ax, 0F000h
        cmp ax, 0F000h
        je .no
        mov ax, bx
        or ax, 7000h
        push ax
        popf
        pushf
        pop ax
        push bx
        popf
        test ax, 7000h
        jz .no
        pop bx
        pop ax
        clc
        ret
.no:    push bx
        popf
        pop bx
        pop ax
        stc
        ret

; ---------------------------------------------------------------------------
strategy:
        mov [cs:reqptr], bx
        mov [cs:reqptr+2], es
        retf

interrupt:
        pushf
        cli
        cmp byte [cs:rq_onstk], 0
        jne .ownstk
        mov byte [cs:rq_onstk], 1
        mov [cs:rq_ss], ss
        mov [cs:rq_sp], sp
        push cs
        pop ss
        mov sp, rq_stack_top
        call .body
        cli
        mov ss, [cs:rq_ss]
        mov sp, [cs:rq_sp]
        mov byte [cs:rq_onstk], 0
        popf
        retf
.ownstk:
        call .body
        popf
        retf
.body:
        sti
        push ds
        push es
        les bx, [cs:reqptr]
        cmp byte [es:bx+2], 0
        jne .not0
        jmp init_fits                   ; INIT: is the whole driver in memory, then is386,
.asked: jnc .not0                       ; before the first 32-bit instruction
        push cs
        pop ds
        mov dx, msg_no386
        call print
        les bx, [cs:reqptr]
        mov byte [es:bx+0Dh], 0
        mov word [es:bx+0Eh], 0
        mov [es:bx+10h], cs
        mov word [es:bx+3], 810Ch
        pop es
        pop ds
        ret
.not0:  pushad
        les bx, [cs:reqptr]
        cmp byte [es:bx+2], 0
        jne .notinit
        jmp do_init
.notinit:
        mov word [es:bx+3], 8103h       ; unsupported character-device command
        popad
        pop es
        pop ds
        ret

; ---------------------------------------------------------------------------
; callcore: EAX = function index, EBX = argument. Returns EAX (-1 if busy/unavailable).
callcore:
        pushf
        cli
        cmp byte [cs:busy], 0
        jne .busy
        cmp byte [cs:core_ok], 1
        jne .busy
        mov byte [cs:busy], 1
        push ds
        push es
        push fs
        push gs
        pushad
        mov [cs:call_fn], eax
        mov [cs:call_arg], ebx
        mov [cs:save_ss], ss
        mov [cs:save_sp], sp
        mov [cs:save_esp], esp
        smsw ax
        test al, 1
        jnz .vcpi
        ; ---- real mode: raw switch with paging ----
        call a20_enable
        jnc .a20ok
        mov dword [cs:call_ret], -1
        jmp common_ret
.a20ok:
        sgdt [cs:rm_gdtr]
        sidt [cs:rm_idtr]
        mov eax, cr3
        mov [cs:save_cr3], eax
        lgdt [cs:gdtr]
        lidt [cs:pm_idtr]
        mov eax, [cs:pd_phys]
        mov cr3, eax
        mov eax, cr0
        mov [cs:save_cr0], eax
        or eax, 80000001h
        mov cr0, eax
        jmp far dword [cs:pm_target]
.vcpi:
        mov byte [cs:mode_vcpi], 1
        and byte [cs:gdt+SEL_TSS+5], 0FDh       ; TSS not busy
        mov esi, [cs:vcpi_sw_lin]
        mov ax, 0DE0Ch
        int 67h
        ; only reached if the switch failed
        mov byte [cs:mode_vcpi], 0
        mov dword [cs:call_ret], -1
        jmp common_ret
.busy:
        popf
        mov eax, -1
        ret

; 16-bit protected-mode return path (CS = SEL_CODE16, base = driver)
rm16:
        mov ax, SEL_DATA16
        mov ds, ax
        mov es, ax
        mov fs, ax
        mov gs, ax
        mov ss, ax
        mov eax, cr0
        and eax, 7FFFFFFEh
        mov cr0, eax
        jmp far [cs:rm_target]
rm_real:
        mov ax, cs
        mov ds, ax
        mov eax, [save_cr3]
        mov cr3, eax
        lidt [rm_idtr]
        lgdt [rm_gdtr]
        mov ss, [save_ss]
        mov esp, [save_esp]
        call a20_restore
        jmp common_ret

vcpi_ret:                       ; back in V86 mode
        mov ax, cs
        mov ds, ax
        mov ss, [save_ss]
        mov esp, [save_esp]
common_ret:
        mov byte [cs:busy], 0
        popad
        pop gs
        pop fs
        pop es
        pop ds
        mov eax, [cs:call_ret]
        popf
        ret

; A20 must be on for the raw switch (paging maps physical addresses 1:1 for the core).
; The normal raw switch tries XMS local enable first, then the fast gate at port 92h.
; With /NOKBC the raw switch tries port 92h first, then XMS if the fast gate fails.
; The private poll-stack path uses port 92h alone because an interrupt can arrive
; during an XMS operation; INT 19h may ask XMS, as what it interrupted never goes on.
; The return path restores any gate state changed here.
; CF set: A20 could not be enabled.
a20_check:                      ; CF clear when A20 is enabled
        push ds
        push es
        push ax
        xor ax, ax
        mov ds, ax
        not ax
        mov es, ax
        mov ax, [ds:0500h]
        cmp ax, [es:0510h]
        jne .on
        not word [ds:0500h]
        mov ax, [ds:0500h]
        cmp ax, [es:0510h]
        not word [ds:0500h]
        jne .on
        stc
        jmp .x
.on:    clc
.x:     pop ax
        pop es
        pop ds
        ret

a20_enable:
        mov byte [cs:a20_local], 0
        call a20_check
        jnc .ok
        cmp byte [cs:irq_onstk], 0
        jne .p92
        test word [cs:cb+CB_OPTS], OPT_NOKBC
        jz .xms
        call .p92                       ; try A20 without involving the XMS manager
        jnc .ok
.xms:   cmp dword [cs:xmsentry], 0
        je .fallback
        mov ah, 05h
        call far [cs:xmsentry]
        cmp ax, 1
        jne .fallback
        mov byte [cs:a20_local], 1
        call a20_check
        jnc .ok
        mov ah, 06h
        call far [cs:xmsentry]
        mov byte [cs:a20_local], 0
.fallback:
        test word [cs:cb+CB_OPTS], OPT_NOKBC
        jnz .fail                       ; /NOKBC already tried the fast gate
.p92:   in al, 92h
        cmp al, 0FFh
        je .fail
        mov [cs:a20_p92], al
        or al, 02h
        and al, 0FEh                    ; never pulse the reset bit
        out 92h, al
        call a20_check
        jc .p92fail
        mov byte [cs:a20_local], 2
.ok:    clc
        ret
.p92fail:
        mov al, [cs:a20_p92]
        and al, 0FEh
        out 92h, al
.fail:  stc
        ret

a20_restore:
        cmp byte [cs:a20_local], 1
        jne .p92
        mov ah, 06h
        call far [cs:xmsentry]
        ret
.p92:   cmp byte [cs:a20_local], 2
        jne .x
        mov al, [cs:a20_p92]
        and al, 0FEh
        out 92h, al
.x:     ret

; ---------------------------------------------------------------------------
; 32-bit protected mode part (CS = flat, EIP = driver linear + offset)
        bits 32
pm32:
        cld                     ; the interrupted code may run with DF = 1
        mov ax, SEL_DATA32
        mov ds, ax
        mov es, ax
        mov fs, ax
        mov gs, ax
        mov ss, ax
        ; Nothing may be pushed before ESP points to the core stack: ESP still holds the
        ; real-mode SP, and with the flat stack segment a push would land in DOS memory.
        ; The driver's linear address is patched into this instruction at init.
pm32_base:
        mov ebp, strict dword 0
        mov esp, [ebp+core_stack]
        push ebp
        push dword [ebp+call_arg]
        mov eax, [ebp+call_fn]
        call [ebp+corefn+eax*4]
        add esp, 4
        pop ebp
        mov [ebp+call_ret], eax
        cmp byte [ebp+mode_vcpi], 0
        jne .vback
        jmp SEL_CODE16:rm16
.vback:
        mov byte [ebp+mode_vcpi], 0
        ; the VCPI server reloads its own CR3 before reading the frame:
        ; the frame must live in conventional memory
        lea esp, [ebp+vstack_top]
        movzx eax, word [ebp+rm_seg]
        movzx ecx, word [ebp+save_ss]
        mov edx, [ebp+save_esp]
        push eax                ; GS
        push eax                ; FS
        push eax                ; DS
        push eax                ; ES
        push ecx                ; SS
        push edx                ; ESP
        push dword 00023002h    ; EFLAGS (VM, IOPL3)
        push eax                ; CS
        push dword vcpi_ret     ; EIP
        mov ax, 0DE0Ch
        call far dword [ebp+vcpi_pmentry]

; exception reporting while in protected mode: print and halt
%macro EXCSTUB 1
exc%1:  push strict dword %1
        jmp strict near exc_common
%endmacro
%assign i 0
%rep 32
EXCSTUB i
%assign i i+1
%endrep

exc_common:
        mov ax, SEL_DATA32
        mov ds, ax
        mov esi, [esp]          ; vector
        mov ebx, [esp+4]        ; error code or EIP
        mov ecx, [esp+8]
        mov edx, [esp+12]
        ; also on the first text line (white on red), for machines without port E9h/COM
        mov edi, 0B8000h
        push esi
        call pm_base
        lea esi, [eax+exc_text]
.t:     mov al, [esi]
        test al, al
        jz .td
        mov [edi], al
        mov byte [edi+1], 4Fh
        add edi, 2
        inc esi
        jmp .t
.td:    pop esi
        mov al, 'X'
        out 0E9h, al
        mov eax, esi
        call hex32
        mov eax, ebx
        call hex32
        mov eax, ecx
        call hex32
        mov eax, edx
        call hex32
        mov eax, cr2
        call hex32
.halt:  cli
        hlt
        jmp .halt

hex32:  push ecx
        mov ecx, 8
.l:     rol eax, 4
        push eax
        and al, 0Fh
        add al, '0'
        cmp al, '9'
        jbe .d
        add al, 7
.d:     out 0E9h, al
        mov [edi], al
        mov byte [edi+1], 4Fh
        add edi, 2
        pop eax
        loop .l
        mov al, ' '
        out 0E9h, al
        mov [edi], al
        mov byte [edi+1], 4Fh
        add edi, 2
        pop ecx
        ret

; EAX = linear address of the driver (from the patched instruction at pm32_base)
pm_base:
        call .here
.here:  pop eax
        sub eax, .here - pm_base
        sub eax, pm_base
        ret

exc_text        db DRVNAME, ' CORE EXCEPTION (vector, error/EIP, ..., CR2): ', 0

        bits 16

; ---------------------------------------------------------------------------
; INT 2Fh: API, Windows enhanced mode startup/exit
%include "win30x.inc"
win30on           db 0            ; this driver hooks XMS for Windows 3.0 standard mode

int2f:
        cmp byte [cs:win30on], 0
        je .now30
        WIN30_INT2F old2f
.now30: cmp ah, [cs:mplex]
        je .ours
        cmp ax, 1605h
        je .winstart
        cmp ax, 1606h
        je .winexit
        jmp far [cs:old2f]
.ours:
        cmp al, 00h
        jne .n1
        mov al, 0FFh
        mov bx, PLAT_MX_BX
        mov cx, PLAT_MX_CX
        push cs
        pop es
        mov di, cb
        iret
.n1:    cmp al, 01h
        jne .n3
        push ds
        push ebx
        push ecx
        push edx
        push esi
        push edi
        test word [cs:cb+CB_FLAGS], CBF_VXD
        jz .apicore
        mov ax, 1
        call far [cs:cb+CB_VXDENTRY]
        jmp .apiret
.apicore:
        mov ax, es
        movzx eax, ax
        shl eax, 4
        movzx ebx, bx
        add ebx, eax
        mov eax, FN_API
        call callcore
.apiret:
        pop edi
        pop esi
        pop edx
        pop ecx
        pop ebx
        pop ds
        iret
.n3:    cmp al, 03h
        jne .n4
        mov ax, 0FFFFh
        iret
.n4:    cmp al, 08h
        jne .n9
        mov di, event_ring
        jmp short .info
.n9:    cmp al, 09h
        jne .na
        mov di, plat_ext
.info:  push cs
        pop es
        xor ax, ax
        iret
.na:    cmp al, 0Ah
        jne .nb
        ; PLAT.386 may publish its table pointer through this call.
        call ext_set_table
        xor ax, ax
        iret
.nb:    cmp al, 0Bh
        jne .unknown
        ; BX is the low owner word, CX the high word, ESI the address, EDI the length.
        ; INT entry masks interrupts, so only one publisher updates at a time.
        push ecx
        push edx
        push eax
        movzx edx, bx
        shl ecx, 16
        or ecx, edx
        mov edx, [cs:cb+CB_PEER+8]
        test edx, edx
        jz .request
        cmp ecx, edx
        jne .refuse
.request:
        mov eax, esi
        or eax, edi
        jz .publish
        test ecx, ecx
        jz .refuse
        cmp esi, 400h
        jb .refuse
        cmp edi, 16
        jb .refuse
        cmp edi, 8192
        ja .refuse
        mov eax, esi
        add eax, edi
        jc .refuse
        cmp eax, 400000h
        ja .refuse
        test edx, edx
        jz .new_owner
        cmp esi, [cs:cb+CB_PEER+12]
        jne .new_owner
        cmp edi, [cs:cb+CB_PEER+16]
        je .success
.new_owner:
        mov eax, ecx
.publish:
        inc dword [cs:cb+CB_PEER+20]
        mov [cs:cb+CB_PEER+8], eax
        mov [cs:cb+CB_PEER+12], esi
        mov [cs:cb+CB_PEER+16], edi
        inc dword [cs:cb+CB_PEER+20]
.success:
        pop eax
        pop edx
        pop ecx
        xor ax, ax
        iret
.refuse:
        pop eax
        pop edx
        pop ecx
.unknown:
        mov ax, 0FFFFh
        iret

.winstart:
        ; Standard mode keeps both DOS sides running without pause or ring reset.
        test dx, 1
        jnz .chain
        call ext_clear_table            ; invalidate any previous VxD session's pointer
        pushf
        call far [cs:old2f]
        test cx, cx
        jnz .wsret
        cmp byte [cs:core_ok], 1
        jne .wsret
        pushad
        push ds
        push es
        mov eax, FN_SHUTDOWN
        xor ebx, ebx
        call callcore
        mov byte [cs:handover], 1
        pop es
        pop ds
        popad
        test word [cs:cb+CB_OPTS], OPT_NOVXD
        jnz .wsret
        cmp byte [cs:cb+CB_DOSVER+1], 7 ; Windows 95/98 load their Plug and Play VxD themselves
        jae .wsret
        mov [cs:sis_next], bx
        mov [cs:sis_next+2], es
        push cs
        pop es
        mov bx, sis
.wsret: iret
.chain: jmp far [cs:old2f]

.winexit:
        test dx, 1
        jnz .chain
        call ext_clear_table
        cmp byte [cs:handover], 0
        je .chain
        mov byte [cs:handover], 0
        pushad
        push ds
        push es
        mov eax, FN_RESUME
        xor ebx, ebx
        call callcore
        pop es
        pop ds
        popad
        jmp far [cs:old2f]

; ---------------------------------------------------------------------------
; timer: drive the DOS-mode core
int08:
        pushf
        call far [cs:old08]
        call dos_safe
        jc .x
        call chk2f
        call do_poll
.x:
        iret

; The INT 2Fh hook (the API of the driver) must stay reachable. A program that took the
; vector before the driver hooked it (the command shell, when the driver came later with
; DEVLOAD) may put its old value back. Every 64 ticks, when the vector is not this
; driver's: the installation check through the chain, and when nobody answers it, the
; driver hooks INT 2Fh again.
chk2f_cnt       db 0
chk2f:
        cmp byte [cs:handover], 0
        jne .r
        inc byte [cs:chk2f_cnt]
        test byte [cs:chk2f_cnt], 63
        jnz .r
        push ds
        push es
        pusha
        xor ax, ax
        mov ds, ax
        mov ax, cs
        cmp word [2Fh*4], int2f
        jne .probe
        cmp [2Fh*4+2], ax
        je .ok
.probe: mov ah, [cs:mplex]
        xor al, al
        xor bx, bx
        xor cx, cx
        int 2Fh
        cmp al, 0FFh
        jne .re
        cmp bx, PLAT_MX_BX
        jne .re
        cmp cx, PLAT_MX_CX
        je .ok
.re:    cli
        mov ax, [2Fh*4]
        mov [cs:old2f], ax
        mov ax, [2Fh*4+2]
        mov [cs:old2f+2], ax
        mov word [2Fh*4], int2f
        mov [2Fh*4+2], cs
        sti
.ok:    popa
        pop es
        pop ds
.r:     ret

; DOS idle: DOS is waiting for console input and may be interrupted safely
int28:
        pushf
        call far [cs:old28]
        cmp byte [cs:in13], 0
        jne .x
        pushf
        cli
        call do_poll
        popf
.x:     iret

; BIOS disk calls must not be interrupted by a mode switch: count them
int13:
        inc byte [cs:in13]
        pushf
        call far [cs:old13]
        pushf
        dec byte [cs:in13]
        popf
        IRETRES

; INT 19h starts DOS again with the vectors as they are, and the new DOS loads over the
; memory this driver is in: the poll ends, the core stops its I2C controllers, and every
; pointer to a handler of this driver goes back (record 0001, section 5). In a DOS box of
; Windows enhanced mode the machine goes on, and the hardware is Windows': the box's own
; vectors alone.
int19:
        cli
        cmp byte [cs:handover], 0
        jne .vectors
        mov byte [cs:dos_poll], 0
        cmp byte [cs:irq_onstk], 0
        jne .vectors                    ; from inside a poll: the core is busy
        mov [cs:irq_ss], ss
        mov [cs:irq_sp], sp
        push cs
        pop ss
        mov sp, irq_stack_top
        push eax
        push ebx
        mov eax, FN_SHUTDOWN
        xor ebx, ebx
        call callcore
        pop ebx
        pop eax
        cli
        mov ss, [cs:irq_ss]
        mov sp, [cs:irq_sp]
.vectors:
        call rst_unhook
        jmp far [cs:old19]

; Every far pointer to a handler of this driver in DOS's memory gets what that handler
; found: the vectors, and the copies other programs keep of them. MS-DOS's stacks (STACKS=,
; on by default) take INT 08h over after this driver, and DOS's own INT 19h puts back what
; they found. A pointer is one of these only where its segment is CS and its offset a
; handler's entry; a later program's vector stays. Every register kept; IF clear. After
; rdc-usb-dos, src/dos/rdcures.inc, rdcu_rst_unhook.
rst_vecs:       ; the handler's offset, 8000h added so that a row is no pointer itself;
                ; the offset of the vector found
                dw int08 + 8000h, old08
                dw int13 + 8000h, old13
                dw int28 + 8000h, old28
                dw int2f + 8000h, old2f
                dw int19 + 8000h, old19
RST_NVEC        equ ($ - rst_vecs) / 4

rst_unhook:
        cld
        pushad
        push ds
        push es
        push cs
        pop ds
        xor bx, bx
        mov es, bx
        mov bp, [es:0413h]              ; DOS's memory in KB; the BIOS's data lies above
        shl bp, 6
        dec bp                          ; no pointer read or written reaches beyond
        cmp byte [handover], 0
        je .para
        mov bp, 40h
.para:  mov es, bx
        mov di, 15
.byte:  mov ax, cs
        cmp [es:di+2], ax
        jne .next
        mov si, rst_vecs
        mov cx, RST_NVEC
.own:   lodsw
        sub ax, 8000h
        cmp ax, [es:di]
        lodsw
        je .ours
        loop .own
        jmp short .next
.ours:  xchg ax, si
        mov eax, [si]
        cmp eax, [es:di]                ; found itself: left, not for ever
        je .next
        mov [es:di], eax
        jmp .byte
.next:  dec di
        jns .byte
        inc bx
        cmp bx, bp
        jb .para
        pop es
        pop ds
        popad
        ret

; CF clear when the interrupted code may be suspended for a poll: DOS is not inside
; a function (InDOS, critical error) and no BIOS disk call is in progress. DOS calls
; HIMEM and the BIOS from inside its functions; a mode switch in the middle of those
; (A20 handling, block moves, BIOS 32-bit transitions) is not safe.
dos_safe:
        cmp byte [cs:in13], 0
        jne .no
        push ds
        push bx
        lds bx, [cs:indos_ptr]
        cmp word [bx-1], 0
        pop bx
        pop ds
        jne .no
        clc
        ret
.no:    stc
        ret

; poll the core on the private stack; interrupts disabled
do_poll:
        cmp byte [cs:dos_poll], 0
        je .x
        cmp byte [cs:handover], 0
        jne .x
        cmp byte [cs:busy], 0
        jne .x
        test word [cs:cb+CB_FLAGS], CBF_VXD
        jnz .x
        cmp byte [cs:irq_onstk], 0
        jne .x
        mov byte [cs:irq_onstk], 1
        mov [cs:irq_ss], ss
        mov [cs:irq_sp], sp
        push cs
        pop ss
        mov sp, irq_stack_top
        pushad
        push ds
        push es
        mov eax, FN_POLL
        xor ebx, ebx
        call callcore
        pop es
        pop ds
        popad
        mov ss, [cs:irq_ss]
        mov sp, [cs:irq_sp]
        mov byte [cs:irq_onstk], 0
.x:     ret

indos_ptr       dd 0            ; DOS InDOS flag (critical error flag at -1)
in13            db 0            ; nesting of BIOS disk calls
; below init_fits, whose way uses them
rq_ss           dw 0
rq_sp           dw 0
rq_onstk        db 0
                align 4
vstack:         times 64 db 0
vstack_top:
                align 4
rq_stack:       times 1024 db 0
rq_stack_top:
irq_stack:
; FreeDOS's DEVICEHIGH does not hold the file's length to the upper memory block and reads
; it past the block's end, where there may be no memory. INIT asks here, before it reaches
; the part that may be missing: this stack is low in the driver and in use only once INIT
; has hooked an interrupt. The end is the INIT request's; one that is not above the driver
; was not given. As RDCUDOS.SYS does (its init_fits).
        cpu 8086
init_fits:
        push ax
        push cx
        push dx
        mov ax, [es:bx+0Eh]
        mov cl, 4
        shr ax, cl
        add ax, [es:bx+10h]             ; the end, in paragraphs
        jc .yes
        mov dx, cs
        cmp ax, dx
        jbe .yes
        add dx, (initbuf - $$ + 15) / 16
        jc .yes
        cmp ax, dx                      ; the end itself is too near: the last paragraph may
        ja .yes                         ; be FreeDOS's own
        ; There FreeDOS keeps the MCB that leads to its next upper memory block. This file
        ; has overwritten it, and DOS would stop at its next look at the chain: it is ended
        ; there, only where the free MCB before the driver leads to it and it is damaged.
        dec ax
        mov dx, cs
        cmp dx, 0A000h
        jb .say
        push ax
        mov ax, 3000h
        int 21h
        pop ax
        cmp bh, 0FDh
        jne .say
        mov bx, cs
        mov cx, 2                       ; the first driver high lies two paragraphs up
.mcb:   dec bx
        mov es, bx
        mov dx, [es:3]
        add dx, bx
        inc dx
        cmp dx, ax
        jne .next
        cmp byte [es:0], 'M'
        jne .next
        cmp word [es:1], 0
        je .link
.next:  loop .mcb
        jmp short .say
.link:  mov es, ax
        cmp byte [es:0], 'M'
        jne .end
        cmp word [es:1], 8
        jne .end
        cmp word [es:8], 'SC'
        je .say
.end:   mov byte [es:0], 'Z'
        mov word [es:1], 8
        mov word [es:3], 0
        mov word [es:8], 'SC'
        mov word [es:10], 0
.say:   push cs
        pop ds
        mov dx, msg_noroom
        mov ah, 09h
        int 21h
        les bx, [cs:reqptr]
        mov byte [es:bx+0Dh], 0
        mov word [es:bx+0Eh], 0
        mov [es:bx+10h], cs
        mov word [es:bx+3], 810Ch       ; error, done, general failure
        pop dx
        pop cx
        pop ax
        pop es
        pop ds
        ret
.yes:   pop dx
        pop cx
        pop ax
        call is386
        jmp interrupt.asked
; DRAFT
msg_noroom      db DRVNAME, ': not loaded, too little upper memory: use DEVICE= on this line,', 13, 10
                db 'or NOEMS on the line of JEMM386', 13, 10, '$'
        cpu default
                times 1024 - ($ - irq_stack) db 0
irq_stack_top:
irq_ss          dw 0
irq_sp          dw 0
irq_onstk       db 0

resident_end:

; ===========================================================================
; initialization (discarded after INIT)
; ===========================================================================
init_ok         db 0
cmdline         dd 0
coresize        dd 0
imgtotal        dd 0
filesize        dd 0
fhandle         dw 0FFFFh
emb_kb          dw 0
emb_off         dd 0            ; offset of the 4K-aligned window start inside the EMB
vcpi_ok         db 0
pathbuf         times 96 db 0
mod_options     times 256 db 0
mod_path        times 96 db 0
mod_cursor      dd 0
mod_list        dd 0
mod_basename    dd 0
mod_size        dd 0
xmove:
xm_len          dd 0
xm_sh           dw 0
xm_so           dd 0
xm_dh           dw 0
xm_do           dd 0

msg_banner      db BANNER, 13, 10, '$'
msg_no386       db DRVNAME, ': 386 or later required', 13, 10, '$'
msg_notsc       db DRVNAME, ': CPU without CPUID / time stamp counter (Pentium or later required)', 13, 10, '$'
msg_noxms       db DRVNAME, ': XMS driver (HIMEM.SYS) not loaded', 13, 10, '$'
msg_noemb       db DRVNAME, ': cannot allocate extended memory', 13, 10, '$'
msg_nofile      db DRVNAME, ': cannot read $'
msg_mod_nomem   db DRVNAME, ': module window unavailable: $'
msg_mod_nocore  db DRVNAME, ': core has no module loader: $'
msg_mod_large   db DRVNAME, ': module too large: $'
msg_mod_move    db DRVNAME, ': cannot stage module: $'
msg_mod_switch  db DRVNAME, ': cannot enter core for module: $'
msg_badfile     db DRVNAME, ': ', COREFILE, ' is invalid or incompatible', 13, 10, '$'
msg_v86         db DRVNAME, ': V86 mode without VCPI server, core disabled', 13, 10, '$'
msg_nomplex     db DRVNAME, ': no free INT 2Fh multiplex id (C0h-FFh), not installed', 13, 10, '$'
msg_mxdup       db DRVNAME, ': another PLATDRV already loaded, not installed', 13, 10, '$'
msg_crlf        db 13, 10, '$'
msg_vcpi        db DRVNAME, ': entering protected mode through VCPI', 13, 10, '$'
msg_usb         db DRVNAME, ': ', DOSACTIVE, 13, 10, '$'
msg_winusb      db DRVNAME, ': WINUSB.SYS present: pointer, I2C and SMBus parts stand down', 13, 10, '$'
corename        db COREFILE, 0
vxdname         db VXDFILE, 0

; print the '$'-terminated message at CS:DX. /Q: only the error messages (the first one
; turns the quiet mode off, so that its details follow)
print:  cmp byte [cs:quiet], 0
        je .p
        cmp dx, msg_no386
        jb .q
        cmp dx, msg_crlf
        jb .err
.q:     ret
.err:   mov byte [cs:quiet], 0
.p:     push ax
        push ds
        push cs
        pop ds
        mov ah, 09h
        int 21h
        pop ds
        pop ax
        ret
quiet   db 0                            ; /Q


do_init:
        push cs
        pop ds
        mov [rm_seg], cs
        mov [cb+CB_DRVSEG], cs
        ; CB defaults
        mov dword [cb+CB_MAGIC], 42433357h
        mov word [cb+4], WIN_DOS_VERSION
        mov dword [cb+CB_CAPS], PLAT_CAPS_DOS_PREFIX
        mov word [cb+6], 2048
        mov dword [cb+CB_PEER], 52454550h
        mov dword [cb+CB_PEER+4], 00180001h
        mov dword [event_ring+WR_SIGNATURE], WIN_RING_SIGNATURE
        mov word [event_ring+WR_VERSION], WIN_RING_VERSION
        mov word [event_ring+WR_HEADER_SIZE], WIN_RING_HEADER
        mov word [event_ring+WR_ENTRY_SIZE], WIN_RING_ENTRY
        mov word [event_ring+WR_COUNT], WIN_RING_COUNT
        ; take a free INT 2Fh multiplex id: scan the whole range PLAT_MX_FIRST to
        ; PLAT_MX_LAST, remembering the first id no program answers (INT 2Fh with AH the id
        ; and AL 00h leaves AL 00h). A PLATDRV already loaded answers its installation check
        ; with AL FFh, BX 'PL', CX 'AT' on its id; wherever that sits in the range, a second
        ; PLATDRV would start a second core over the same I2C controllers: refuse.
        mov byte [mplex], PLAT_MX_FIRST
        mov byte [mplex_free], 0
.mxscan:
        mov ah, [mplex]
        xor al, al
        xor bx, bx
        xor dx, dx
        push ds
        push es
        xor si, si
        mov ds, si
        int 2Fh
        pop es
        pop ds
        cmp al, 0
        jne .mxbusy
        cmp byte [mplex_free], 0
        jne .mxnext
        mov al, [mplex]
        mov [mplex_free], al
        jmp .mxnext
.mxbusy:
        cmp al, 0FFh
        jne .mxnext
        cmp bx, PLAT_MX_BX
        jne .mxnext
        cmp cx, PLAT_MX_CX
        je .mxdup
.mxnext:
        cmp byte [mplex], PLAT_MX_LAST
        je .mxend
        inc byte [mplex]
        jmp .mxscan
.mxend:
        cmp byte [mplex_free], 0
        je .nomplex
        mov al, [mplex_free]
        mov [mplex], al
        jmp .mxok
.mxdup:
        mov dx, msg_mxdup
        call print
        jmp init_fail
.nomplex:
        mov dx, msg_nomplex
        call print
        jmp init_fail
.mxok:  mov al, [mplex]
        mov [cb+CB_MPLEX], al
        ; coexistence with WINUSB (record 0001 section 6): if WINUSB.SYS answers its install
        ; check, the core leaves I2C disabled (PCI relocation still runs). RDCUDOS.SYS and
        ; RDCUWAPI.COM of rdc-usb-dos give the same answer and own none of these parts
        push ds
        push es
        mov ah, WINUSB_MPLEX
        xor al, al
        xor bx, bx
        xor cx, cx
        xor di, di
        mov es, di
        int 2Fh
        mov si, es
        pop es
        pop ds
        cmp al, 0FFh
        jne .nowinusb
        cmp bx, WINUSB_MX_BX
        jne .nowinusb
        cmp cx, RDCU_WAPI_CX
        je .nowinusb
        push es
        mov es, si
        cmp di, 0FFFEh - CB_DRVSEG      ; no read past the segment's end
        ja .theirs
        cmp dword [es:di], 42433357h    ; the block, as [cb+CB_MAGIC]
        jne .theirs
        mov es, [es:di+CB_DRVSEG]
        cmp dword [es:RDCU_HDR_NAME], RDCU_NAME_LO
        jne .theirs
        cmp word [es:RDCU_HDR_NAME+4], RDCU_NAME_HI
.theirs:
        pop es                          ; the flags stay: ZF set for RDCUDOS.SYS
        je .nowinusb
        or dword [cb+CB_OPTS], OPT_NOI2C
        or word [cb+CB_OPTS2], OPT2_NOTP | OPT2_NOPS2 | OPT2_NOSMB
        mov dx, msg_winusb
        call print
.nowinusb:
        les bx, [reqptr]
        mov eax, [es:bx+12h]
        mov [cmdline], eax
        mov ah, 30h
        int 21h
        xchg al, ah
        mov [cb+CB_DOSVER], ax
        movzx eax, word [rm_seg]
        shl eax, 4
        mov [drv_lin], eax
        mov [pm32_base+1], eax          ; mov ebp, imm32 in pm32
        add eax, cb
        mov [cb+CB_CBLIN], eax
        add eax, event_ring - cb
        mov [p_ring_lin], eax

        call parse_cmdline
        mov eax, [drv_lin]
        add eax, optline
        mov [p_optline], eax            ; the core parses the option tail (hostopt.c)
        mov dx, msg_banner
        call print

        ; CPUID / TSC
        pushfd
        pop eax
        mov ecx, eax
        xor eax, 200000h
        push eax
        popfd
        pushfd
        pop eax
        push ecx
        popfd
        xor eax, ecx
        test eax, 200000h
        jz .probe                       ; no CPUID (Vortex86 DX / MX): try the TSC itself
        mov eax, 1
        cpuid
        test dl, 10h
        jnz .tscok
.probe: call tsc_probe                  ; CPUs that have a TSC without CPUID or its flag (Vortex86)
        jnc .tscok
.notsc: mov dx, msg_notsc
        call print
        jmp init_fail
.tscok:
        ; XMS
        mov ax, 4300h
        int 2Fh
        cmp al, 80h
        je .xms
        mov dx, msg_noxms
        call print
        jmp init_fail
.xms:   mov ax, 4310h
        int 2Fh
        mov [xmsentry], bx
        mov [xmsentry+2], es
        ; Windows 3.0 standard mode fix, once (WIN30FIX.COM or another WIN driver may have it)
        push es
        mov ax, 0D6FFh
        int 2Fh
        pop es
        cmp ax, 0FFFFh
        je .win30have
        mov byte [win30on], 1
        mov ax, [xmsentry]
        mov [win30xms], ax
        mov ax, [xmsentry+2]
        mov [win30xms+2], ax
.win30have:
        push cs
        pop es

        ; V86 mode needs VCPI
        smsw ax
        test al, 1
        jz .realmode
        call vcpi_detect
        jnc .vcpiok
        mov dx, msg_v86
        call print
        jmp init_fail
.vcpiok:
        mov byte [vcpi_ok], 1
        test word [cb+CB_OPTS], OPT_VERBOSE
        jz .realmode
        mov dx, msg_vcpi
        call print
.realmode:
        call load_core
        jc init_fail
        call setup_pm
        jc init_fail
        mov byte [core_ok], 1
        or word [cb+CB_FLAGS], CBF_DOSCORE

        ; core_init(params). INIT_AGAIN: the core is timing a second of the real-time
        ; clock. It is called again with the seconds the BIOS gives now, interrupts on
        ; between the calls
.coreinit:
        mov eax, FN_INIT
        mov ebx, [drv_lin]
        add ebx, params
        call callcore
        cmp eax, INIT_AGAIN
        jne .coredone
        mov ah, 02h
        clc                             ; some BIOSes leave the carry as it was
        int 1Ah
        mov eax, CPF_AGAIN              ; keeps the carry
        jc .noclock
        mov ah, dh                      ; CPF_SECOND
        jmp .setflags
.noclock:
        or al, CPF_NOCLOCK
.setflags:
        mov [p_flags], eax
        jmp .coreinit
.coredone:
        test eax, eax
        jnz .skip_modules
        call load_modules
.skip_modules:

        ; the DOS core runs (polled from INT 08h and 28h); /NOI2C disables its I2C controllers
        mov byte [dos_poll], 1
        push es
        push bx
        mov ah, 34h                     ; InDOS flag address
        int 21h
        mov [indos_ptr], bx
        mov [indos_ptr+2], es
        pop bx
        pop es
        mov dx, msg_usb
        call print
        mov al, 08h
        mov di, old08
        mov dx, int08
        call hook
        mov al, 13h
        mov di, old13
        mov dx, int13
        call hook
        mov al, 28h
        mov di, old28
        mov dx, int28
        call hook
        call ext_load

        mov al, 2Fh
        mov di, old2f
        mov dx, int2f
        call hook
        mov al, 19h
        mov di, old19
        mov dx, int19
        call hook

        ; SIS for Windows enhanced mode
        mov word [sis_path], cb+CB_VXDPATH
        mov [sis_path+2], cs
        mov word [sis_ref], cb
        mov [sis_ref+2], cs

        les bx, [reqptr]
        mov word [es:bx+0Eh], resident_end
        mov word [es:bx+10h], cs
        mov word [es:bx+3], 0100h
        jmp init_ret

init_fail:
        les bx, [reqptr]
        mov byte [es:bx+0Dh], 0
        mov word [es:bx+0Eh], 0
        mov [es:bx+10h], cs
        mov word [es:bx+3], 810Ch
init_ret:
        popad
        pop es
        pop ds
        ret

; core_init parameters (struct core_params)
params:
p_pool_lin      dd 0
p_pool_phys     dd 0
p_pool_size     dd 0
p_cb_lin        dd 0
p_mode          dd 1
p_flags         dd CPF_AGAIN
p_ring_lin      dd 0            ; core_params.reserved[0]
p_mod_base      dd 0            ; core_params.reserved[1]
p_optline       dd 0            ; core_params.options_lin

; AL = vector, DI = old vector slot, DX = new handler
hook:
        push es
        push bx
        push ax
        mov ah, 35h
        int 21h
        mov [di], bx
        mov [di+2], es
        pop ax
        push ax
        mov ah, 25h
        int 21h
        pop ax
        pop bx
        pop es
        ret

; ---------------------------------------------------------------------------
parse_cmdline:
        push es
        les si, [cmdline]
        ; copy the driver path to pathbuf
        xor di, di
.p:     mov al, [es:si]
        cmp al, ' '
        jbe .pe
        cmp al, '/'
        je .pe
        mov [pathbuf+di], al
        inc si
        inc di
        cmp di, 80
        jb .p
.pe:    mov byte [pathbuf+di], 0
        ; Keep the core's option buffer and a longer tail for the init-only module list.
        push si
        xor bx, bx
.oc:    mov al, [es:si]
        cmp al, 13
        je .ocd
        cmp al, 10
        je .ocd
        test al, al
        jz .ocd
        cmp al, 'a'
        jb .oc1
        cmp al, 'z'
        ja .oc1
        sub al, 20h
.oc1:   mov [mod_options+bx], al
        cmp bx, 95
        jae .ocnext
        mov [optline+bx], al
.ocnext:
        inc si
        inc bx
        cmp bx, 254
        jb .oc
        ; Mark a truncated module name invalid rather than loading its prefix.
        mov byte [mod_options+bx], '?'
        inc bx
.ocd:   mov byte [mod_options+bx], 0
        cmp bx, 95
        jae .ocdone
        mov byte [optline+bx], 0
.ocdone:
        ; Match hostopt_parse on the same upper-cased, NUL-terminated optline.
        ; Slash and hyphen are optional prefixes. Space, tab and comma delimit
        ; tokens, which hostopt_parse reads in chunks of at most 23 bytes.
        mov si, optline
.nokbc_next:
        mov al, [si]
        test al, al
        jz .nokbc_done
        cmp al, ' '
        je .nokbc_skip
        cmp al, 9
        je .nokbc_skip
        cmp al, ','
        je .nokbc_skip
        cmp al, '/'
        je .nokbc_prefix
        cmp al, '-'
        jne .nokbc_start
.nokbc_prefix:
        inc si
.nokbc_start:
        mov bx, si
        xor cx, cx
.nokbc_byte:
        mov al, [si]
        test al, al
        jz .nokbc_match
        cmp al, ' '
        je .nokbc_match
        cmp al, 9
        je .nokbc_match
        cmp al, ','
        je .nokbc_match
        inc si
        inc cx
        cmp cx, 23
        jb .nokbc_byte
.nokbc_match:
        cmp cx, 5
        jb .nokbc_next
        cmp dword [bx], 'NOKB'
        jne .nokbc_next
        cmp byte [bx+4], 'C'
        jne .nokbc_next
        cmp cx, 5
        je .nokbc_set
        cmp byte [bx+5], ':'
        jne .nokbc_next
.nokbc_set:
        or word [cb+CB_OPTS], OPT_NOKBC
        jmp .nokbc_done
.nokbc_skip:
        inc si
        jmp .nokbc_next
.nokbc_done:
        pop si
        ; options of the driver itself
.o:     mov al, [es:si]
        cmp al, 13
        je .done
        cmp al, 10
        je .done
        test al, al
        jz .done
        cmp al, '/'
        je .opt
        cmp al, '-'
        je .opt
        inc si
        jmp .o
.opt:   inc si
        ; token -> tok (upper case)
        xor di, di
.tk:    mov al, [es:si]
        cmp al, ' '
        jbe .te
        cmp al, '/'
        je .te
        cmp al, 'a'
        jb .tu
        cmp al, 'z'
        ja .tu
        sub al, 20h
.tu:    cmp di, 31
        jae .tn
        mov [tok+di], al
        inc di
.tn:    inc si
        jmp .tk
.te:    mov byte [tok+di], 0
        cmp word [tok], 'Q'             ; /Q: quiet, only errors on the screen
        jne .nq
        mov byte [quiet], 1
        or byte [cb+CB_FLAGS+2], CBF_QUIET >> 16
        jmp .o
.nq:    cmp dword [tok], 'NOVX'         ; /NOVXD: do not auto-load PLAT.386
        jne .nv
        cmp byte [tok+4], 'D'
        jne .nv
        or word [cb+CB_OPTS], OPT_NOVXD
        jmp .o
.nv:    cmp word [tok], 'V'             ; /V: verbose
        jne .o
        or word [cb+CB_OPTS], OPT_VERBOSE
        jmp .o
.done:
        ; directory part of the path
        mov di, 0
        mov bx, 0
.d:     mov al, [pathbuf+di]
        test al, al
        jz .de
        cmp al, '\'
        jne .dn
        lea bx, [di+1]
.dn:    inc di
        jmp .d
.de:    ; core path in pathbuf, vxd path in CB
        push cs
        pop es
        mov si, corename
        lea di, [pathbuf+bx]
        push bx
.c1:    lodsb
        stosb
        test al, al
        jnz .c1
        pop bx
        mov cx, bx
        mov si, pathbuf
        mov di, cb+CB_VXDPATH
        rep movsb
        mov si, vxdname
.c2:    lodsb
        stosb
        test al, al
        jnz .c2
        pop es
        ret

tok     times 32 db 0

; ---------------------------------------------------------------------------
vcpi_detect:
        ; INT 67h must be installed
        push es
        xor ax, ax
        mov es, ax
        mov ax, [es:67h*4+2]
        pop es
        test ax, ax
        jz .no
        mov ax, 0DE00h
        mov bx, 5733h                   ; WINAUDIO's V86 monitor: a WINDRV driver asks
        int 67h
        test ah, ah
        jnz .no
        clc
        ret
.no:    stc
        ret

; XMS allocation (like function 09h: DX = KB -> AX = 1, DX = handle), above 16 MB when
; there is room there: Windows 3.x standard mode (and other 286 DOS extenders) can use only
; the extended memory below 16 MB, which the drivers should not take. The XMS driver gives
; the lowest free block that fits: a block filling the free memory below 16 MB, allocated
; first and freed after, pushes ours above it.
xah_kb          dw 0
xah_fill        dw 0
xms_alloc_high:
        push bx
        push cx
        mov [xah_kb], dx
        mov word [xah_fill], 0
        mov ah, 09h                     ; where would it go?
        call far [xmsentry]
        cmp ax, 1
        jne .plain
        push dx
        mov ah, 0Ch
        call far [xmsentry]
        pop cx                          ; CX = handle
        cmp ax, 1
        jne .keep
        push dx
        push bx
        mov dx, cx
        mov ah, 0Dh
        call far [xmsentry]
        pop bx
        pop dx                          ; DX:BX = physical address
        cmp dx, 0100h
        jae .keep                       ; above 16 MB already
        ; KB from there to 16 MB
        mov ax, 0100h
        sub ax, dx
        shl ax, 6                       ; 64 KB units -> KB
        shr bx, 10
        sub ax, bx
        mov [xah_fill], ax
        mov dx, cx
        mov ah, 0Ah
        call far [xmsentry]
        mov dx, [xah_fill]
        mov ah, 09h
        call far [xmsentry]
        cmp ax, 1
        jne .plain0
        mov [xah_fill], dx
        mov dx, [xah_kb]
        mov ah, 09h
        call far [xmsentry]
        push ax
        push dx
        mov dx, [xah_fill]              ; the filler goes again
        mov ah, 0Ah
        call far [xmsentry]
        pop dx
        pop ax
        cmp ax, 1
        je .ret
.plain0:
        mov word [xah_fill], 0
.plain: mov dx, [xah_kb]
        mov ah, 09h
        call far [xmsentry]
        jmp .ret
.keep:  mov dx, cx
        mov ax, 1
.ret:   pop cx
        pop bx
        ret

; XMS move of xm_len bytes from conventional ESI(seg:off) to EMB offset EDI
xms_to_emb:
        mov [xm_len], ecx
        mov word [xm_sh], 0
        mov [xm_so], esi
        mov ax, [emb_handle]
        mov [xm_dh], ax
        mov [xm_do], edi
        mov si, xmove
        mov ah, 0Bh
        call far [xmsentry]
        cmp ax, 1
        jne .e
        clc
        ret
.e:     stc
        ret

; The init buffer: the memory after the driver's image while INIT runs (file pieces, page
; tables). DOS 5 and later say where the memory given to the driver ends (INIT request,
; offset 0Eh): an upper memory block of DEVICEHIGH may end only a little after the image,
; and writing past it destroyed what follows (a crash at the start with JEMM386's small
; UMBs). Use the 4 KB buffer inside the image in that case.
ibuf            dw initbuf
ichunk          dw 4000h
init_room:
        push es
        push bx
        les bx, [reqptr]
        movzx eax, word [es:bx+10h]     ; end of the memory for the driver
        shl eax, 4
        movzx edx, word [es:bx+0Eh]
        add eax, edx
        pop bx
        pop es
        movzx edx, word [rm_seg]
        shl edx, 4
        add edx, initbuf
        cmp eax, edx
        jbe .x                          ; not given (DOS 4, DEVLOAD): the memory is there
        sub eax, edx
        cmp eax, 4000h + 16
        jae .x
        mov word [ibuf], smallbuf
        mov word [ichunk], 1000h
.x:     ret

; clear the init buffer (BX = bytes)
clrbuf:
        push es
        push cs
        pop es
        mov di, [ibuf]
        mov cx, bx
        xor al, al
        rep stosb
        pop es
        ret

; buffer far pointer for XMS moves
bufptr: mov esi, cs
        shl esi, 16
        mov si, [ibuf]
        ret

CORE_POOL       equ 1536 * 1024

load_core:
        call init_room
        mov dx, pathbuf
        mov ax, 3D00h
        int 21h
        jnc .opened
        call psp_path
        jc .nofile
        mov dx, pathbuf
        mov ax, 3D00h
        int 21h
        jc .nofile
.opened:
        mov [fhandle], ax
        mov bx, ax
        mov ah, 3Fh
        mov cx, 76 + 8 * PLAT_I2C_SUFFIX_PUBLISHED
        mov dx, [ibuf]
        int 21h
        jc .nofile
        cmp ax, 76
        jb .bad
        mov bx, [ibuf]
        cmp dword [bx], 49433357h               ; 'W3CI'
        jne .bad
        cmp dword [bx+4], 80004000h
        jne .bad
        cmp dword [bx+72], WIN_DOS_VERSION
        jne .bad
        cmp dword [bx+64], MOD_SIGNATURE
        jne .header
        mov edx, [bx+68]
        cmp edx, 80004000h + 76
        jb .header
        cmp edx, [bx+8]
        jae .header
        mov [corefn+FN_LOADMOD*4], edx
.header:
%if PLAT_I2C_SUFFIX_PUBLISHED
        cmp ax, 84
        jb .size
        cmp dword [bx+76], PLAT_CORE_CAP_SIG
        jne .size
        mov eax, [bx+80]
%if PLAT_ACPI_IDS_PUBLISHED
        test al, PLAT_CAP_I2C_SUFFIX
        jz .size
        and eax, PLAT_CAP_I2C_SUFFIX | PLAT_CAP_ACPI_IDS
%else
        and eax, PLAT_SUFFIX_CAP
%endif
        or [cb+CB_CAPS], eax
%endif
.size:
        mov eax, [bx+8]
        sub eax, 80004000h
        mov [filesize], eax
        mov eax, [bx+12]
        sub eax, 80004000h
        mov [imgtotal], eax
        mov eax, [bx+44]
        mov [core_stack], eax
        ; core entry points and stack
        lea si, [bx+16]                 ; +16..+40: functions 0-6
        mov di, corefn
        mov cx, 7
.cf:    mov eax, [si]
        mov [di], eax
        add si, 4
        add di, 4
        loop .cf
        mov si, [ibuf]
        add si, 48                      ; +48..+60: functions 7-10 (+44 is the stack)
        mov cx, 4
.cf2:   mov eax, [si]
        mov [di], eax
        add si, 4
        add di, 4
        loop .cf2
        ; EMB: tables (16K) + image + pool + 4K alignment slack
        mov eax, [imgtotal]
        add eax, 4000h + 0FFFh
        and eax, 0FFFFF000h
        mov [coresize], eax
        add eax, CORE_POOL + 4096
        shr eax, 10
        mov [emb_kb], ax
        ; Append backing for the module and staging pages only if named.
        cmp dword [corefn+FN_LOADMOD*4], 0
        je .plain
        cmp dword [coresize], MOD_BASE - 80000000h - CORE_POOL
        ja .plain
        mov esi, mod_options
        mov edi, mod_path
        xor edx, edx
        call mod_next
        test eax, eax
        jz .plain
        mov dx, [emb_kb]
        add dx, MOD_BACKING / 1024
        call xms_alloc_high
        cmp ax, 1
        jne .plain
        mov dword [p_mod_base], MOD_BASE
        jmp .lock
.plain: mov dx, [emb_kb]
        call xms_alloc_high
        cmp ax, 1
        jne .noemb
.lock:
        mov [emb_handle], dx
        mov ah, 0Ch
        call far [xmsentry]
        cmp ax, 1
        je .locked
        cmp dword [p_mod_base], 0
        je .noemb
        mov dx, [emb_handle]
        mov ah, 0Ah
        call far [xmsentry]
        mov dword [p_mod_base], 0
        jmp .plain
.locked:
        mov [emb_phys], bx
        mov [emb_phys+2], dx
        mov eax, [emb_phys]
        add eax, 0FFFh
        and eax, 0FFFFF000h
        mov [pd_phys], eax
        sub eax, [emb_phys]
        mov [emb_off], eax
        ; image: rewind and copy the file in 16K chunks to EMB offset 4000h
        mov bx, [fhandle]
        mov ax, 4200h
        xor cx, cx
        xor dx, dx
        int 21h
        mov edi, [emb_off]
        add edi, 4000h
.rd:    mov bx, [fhandle]
        mov ah, 3Fh
        mov cx, [ichunk]
        mov dx, [ibuf]
        int 21h
        jc .nofile
        test ax, ax
        jz .eof
        movzx ecx, ax
        inc ecx
        and ecx, 0FFFFFFFEh
        push edi
        push ecx
        call bufptr
        call xms_to_emb
        pop ecx
        pop edi
        jc .noemb
        add edi, ecx
        jmp .rd
.eof:   call close_core
        ; zero bss and stack
        mov bx, [ichunk]
        call clrbuf
        mov edi, [emb_off]
        add edi, 4000h
        add edi, [filesize]
        and edi, 0FFFFFFFEh
        mov edx, [emb_off]
        add edx, 4000h
        add edx, [imgtotal]
.z:     cmp edi, edx
        jae .zd
        mov ecx, edx
        sub ecx, edi
        movzx eax, word [ichunk]
        cmp ecx, eax
        jbe .zl
        mov ecx, eax
.zl:    inc ecx
        and ecx, 0FFFFFFFEh
        push edi
        push edx
        push ecx
        call bufptr
        call xms_to_emb
        pop ecx
        pop edx
        pop edi
        add edi, ecx
        jmp .z
.zd:    mov eax, [pd_phys]
        mov [cb+CB_COREPHYS], eax
        mov eax, [coresize]
        mov [cb+CB_CORESIZE], eax
        ; pool parameters (core window linear / physical)
        mov eax, [coresize]
        add eax, 80000000h
        mov [p_pool_lin], eax
        mov eax, [pd_phys]
        add eax, [coresize]
        mov [p_pool_phys], eax
        mov dword [p_pool_size], CORE_POOL
        mov eax, [cb+CB_CBLIN]
        mov [p_cb_lin], eax
        clc
        ret
.nofile:
        call close_core
        mov dx, msg_nofile
        call print
        mov si, pathbuf
        call printz
        mov dx, msg_crlf
        call print
        stc
        ret
.bad:   call close_core
        mov dx, msg_badfile
        call print
        stc
        ret
.noemb: call close_core
        mov dx, msg_noemb
        call print
        stc
        ret

; The path used to open the core also locates the module files. DOS I/O and
; XMS copies take place in real mode before the polling hooks are installed.
load_modules:
        mov si, pathbuf
        mov di, mod_path
        mov bx, di
.dir:   mov al, [si]
        inc si
        test al, al
        jz .start
        mov [di], al
        inc di
        cmp al, 5Ch                     ; backslash
        je .dir_end
        cmp al, ':'
        jne .dir
.dir_end:
        mov bx, di
        jmp .dir
.start: movzx ebx, bx
        mov [mod_basename], ebx
        mov esi, mod_options
        xor edx, edx
.next:  mov edi, [mod_basename]
        call mod_next
        test eax, eax
        jz .done
        mov [mod_cursor], esi
        mov [mod_list], edx
        cmp dword [corefn+FN_LOADMOD*4], 0
        je .nocore
        cmp dword [p_mod_base], 0
        je .nomem
        call stage_module
        jc .error
        mov eax, FN_LOADMOD
        mov ebx, [mod_size]
        call callcore
        cmp eax, -1                     ; the core logs format and init refusals
        jne .continue
        mov dx, msg_mod_switch
        jmp .error
.nocore:
        mov dx, msg_mod_nocore
        jmp .error
.nomem: mov dx, msg_mod_nomem
.error: call print
        mov si, mod_path
        call printz
        mov dx, msg_crlf
        call print
.continue:
        mov esi, [mod_cursor]
        mov edx, [mod_list]
        jmp .next
.done:  ret

; CF set: DX is the message prefix. No file handle survives this call.
stage_module:
        mov dx, mod_path
        mov ax, 3D00h
        int 21h
        jc .io
        mov [fhandle], ax
        mov bx, ax
        mov ax, 4202h
        xor cx, cx
        xor dx, dx
        int 21h
        jc .io
        movzx eax, ax
        movzx edx, dx
        shl edx, 16
        or eax, edx
        cmp eax, MOD_BYTES
        ja .large
        mov [mod_size], eax
        mov ax, 4200h
        xor cx, cx
        xor dx, dx
        mov bx, [fhandle]
        int 21h
        jc .io
        mov edi, [emb_off]
        add edi, [coresize]
        add edi, CORE_POOL + MOD_BYTES
        mov ebp, [mod_size]
.read:  test ebp, ebp
        jz .close
        movzx ecx, word [ichunk]
        cmp ecx, ebp
        jbe .chunk
        mov ecx, ebp
.chunk: mov bx, [fhandle]
        mov ah, 3Fh
        mov dx, [ibuf]
        push cx
        int 21h
        pop cx
        jc .io
        cmp ax, cx
        jne .io
        sub ebp, ecx
        ; XMS moves even byte counts. Pad only an odd final chunk.
        test cl, 1
        jz .move
        mov bx, [ibuf]
        add bx, cx
        mov byte [bx], 0
        inc ecx
.move:  push ebp
        push edi
        push ecx
        call bufptr
        call xms_to_emb
        pop ecx
        pop edi
        pop ebp
        jc .move_failed
        add edi, ecx
        jmp .read
.close: call close_core
        clc
        ret
.io:    mov dx, msg_nofile
        jmp .fail
.large: mov dx, msg_mod_large
        jmp .fail
.move_failed:
        mov dx, msg_mod_move
.fail:  push dx
        call close_core
        pop dx
        stc
        ret

%include "modopts.inc"

; DEVLOAD and other loaders may give the driver name without its directory: look for the
; driver's path in the command tail of the running program (PSP:81h) and put the core file
; name next to it. CF clear: pathbuf holds the new path.
drvname         db DRVNAME, 0
psp_path:
        pushad
        push es
        mov ah, 62h
        int 21h
        mov es, bx
        movzx cx, byte [es:80h]
        cmp cx, 7Eh
        ja .fail
        mov si, 81h
        add cx, si                      ; end of the tail
.tok:   cmp si, cx
        jae .fail
        cmp byte [es:si], ' '
        ja .t0
        inc si
        jmp .tok
.t0:    mov bx, si                      ; token start
        mov dx, si                      ; name start (after the last '\' or ':')
.t1:    cmp si, cx
        jae .t2
        mov al, [es:si]
        cmp al, ' '
        jbe .t2
        inc si
        cmp al, '\'
        je .tn
        cmp al, ':'
        jne .t1
.tn:    mov dx, si
        jmp .t1
.t2:    cmp dx, bx                      ; a directory part is needed
        je .tok
        push si
        mov si, dx
        mov di, drvname
.cmp:   mov al, [cs:di]
        test al, al
        jz .match
        mov ah, [es:si]
        cmp ah, 'a'
        jb .up
        cmp ah, 'z'
        ja .up
        sub ah, 20h
.up:    cmp ah, al
        jne .no
        inc si
        inc di
        jmp .cmp
.no:    pop si
        jmp .tok
.match: pop si
        mov si, bx                      ; directory part to pathbuf
        xor di, di
.cp:    cmp si, dx
        jae .cpe
        cmp di, 80
        jae .fail
        mov al, [es:si]
        mov [pathbuf+di], al
        inc si
        inc di
        jmp .cp
.cpe:   mov si, corename
.cn:    mov al, [cs:si]
        mov [pathbuf+di], al
        inc si
        inc di
        test al, al
        jnz .cn
        pop es
        popad
        clc
        ret
.fail:  pop es
        popad
        stc
        ret

; RDTSC works on this CPU (some x86 SoCs, e.g. Vortex86, have a time stamp counter but do
; not report it in CPUID): CF clear when it runs and counts. An invalid opcode exception is
; caught through INT 06h (V86 monitors reflect it there).
tsc_ud          db 0
tsc_old06       dd 0
tsc_trap:
        push bp
        mov bp, sp
        add word [bp+2], 2              ; skip RDTSC
        mov byte [cs:tsc_ud], 1
        pop bp
        iret
tsc_probe:
        pushad
        push es
        xor ax, ax
        mov es, ax
        cli
        mov eax, [es:6*4]
        mov [tsc_old06], eax
        mov word [es:6*4], tsc_trap
        mov [es:6*4+2], cs
        sti
        mov byte [tsc_ud], 0
        xor eax, eax
        rdtsc
        mov ebx, eax
        mov cx, 1000
.dl:    in al, 80h
        loop .dl
        xor eax, eax
        rdtsc
        cli
        mov edx, [tsc_old06]
        mov [es:6*4], edx
        sti
        pop es
        cmp byte [tsc_ud], 0
        jne .no
        cmp eax, ebx
        je .no
        popad
        clc
        ret
.no:    popad
        stc
        ret

; close the core file if it is open (a TSR must not keep handles of its own)
close_core:
        cmp word [fhandle], 0FFFFh
        je .r
        push ax
        push bx
        mov bx, [fhandle]
        mov ah, 3Eh
        int 21h
        mov word [fhandle], 0FFFFh
        pop bx
        pop ax
.r:     ret

; print the zero-terminated string at CS:SI
printz: push ax
        push dx
        push si
.l:     mov dl, [cs:si]
        test dl, dl
        jz .e
        mov ah, 02h
        int 21h
        inc si
        jmp .l
.e:     pop si
        pop dx
        pop ax
        ret

; build descriptors, IDT, page tables and the VCPI switch structure
; set_desc: BX = selector, EAX = base, ECX = limit (20 bit), DL = access, DH = flags (G/D in bits 7/6)
set_desc:
        mov [gdt+bx], cx
        mov [gdt+bx+2], ax
        shr eax, 16
        mov [gdt+bx+4], al
        mov [gdt+bx+5], dl
        shr ecx, 16
        and cl, 0Fh
        or cl, dh
        mov [gdt+bx+6], cl
        mov [gdt+bx+7], ah
        ret

setup_pm:
        mov bx, SEL_CODE32
        xor eax, eax
        mov ecx, 0FFFFFh
        mov dx, 0C09Ah
        call set_desc
        mov bx, SEL_DATA32
        xor eax, eax
        mov ecx, 0FFFFFh
        mov dx, 0C092h
        call set_desc
        mov bx, SEL_CODE16
        mov eax, [drv_lin]
        mov ecx, 0FFFFh
        mov dx, 009Ah
        call set_desc
        mov bx, SEL_DATA16
        mov eax, [drv_lin]
        mov ecx, 0FFFFFh
        mov dx, 8092h
        call set_desc
        mov bx, SEL_TSS
        mov eax, [drv_lin]
        add eax, tss
        mov ecx, 67h
        mov dx, 0089h
        call set_desc
        ; gdtr / idtr / far pointers
        mov eax, [drv_lin]
        add eax, gdt
        mov [gdtr+2], eax
        mov eax, [drv_lin]
        add eax, pm_idt
        mov [pm_idtr+2], eax
        mov eax, [drv_lin]
        add eax, pm32
        mov [pm_target], eax
        mov [vsw_eip], eax
        mov eax, [drv_lin]
        add eax, gdtr
        mov [vsw_gdtr], eax
        mov eax, [drv_lin]
        add eax, pm_idtr
        mov [vsw_idtr], eax
        mov eax, [drv_lin]
        add eax, vcpi_sw
        mov [vcpi_sw_lin], eax
        mov eax, [pd_phys]
        mov [vsw_cr3], eax
        ; exception gates
        mov cx, 0
.g:     mov bx, cx
        shl bx, 3
        mov si, cx
        imul si, si, exc1 - exc0
        add si, exc0
        movzx eax, si
        add eax, [drv_lin]
        mov [pm_idt+bx], ax
        mov word [pm_idt+bx+2], SEL_CODE32
        mov word [pm_idt+bx+4], 8E00h
        shr eax, 16
        mov [pm_idt+bx+6], ax
        inc cx
        cmp cx, 32
        jb .g

        ; page table 0: identity (real mode) or the VCPI server's first table
        mov bx, 4096
        call clrbuf
        cmp byte [vcpi_ok], 0
        je .ident
        push es
        push cs
        pop es
        mov di, [ibuf]
        mov si, gdt+SEL_VCPI
        mov ax, 0DE01h
        int 67h
        pop es
        test ah, ah
        jnz .fail
        mov [vcpi_pmentry], ebx
        or word [cb+CB_FLAGS], CBF_VCPI
        ; the HMA (100000h-10FFFFh) as it is: a server emulating A20 by paging may have it
        ; wrapped to 0-FFFFh at this moment, and DOS=HIGH keeps its buffers there
        mov di, [ibuf]
        add di, 256*4
        mov eax, 100000h
        mov cx, 16
.hma:   mov edx, [di]
        and edx, 0FFFh
        or edx, eax
        or edx, 7
        mov [di], edx
        add eax, 1000h
        add di, 4
        loop .hma
        jmp .pt0
.ident: xor eax, eax
        mov di, [ibuf]
        mov cx, 1024
.i:     mov edx, eax
        or edx, 7
        mov [di], edx
        add eax, 1000h
        add di, 4
        loop .i
.pt0:   mov edi, [emb_off]
        add edi, 1000h
        mov ecx, 4096
        call bufptr
        call xms_to_emb
        jc .fail
        ; core window page table: 80000000h -> EMB
        mov bx, 4096
        call clrbuf
        mov eax, [pd_phys]
        mov di, [ibuf]
        mov edx, [coresize]
        add edx, CORE_POOL
        shr edx, 12
        cmp edx, 1024
        jbe .wl
        mov edx, 1024
.wl:    mov cx, dx
.w:     mov ebx, eax
        or ebx, 3
        mov [di], ebx
        add eax, 1000h
        add di, 4
        loop .w
        cmp dword [p_mod_base], 0
        je .window_done
        ; Backing follows the pool physically, with a fixed linear link window.
        mov di, [ibuf]
        add di, (MOD_BASE - 80000000h) / 4096 * 4
        mov cx, MOD_BACKING / 4096
.mod_pages:
        mov ebx, eax
        or ebx, 3
        mov [di], ebx
        add eax, 1000h
        add di, 4
        loop .mod_pages
.window_done:
        mov edi, [emb_off]
        add edi, 2000h
        mov ecx, 4096
        call bufptr
        call xms_to_emb
        jc .fail
        ; MMIO page table: empty
        mov bx, 4096
        call clrbuf
        mov edi, [emb_off]
        add edi, 3000h
        mov ecx, 4096
        call bufptr
        call xms_to_emb
        jc .fail
        ; page directory
        mov bx, [ibuf]
        mov eax, [pd_phys]
        add eax, 1007h
        mov [bx], eax
        mov eax, [pd_phys]
        add eax, 2003h
        mov [bx+512*4], eax
        mov eax, [pd_phys]
        add eax, 3003h
        mov [bx+768*4], eax
        mov edi, [emb_off]
        mov ecx, 4096
        call bufptr
        call xms_to_emb
        jc .fail
        clc
        ret
.fail:  mov dx, msg_noemb
        call print
        stc
        ret

        align 16
smallbuf:       times 4096 db 0
initbuf:
