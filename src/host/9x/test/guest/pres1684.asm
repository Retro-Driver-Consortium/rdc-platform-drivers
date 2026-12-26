; Test-only DOS box probe for VxD API discovery.
        bits 16
        org 100h
%include "platid.inc"

PRES3X_ID equ 6D4Eh             ; TEST-ONLY id from pres3x.asm

        push cs
        pop ds
        xor cx, cx
        mov dx, log_name
        mov ah, 3Ch            ; create or truncate the log
        int 21h
        jc .probe
        mov [log_handle], ax
.probe:
        mov bx, PRES3X_ID
        call Probe
        mov bx, PLAT_VXD_ID
        call Probe
        mov bx, [log_handle]
        cmp bx, -1
        je .exit
        mov ah, 3Eh
        int 21h
        jc .exit
        xor ax, ax             ; flush DOS disk buffers before reporting completion
        int 21h
        mov si, done
        cld
.report:
        lodsb
        test al, al
        jz .exit
        out 0E9h, al
        jmp .report
.exit:
        mov ax, 4C00h
        int 21h

; BX = VxD id. Clear ES:DI before each lookup and print one line.
Probe:
        xor ax, ax
        mov es, ax
        xor di, di
        push ds
        mov ax, 1684h
        int 2Fh
        pop ds
        mov ax, es
        mov dx, no_entry
        test ax, ax
        jnz .format
        test di, di
        jz .print
.format:
        mov si, segment_hex
        call Hex16
        mov ax, di
        mov si, offset_hex
        call Hex16
        mov dx, entry
.print:
        push dx
        mov ah, 09h
        int 21h
        pop dx

        mov bx, [log_handle]
        cmp bx, -1
        je .return
        ; Count the printed bytes, including CRLF and excluding the DOS '$'.
        mov si, dx
        xor cx, cx
.length:
        cmp byte [si], '$'
        je .write
        inc si
        inc cx
        jmp .length
.write:
        mov ah, 40h
        int 21h
.return:
        ret

; Convert AX into four uppercase hexadecimal digits at DS:SI.
Hex16:
        mov dx, ax
        mov cx, 4
.next:
        rol dx, 4
        mov bx, dx
        and bx, 0Fh
        mov al, [digits+bx]
        mov [si], al
        inc si
        loop .next
        ret

digits      db '0123456789ABCDEF'
no_entry    db 'pres1684: no entry', 13, 10, '$'
entry       db 'pres1684: es:di='
segment_hex db '0000:'
offset_hex  db '0000', 13, 10, '$'
log_handle  dw -1
log_name    db 'C:\P1684.TXT', 0
done        db 'pres1684: file closed', 13, 10, 0
