; Test-only Windows 3.x enhanced-mode presence probe (design 0006, section 3).
        bits 32
%include "platid.inc"
%include "vxdsvc.inc"

PRES3X_ID        equ 6D4Eh       ; TEST-ONLY VxD id
INIT_COMPLETE    equ 0002h
UNKNOWN_MSG      equ 70005244h
EDI_SENTINEL     equ 5A5A5A5Ah
BUS_IF_V1_FUNCS  equ 9
BUS_IF_V1_BYTES  equ (2 + BUS_IF_V1_FUNCS) * 4 ; struct i2c_bus_if in i2cif.h
BUS_IF_VERSION   equ 1

; VxD_Desc_Block in the 3.0 and 3.1 DDKs ends after DDB_Svc_Count.
; The Prev slot is an experiment using the Windows 95 DDK layout.
DDB_NEXT         equ 00h
DDB_DEVICE_ID    equ 06h
DDB_NAME         equ 0Ch
DDB_SVC_TABLE    equ 30h
DDB_SVC_COUNT    equ 34h
DDB_BYTES_3X     equ 38h
DDB_PREV         equ 3Ch
DDB_PREV_MARKER  equ 50726576h
DDB_LIMIT        equ 64

; Reject low memory and addresses above the last whole candidate page.
PROBE_MIN_LINEAR equ 00100000h
PROBE_MAX_LINEAR equ 0FFFFEFFFh

; VM control block and Client_Reg_Struc offsets (see vxd.h).
CB_CLIENT_PTR    equ 08h
CLIENT_EDI       equ 00h
CLIENT_EBX       equ 10h
CLIENT_EDX       equ 14h
CLIENT_ECX       equ 18h
CLIENT_EAX       equ 1Ch
CLIENT_ES        equ 38h
CLIENT_BYTES     equ 6Ch

%macro VMMCALL 1
        int 20h
        dd %1
%endmacro

segment _LDATA public class=CODE use32 align=16
global PRES3X_DDB
PRES3X_DDB:
        dd 0                    ; next
        dw 0300h                ; Windows 3.0 DDK, also accepted by 3.1
        dw PRES3X_ID
        db 1, 0                 ; driver version
        dw 0                    ; flags
        db 'PRES3X  '
        dd 0A0000001h           ; after PLAT.386
        dd Control
        dd V86Api, 0            ; V86 API and PM API
        dd 0, 0                 ; V86 and PM API CS:IP
        dd 0                    ; reference data
        dd 0, 0                 ; service table and count
        dd 0                    ; Win32 service table slot in the 95 layout
        dd DDB_PREV_MARKER      ; see whether VMM replaces this

ddb_self_msg    db 'pres3x: ddb self id=', 0
ddb_prev_msg    db 'pres3x: ddb prev id=', 0
ddb_next_msg    db 'pres3x: ddb next id=', 0
ddb_prev_stop   db 'pres3x: ddb prev rejected=', 0
ddb_next_stop   db 'pres3x: ddb next rejected=', 0
ddb_found_msg   db 'pres3x: ddb 6D41 found sd=', 0
ddb_count_msg   db ' count=', 0
ddb_absent_msg  db 'pres3x: ddb 6D41 absent', 13, 10, 0
v86_entry_msg   db 'pres3x: v86route entry=', 0
v86_eax_msg     db ' eax=', 0
v86_edx_msg     db ' edx=', 0
v86_ecx_msg     db ' ecx=', 0
v86_sig_check   db 'pres3x: v86route signature=', 0
v86_align_msg   db 'pres3x: v86route table_align=', 0
v86_hdr_check   db 'pres3x: v86route header=', 0
v86_size_check  db 'pres3x: v86route size=', 0
v86_ver_check   db 'pres3x: v86route version=', 0
v86_map_check   db 'pres3x: v86route table_mapped=', 0
v86_ptr_check   db 'pres3x: v86route functions_mapped=', 0
check_pass      db 'pass', 13, 10, 0
check_fail      db 'fail', 13, 10, 0
check_skip      db 'skip', 13, 10, 0
v86_table_msg   db 'pres3x: v86route table', 0
v86_absent_msg  db 'pres3x: v86route absent', 13, 10, 0
svc0_msg        db 'pres3x: svc0 EAX=', 0
svc1_msg        db 'pres3x: svc1 EAX=', 0
ecx_msg         db ' ECX=', 0

vmm_msg         db 'pres3x: VMM=', 0
query_msg       db 'pres3x: query', 0
unknown_msg     db 'pres3x: unknown', 0
edx_msg         db ' EDX=', 0
esi_msg         db ' ESI=', 0
edi_msg         db ' EDI=', 0
carry_msg       db ' CF=', 0
absent_msg      db ' table=absent', 13, 10, 0
sane_msg        db ' table=sane', 0
bad_msg         db ' table=bad', 0
size_msg        db ' size=', 0
version_msg     db ' version=', 0
unchanged_msg   db ' unchanged=yes', 13, 10, 0
changed_msg     db ' unchanged=no', 13, 10, 0
done_msg        db 'pres3x: pres3x done', 13, 10, 0
newline         db 13, 10, 0
digits          db '0123456789ABCDEF'

segment _LTEXT public class=CODE use32 align=16

; Offsets in the pushfd/pushad snapshot of the broadcast result.
REPLY_EDI       equ 0
REPLY_ESI       equ 4
REPLY_EDX       equ 20
REPLY_FLAGS     equ 32
REPLY_BYTES     equ 36

Control:
        cmp eax, INIT_COMPLETE
        jne .success
        pushfd
        pushad

        VMMCALL SVC_Get_VMM_Version
        mov esi, vmm_msg
        call Puts
        shl eax, 16
        mov ecx, 4
        call HexDigits
        mov esi, newline
        call Puts

        mov eax, PLAT_QUERY_MSG
        call Broadcast
        pushfd
        pushad
        mov ebp, esp
        mov esi, query_msg
        call LogReply
        call LogTable
        add esp, REPLY_BYTES

        mov ebp, [esp+8]        ; restore the incoming Control EBP
        mov eax, UNKNOWN_MSG
        call Broadcast
        pushfd
        pushad
        mov ebp, esp
        mov esi, unknown_msg
        call LogReply
        mov esi, changed_msg
        cmp dword [ebp+REPLY_EDX], PLAT_QUERY_SIG
        jne .log_unknown
        cmp dword [ebp+REPLY_ESI], 0
        jne .log_unknown
        cmp dword [ebp+REPLY_EDI], EDI_SENTINEL
        jne .log_unknown
        mov esi, unchanged_msg
.log_unknown:
        call Puts
        add esp, REPLY_BYTES

        cld
        call ProbeDdb
        call ProbeV86

        mov esi, done_msg
        call Puts
        popad
        popfd
.success:
        clc                     ; includes our own broadcast callbacks
        ret

; Make INT 2Fh/1684h for PRES3X a positive control. No operations are exposed.
V86Api:
        ret

; EAX = message. Return the raw System_Control registers and flags.
Broadcast:
        push eax
        VMMCALL SVC_Get_Sys_VM_Handle
        pop eax
        mov edx, PLAT_QUERY_SIG
        xor esi, esi
        mov edi, EDI_SENTINEL
        VMMCALL SVC_System_Control
        ret

; EBP = reply snapshot, ESI = line prefix. Leave the line open.
LogReply:
        call Puts
        mov esi, edx_msg
        call Puts
        mov eax, [ebp+REPLY_EDX]
        call Hex32
        mov esi, esi_msg
        call Puts
        mov eax, [ebp+REPLY_ESI]
        call Hex32
        mov esi, edi_msg
        call Puts
        mov eax, [ebp+REPLY_EDI]
        call Hex32
        mov esi, carry_msg
        call Puts
        mov al, [ebp+REPLY_FLAGS]
        and al, 1
        add al, '0'
        out 0E9h, al
        ret

LogTable:
        mov esi, [ebp+REPLY_ESI]
        test esi, esi
        jz .absent
        mov eax, esi
        mov ecx, 8
        call MappedRange
        jc .unreadable
        mov ebx, [esi]          ; size
        mov edi, [esi+4]        ; version

        mov esi, bad_msg
        cmp ebx, BUS_IF_V1_BYTES
        jb .fields
        cmp edi, BUS_IF_VERSION
        jne .fields
        mov esi, sane_msg
.fields:
        call Puts
        mov esi, size_msg
        call Puts
        mov eax, ebx
        call Hex32
        mov esi, version_msg
        call Puts
        mov eax, edi
        call Hex32
        mov esi, newline
        jmp Puts

.absent:
        mov esi, absent_msg
        jmp Puts
.unreadable:
        mov esi, bad_msg
        call Puts
        mov esi, newline
        jmp Puts

ProbeDdb:
        xor eax, eax
        push eax                ; first matching DDB, shared by both walks
        mov ebx, PRES3X_DDB
        mov esi, ddb_self_msg
        call LogDdbId
        mov ebp, DDB_LIMIT-1    ; shared budget, including our own DDB
        mov edi, DDB_PREV
        call WalkDdb
        mov edi, DDB_NEXT
        call WalkDdb
        pop ebx
        test ebx, ebx
        jnz LogServices
        mov esi, ddb_absent_msg
        jmp Puts

; EDI = link offset, EBP = remaining node budget, [ESP+4] = matching DDB.
WalkDdb:
        mov ebx, PRES3X_DDB
.next:
        test ebp, ebp
        jz .done
        cmp edi, DDB_PREV
        jne .link
        ; A 3.x DDB only promises 38h bytes. Check the page for the
        ; experimental slot separately before reading it.
        lea eax, [ebx+DDB_PREV]
        mov ecx, 4
        call MappedRange
        jc .done
.link:
        mov eax, [ebx+edi]
        test eax, eax
        jz .done
        cmp eax, DDB_PREV_MARKER
        je .rejected
        cmp eax, PRES3X_DDB
        je .rejected
        cmp eax, ebx
        je .rejected
        mov ecx, DDB_BYTES_3X
        call MappedRange
        jc .rejected
        cmp edi, DDB_PREV
        jne .visit
        ; A real predecessor must point forward to the current DDB.
        cmp [eax+DDB_NEXT], ebx
        jne .rejected
.visit:
        mov ebx, eax
        dec ebp
        mov esi, ddb_next_msg
        cmp edi, DDB_PREV
        jne .log
        mov esi, ddb_prev_msg
.log:
        call LogDdbId
        cmp word [ebx+DDB_DEVICE_ID], PLAT_VXD_ID
        jne .next
        cmp dword [esp+4], 0
        jne .next
        mov [esp+4], ebx
        jmp .next
.rejected:
        mov esi, ddb_next_stop
        cmp edi, DDB_PREV
        jne .log_rejected
        mov esi, ddb_prev_stop
.log_rejected:
        call Puts
        call Hex32
        mov esi, newline
        jmp Puts
.done:
        ret

LogDdbId:
        call Puts
        movzx eax, word [ebx+DDB_DEVICE_ID]
        shl eax, 16
        mov ecx, 4
        call HexDigits
        mov esi, newline
        jmp Puts

; EBX = matching DDB. Call the register-convention near entries in place.
LogServices:
        mov edi, [ebx+DDB_SVC_TABLE]
        mov esi, ddb_found_msg
        call Puts
        mov eax, edi
        call Hex32
        mov esi, ddb_count_msg
        call Puts
        mov eax, [ebx+DDB_SVC_COUNT]
        call Hex32
        mov esi, newline
        call Puts

        cmp dword [ebx+DDB_NAME], 'PLAT'
        jne .done
        cmp dword [ebx+DDB_NAME+4], '    '
        jne .done
        cmp dword [ebx+DDB_SVC_COUNT], PLAT_GET_BUS_INTERFACE+1
        jb .done
        mov eax, edi
        mov ecx, (PLAT_GET_BUS_INTERFACE+1)*4
        call MappedRange
        jc .done

        mov eax, [edi+4*PLAT_GET_VERSION]
        mov ecx, 1
        call MappedRange
        jc .bus
        call [edi+4*PLAT_GET_VERSION]
        mov ebx, ecx
        mov esi, svc0_msg
        call Puts
        call Hex32
        mov esi, ecx_msg
        call Puts
        mov eax, ebx
        call Hex32
        mov esi, newline
        call Puts

.bus:
        mov eax, [edi+4*PLAT_GET_BUS_INTERFACE]
        mov ecx, 1
        call MappedRange
        jc .done
        call [edi+4*PLAT_GET_BUS_INTERFACE]
        mov ebx, eax
        mov esi, svc1_msg
        call Puts
        call Hex32
        xor edi, edi            ; zero fields if the header cannot be read
        xor edx, edx
        mov eax, ebx
        mov ecx, 8
        call MappedRange
        jc .header
        mov edi, [ebx]
        mov edx, [ebx+4]
.header:
        mov ebx, edx
        mov esi, size_msg
        call Puts
        mov eax, edi
        call Hex32
        mov esi, version_msg
        call Puts
        mov eax, ebx
        call Hex32
        mov esi, newline
        jmp Puts
.done:
        ret

ProbeV86:
        VMMCALL SVC_Get_Sys_VM_Handle
        mov ebp, [ebx+CB_CLIENT_PTR]
        sub esp, CLIENT_BYTES
        mov edi, esp
        VMMCALL SVC_Save_Client_State
        VMMCALL SVC_Begin_Nest_V86_Exec

        mov dword [ebp+CLIENT_EAX], 1684h
        mov dword [ebp+CLIENT_EBX], PLAT_VXD_ID
        mov word [ebp+CLIENT_ES], 0
        mov dword [ebp+CLIENT_EDI], 0
        mov eax, 2Fh
        VMMCALL SVC_Exec_Int
        movzx ecx, word [ebp+CLIENT_ES]
        movzx edx, word [ebp+CLIENT_EDI]
        push ecx                ; entry segment
        push edx                ; entry offset
        mov eax, ecx
        or eax, edx
        jz .finish_nest

        mov dword [ebp+CLIENT_EAX], PLAT_API_GET_BUS_TABLE
        mov dword [ebp+CLIENT_EDX], 0
        mov dword [ebp+CLIENT_ECX], 0
        VMMCALL SVC_Simulate_Far_Call
        VMMCALL SVC_Resume_Exec
.finish_nest:
        push dword [ebp+CLIENT_EAX]
        push dword [ebp+CLIENT_EDX]
        push dword [ebp+CLIENT_ECX]
        VMMCALL SVC_End_Nest_Exec
        lea esi, [esp+20]
        VMMCALL SVC_Restore_Client_State
        pop ebp                 ; result ECX
        pop ebx                 ; result EDX
        pop edi                 ; result EAX
        pop ecx                 ; entry offset
        pop edx                 ; entry segment
        add esp, CLIENT_BYTES
        cld
        mov eax, edx
        or eax, ecx
        jz .absent

        mov esi, v86_entry_msg
        call Puts
        push ecx
        mov eax, edx
        shl eax, 16
        mov ecx, 4
        call HexDigits
        mov al, ':'
        out 0E9h, al
        pop eax
        shl eax, 16
        mov ecx, 4
        call HexDigits
        mov esi, v86_eax_msg
        call Puts
        mov eax, edi
        call Hex32
        mov esi, v86_edx_msg
        call Puts
        mov eax, ebx
        call Hex32
        mov esi, v86_ecx_msg
        call Puts
        mov eax, ebp
        call Hex32
        mov esi, newline
        call Puts

        cmp ebp, PLAT_QUERY_SIG
        mov esi, v86_sig_check
        call LogEqual
        cmp ebp, PLAT_QUERY_SIG
        jne .skip_header
        test edi, edi
        jnz .skip_header
        mov esi, v86_align_msg
        call Puts
        mov eax, ebx
        and al, 3
        add al, '0'
        out 0E9h, al
        mov esi, newline
        call Puts

        mov eax, ebx
        mov ecx, 8
        call MappedRange
        mov esi, v86_hdr_check
        call LogMapped
        jc .skip_fields

        mov esi, v86_table_msg
        call Puts
        mov esi, size_msg
        call Puts
        mov eax, [ebx]
        call Hex32
        mov esi, version_msg
        call Puts
        mov eax, [ebx+4]
        call Hex32
        mov esi, newline
        call Puts

        cmp dword [ebx], BUS_IF_V1_BYTES
        mov esi, v86_size_check
        call LogMapped         ; CF set if size is below the minimum
        cmp dword [ebx+4], BUS_IF_VERSION
        mov esi, v86_ver_check
        call LogEqual
        mov eax, ebx
        mov ecx, [ebx]
        call MappedRange
        mov esi, v86_map_check
        call LogMapped
        jc .skip_functions
        cmp dword [ebx], BUS_IF_V1_BYTES
        jb .skip_functions
        cmp dword [ebx+4], BUS_IF_VERSION
        jne .skip_functions

        lea edi, [ebx+8]
        mov ebp, BUS_IF_V1_FUNCS
.function:
        mov eax, [edi]
        mov ecx, 1
        call MappedRange
        jc .log_functions
        add edi, 4
        dec ebp
        jnz .function
        clc
.log_functions:
        mov esi, v86_ptr_check
        jmp LogMapped

.skip_header:
        mov esi, v86_hdr_check
        call LogSkipped
.skip_fields:
        mov esi, v86_size_check
        call LogSkipped
        mov esi, v86_ver_check
        call LogSkipped
        mov esi, v86_map_check
        call LogSkipped
.skip_functions:
        mov esi, v86_ptr_check
        jmp LogSkipped
.absent:
        mov esi, v86_absent_msg
        jmp Puts

; ESI = check label, ZF set for a match.
LogEqual:
        jne .mismatch
        clc
        jmp LogMapped
.mismatch:
        stc
        jmp LogMapped

; ESI = check label, CF set on failure. Preserve CF.
LogMapped:
        pushfd
        mov edx, check_pass
        jnc .print
        mov edx, check_fail
.print:
        call Puts
        mov esi, edx
        call Puts
        popfd
        ret

LogSkipped:
        call Puts
        mov esi, check_skip
        jmp Puts

; EAX = linear start, ECX = byte count. Preserve registers.
; CF set if the range is empty, wraps, is out of bounds or has an absent page.
; The 3.x DDK samples call _CopyPageTable(page, count, buffer, 0).
MappedRange:
        pushad
        test ecx, ecx
        jz .bad
        cmp eax, PROBE_MIN_LINEAR
        jb .bad
        dec ecx
        add ecx, eax
        jc .bad
        cmp ecx, PROBE_MAX_LINEAR
        ja .bad
        shr eax, 12
        shr ecx, 12
.page:
        pushad
        push dword 0            ; zero-initialize the PTE slot
        mov edx, esp
        push dword 0
        push edx
        push dword 1
        push eax
        VMMCALL SVC__CopyPageTable
        add esp, 16
        pop edx
        test dl, 1              ; P_PRES
        popad
        jz .bad
        cmp eax, ecx
        je .ok
        inc eax
        jmp .page
.ok:
        popad
        clc
        ret
.bad:
        popad
        stc
        ret

; ESI = zero-terminated string. Preserve EAX.
Puts:
        push eax
.next:
        mov al, [esi]
        inc esi
        test al, al
        jz .end
        out 0E9h, al
        jmp .next
.end:
        pop eax
        ret

; Print the high ECX nibbles of EAX, clobbering EAX, ECX and EDX.
Hex32:
        mov ecx, 8
HexDigits:
        mov edx, eax
.next:
        rol edx, 4
        mov eax, edx
        and eax, 0Fh
        mov al, [digits+eax]
        out 0E9h, al
        loop .next
        ret
