; ringprobe.com - test-only DOS probe: finds the PLAT multiplex id, then prints the
; control block marker (AL 00h), the event ring header (AL 08h) and the extension
; block (AL 09h) as 'ringprobe: name=hhhhhhhh' lines on the console and port E9.
        bits 16
        org 100h
        push cs
        pop ds
        mov byte [mux], 0C0h
.scan:  mov ah, [mux]
        xor al, al
        int 2Fh
        cmp al, 0FFh
        jne .next
        cmp bx, 4C50h                   ; 'PL' as stored by dw 'PL'
        jne .next
        cmp cx, 5441h                   ; 'AT'
        je .found
.next:  inc byte [mux]
        jnz .scan
        mov dx, m_none
        call Say
        mov ax, 4C01h
        int 21h
.found: mov [sseg], es                  ; save AL 00h's pointer before printing
        mov [soff], di
        mov dx, m_found
        call Say
        ; ---- AL 00h: the control block
        mov si, t_cb
        call Table
        ; ---- AL 08h: the ring
        mov ah, [mux]
        mov al, 08h
        int 2Fh
        test ax, ax
        jnz .noring
        mov [sseg], es
        mov [soff], di
        mov si, t_ring
        call Table
        jmp .ext
.noring: mov dx, m_noring
        call Say
        ; ---- AL 09h: the extension
.ext:   mov ah, [mux]
        mov al, 09h
        int 2Fh
        test ax, ax
        jnz .noext
        mov [sseg], es
        mov [soff], di
        mov si, t_ext
        call Table
        ; the sum of all sixteen words of the block must be zero
        mov es, [sseg]
        mov di, [soff]
        xor ax, ax
        xor bx, bx
.sum:   add ax, [es:di+bx]
        add bx, 2
        cmp bx, 32
        jb .sum
        mov dx, n_xsum
        movzx eax, ax
        call Show
        jmp .unk
.noext: mov dx, m_noext
        call Say
        ; ---- an unknown function still answers FFFFh
.unk:   mov ah, [mux]
        mov al, 7Fh
        int 2Fh
        mov dx, n_unk
        movzx eax, ax
        call Show
        mov dx, m_done
        call Say
        mov ax, 4C00h
        int 21h

; SI = table of {name pointer (dw), offset (db), width (db: 2 or 4)}, ends with a 0 name
Table:  lodsw
        test ax, ax
        jz .end
        mov dx, ax
        lodsb
        movzx bx, al
        lodsb
        mov es, [sseg]
        mov di, [soff]
        cmp al, 4
        je .d
        movzx eax, word [es:di+bx]
        jmp .p
.d:     mov eax, [es:di+bx]
.p:     push si
        call Show
        pop si
        jmp Table
.end:   ret

; DX = text ending with '$': console and port E9
Say:    mov ah, 09h
        int 21h
        mov si, dx
.l:     mov al, [si]
        cmp al, '$'
        je .d
        out 0E9h, al
        inc si
        jmp .l
.d:     ret

; DX = name text ending with '$' (the name includes '='), EAX = value:
; prints 'ringprobe: name=hhhhhhhh' and a newline
Show:   push eax
        push dx
        mov dx, m_pre
        call Say
        pop dx
        call Say
        pop eax
        mov cx, 8
        mov di, hexbuf
.h:     rol eax, 4
        mov bl, al
        and bl, 0Fh
        add bl, '0'
        cmp bl, '9'
        jbe .ok
        add bl, 7
.ok:    mov [di], bl
        inc di
        loop .h
        mov dx, hexbuf
        jmp Say

m_pre   db 'ringprobe: $'
m_found db 'ringprobe: found', 13, 10, '$'
m_none  db 'ringprobe: no PLAT multiplex id', 13, 10, '$'
m_noring db 'ringprobe: ring=absent', 13, 10, '$'
m_noext db 'ringprobe: extension=absent', 13, 10, '$'
m_done  db 'ringprobe: done', 13, 10, '$'
n_cbver db 'cb_version=$'
n_cbsize db 'cb_size=$'
n_caps  db 'caps=$'
n_rsig  db 'ring_sig=$'
n_rver  db 'ring_version=$'
n_rhdr  db 'ring_header=$'
n_rent  db 'ring_entry=$'
n_rcnt  db 'ring_count=$'
n_rgen  db 'ring_generation=$'
n_rflg  db 'ring_flags=$'
n_rlost db 'ring_lost=$'
n_rhead db 'ring_head=$'
n_rtail db 'ring_tail=$'
n_xsig  db 'ext_sig=$'
n_xver  db 'ext_version=$'
n_xsize db 'ext_size=$'
n_xinst db 'ext_instance=$'
n_xptr  db 'ext_table=$'
n_xchk  db 'ext_checksum=$'
n_xsum  db 'ext_sum=$'
n_unk   db 'unknown_fn=$'
t_cb    dw n_cbver
        db 4, 2
        dw n_cbsize
        db 6, 2
        dw n_caps
        db 16, 4
        dw 0
t_ring  dw n_rsig
        db 0, 4
        dw n_rver
        db 4, 2
        dw n_rhdr
        db 6, 2
        dw n_rent
        db 8, 2
        dw n_rcnt
        db 10, 2
        dw n_rgen
        db 12, 2
        dw n_rflg
        db 14, 2
        dw n_rlost
        db 16, 4
        dw n_rhead
        db 20, 2
        dw n_rtail
        db 22, 2
        dw 0
t_ext   dw n_xsig
        db 0, 4
        dw n_xver
        db 4, 2
        dw n_xsize
        db 6, 2
        dw n_xinst
        db 8, 4
        dw n_xptr
        db 12, 4
        dw n_xchk
        db 16, 2
        dw 0
mux     db 0
sseg    dw 0
soff    dw 0
hexbuf  db 'XXXXXXXX', 13, 10, '$'
