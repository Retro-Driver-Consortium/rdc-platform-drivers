; Shared by PLATDRV.SYS and the 32-bit host test. ESI points into a
; zero-terminated option tail, EDI to a 13-byte filename buffer. EDX is
; initially zero and thereafter retains the comma-list state. Returns
; EAX = 1 and NAME.MOD, or EAX = 0 at the end. ESI advances, EDI stays.
mod_next:
        push ebx
.scan:  mov al, [esi]
        cmp al, 13
        je .end
        cmp al, 10
        je .end
        test al, al
        jz .end
        test edx, edx
        jnz .item
        inc esi
        cmp al, '/'
        jne .scan
        mov al, [esi]
        and al, 0DFh
        cmp al, 'M'
        jne .scan
        cmp byte [esi+1], ':'
        jne .scan
        add esi, 2
        mov edx, 1
        jmp .scan
.item:  xor ebx, ebx
.char:  mov al, [esi]
        cmp al, ' '
        jbe .stop
        cmp al, '/'
        je .stop
        inc esi
        cmp al, ','
        je .name
        cmp al, 'a'
        jb .valid
        cmp al, 'z'
        ja .valid
        sub al, 20h
.valid: cmp ebx, 8
        jae .bad
        cmp al, '0'
        jb .punct
        cmp al, '9'
        jbe .put
        cmp al, 'A'
        jb .punct
        cmp al, 'Z'
        jbe .put
.punct: push ecx
        xor ecx, ecx
.allow: cmp al, [mod_name_chars+ecx]
        je .allowed
        inc ecx
        cmp byte [mod_name_chars+ecx], 0
        jne .allow
        pop ecx
.bad:   mov ebx, 9
        jmp .char
.allowed:
        pop ecx
.put:   mov [edi+ebx], al
        inc ebx
        jmp .char
.stop:  xor edx, edx
.name:  test ebx, ebx
        jz .scan
        cmp ebx, 8
        ja .scan
        mov dword [edi+ebx], '.MOD'
        mov byte [edi+ebx+4], 0
        mov eax, 1
        pop ebx
        ret
.end:   xor eax, eax
        pop ebx
        ret

mod_name_chars db "!#`$%&'()-@^_{}~", 0
