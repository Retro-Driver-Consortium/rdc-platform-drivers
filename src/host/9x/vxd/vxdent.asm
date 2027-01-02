; vxdent.asm - PLAT.386 / PLAT.VXD VxD entry: DDB, control dispatch, callback thunks
; and VMM/VxD service wrappers callable from C (cdecl).
        bits 32

%ifdef TEST_VXD_ENTRY
extern _mock_ifs_r0io
%else
%include "vxdsvc.inc"
%endif
%include "../inc/platid.inc"

%macro VMMCALL 1
        int 20h
        dd %1
%endmacro

extern _vxd_control
extern _vxd_get_bus_interface
extern _vxd_v86api
extern _vxd_pmapi
%ifndef TEST_VXD_ENTRY
%define BUILD_TIMER_THUNK
%elifndef WIN9X
%define BUILD_TIMER_THUNK
%endif
%ifdef BUILD_TIMER_THUNK
extern _vxd_timer
%endif
%ifndef WIN9X
extern _vxd_event
extern _vxd_idle
%endif

segment _LTEXT public class=CODE use32 align=16
%ifdef TEST_VXD_ENTRY
segment _LDATA public class=DATA use32 align=16
%else
segment _LDATA public class=CODE use32 align=16
%endif

; ---------------------------------------------------------------------------
segment _LDATA
global WINCORE_DDB
WINCORE_DDB:
        dd 0                    ; next
%ifdef WIN9X
        dw 0400h                ; SDK version: Windows 95 DDB layout (dynamic VxD)
%else
        dw 030Ah                ; SDK version
%endif
        dw PLAT_VXD_ID          ; device id (inc/platid.inc)
        db 1, 3                 ; version 1.3
        dw 0                    ; flags
DDB_Name equ $ - WINCORE_DDB
        db 'PLAT    '           ; name
%ifdef WIN9X
        dd 015000000h           ; init order: after VTD, before VXDLDR, CONFIGMG and IOS (static load)
%else
        dd 0A0000000h           ; init order: after VPICD/VTD/VKD
%endif
        dd Control
        dd V86Api
        dd PMApi
        dd 0, 0                 ; V86/PM API CS:IP
        dd 0                    ; reference data
DDB_Service_Table_Ptr equ $ - WINCORE_DDB
        dd PlatServices
DDB_Service_Table_Size equ $ - WINCORE_DDB
        dd (PlatServicesEnd - PlatServices) / 4
        dd 0                    ; Win32 services
        dd 0x50726576           ; 'Prev' as the MASM constant
        dd 80                   ; DDB size (Windows 95 layout)
        dd 0x52737631, 0x52737632, 0x52737633   ; 'Rsv1' 'Rsv2' 'Rsv3'

global _vxd_refdata
_vxd_refdata    dd 0

; VMM 3.x and 4.x both use a table of 32-bit near entry addresses.
PlatServices:
        times PLAT_GET_VERSION - ($ - PlatServices) / 4 dd 0
        dd PlatGetVersion
        times PLAT_GET_BUS_INTERFACE - ($ - PlatServices) / 4 dd 0
        dd PlatGetBusInterface
PlatServicesEnd:

; uninitialized data: VMM does not clear these pages when Windows is started again,
; Sys_Critical_Init zeroes everything between the two labels. The C data segments are
; declared here first so that DGROUP keeps the order CONST, CONST2, _DATA, _BSS, ZZBSS.
%ifdef TEST_VXD_ENTRY
global _bss_begin, _bss_end
_bss_begin:
_bss_end:
%else
segment CONST public class=DATA use32 align=4
segment CONST2 public class=DATA use32 align=4
segment _DATA public class=DATA use32 align=4
segment _BSS public class=BSS use32 align=16
global _bss_begin
_bss_begin:
segment ZZBSS public class=BSS use32 align=16
global _bss_end
_bss_end:
group DGROUP CONST CONST2 _DATA _BSS ZZBSS
%endif

; ---------------------------------------------------------------------------
segment _LTEXT

Control:
        pushad
        cld                     ; C code assumes DF = 0
        lea ecx, [esp+4]        ; ESI slot in the saved pushad frame
        push ecx
        push esi
        push edx
        push ebx
        push eax
        call _vxd_control
        add esp, 20
        cmp dword [esp+28], 22h ; PNP_New_DevNode: EAX = CONFIGRET, carry when not CR_SUCCESS
        jne .plain
        mov [esp+28], eax
        test eax, eax
        popad
        jnz .fail
        clc
        ret
.fail:  stc
        ret
.plain: cmp dword [esp+28], 23h ; W32_DeviceIoControl: EAX = 0 or the Win32 error
        jne .flag
        mov [esp+28], eax
        popad
        clc
        ret
.flag:  bt eax, 0               ; return 1 -> carry set (fail)
        popad
        ret

V86Api:
        pushad
        cld                     ; C code assumes DF = 0
        push ebp
        push ebx
        call _vxd_v86api
        add esp, 8
        popad
        ret

PMApi:
        pushad
        cld                     ; C code assumes DF = 0
        push ebp
        push ebx
        call _vxd_pmapi
        add esp, 8
        popad
        ret

PlatGetVersion:
%ifdef WIN9X
        mov eax, WIN_VERSION
        mov ecx, PLAT_CAPS_VXD
%else
        mov eax, WIN_386_VERSION
        mov ecx, PLAT_CAPS_386
%endif
%ifdef PLAT_NO_INTREE_I2C
        and ecx, ~PLAT_CAP_INTREE_I2C
%endif
        clc
        ret

PlatGetBusInterface:
        pushfd
        pushad
        cld
        call _vxd_get_bus_interface
        mov [esp+28], eax       ; EAX is the service result
        popad
        popfd
        ret

%ifdef WIN9X
; void vxd_call_plat_arrived(u32 ddb): winhid service index 0, EAX = PLAT DDB
global _vxd_call_plat_arrived
_vxd_call_plat_arrived:
        pushfd
        pushad
        mov ecx, [esp+40]       ; first cdecl argument after saved flags and registers
        test ecx, ecx
        jz .done
        cmp dword [ecx+DDB_Name], PLAT_WINHID_DDB_NAME & 0FFFFFFFFh
        jne .done
        cmp dword [ecx+DDB_Name+4], PLAT_WINHID_DDB_NAME >> 32
        jne .done
        cmp dword [ecx+DDB_Service_Table_Size], 1
        jb .done
        mov ecx, [ecx+DDB_Service_Table_Ptr]
        test ecx, ecx
        jz .done
        mov ecx, [ecx]
        test ecx, ecx
        jz .done
        mov eax, WINCORE_DDB
        call ecx
.done:  popad
        popfd
        ret

%ifdef TEST_VXD_ENTRY
extern _mock_plat_arrived
global _mock_winhid_arrival
_mock_winhid_arrival:
        push eax
        call _mock_plat_arrived
        add esp, 4
        ; Deliberately clobber the caller's registers and flags.
        not ebx
        not ebp
        not esi
        not edi
        xor eax, eax
        xor ecx, ecx
        xor edx, edx
        ret
%endif
%endif

%ifndef TEST_VXD_ENTRY
%define BUILD_V86_CALLBACK
%elifndef WIN9X
%define BUILD_V86_CALLBACK
extern _mock_simulate_far_ret
%endif
%ifdef BUILD_V86_CALLBACK
; Allocate_V86_Call_Back target: the callback must return to the caller itself
global _thk_v86api
_thk_v86api:
        pushad
        cld                     ; C code assumes DF = 0
        push ebp
        push ebx
        call _vxd_v86api
        add esp, 8
        popad
%ifdef TEST_VXD_ENTRY
        pushad
        push ebp
        push ebx
        call _mock_simulate_far_ret
        add esp, 8
        popad
%else
        VMMCALL SVC_Simulate_Far_Ret
%endif
        ret
%endif

%ifdef BUILD_TIMER_THUNK
global _thk_timer
_thk_timer:
        pushad
        cld                     ; C code assumes DF = 0
        push ebp
        push ebx
        call _vxd_timer
        add esp, 8
        popad
        ret
%endif

%ifndef WIN9X
global _thk_idle
_thk_idle:
        pushfd
        test dword [esp], 0200h  ; physical interrupts must be enabled
        jz .pass
        pushad
        cld
        push ebx                 ; system VM passed by the time slicer
        call _vxd_idle
        add esp, 4
        test eax, eax
        popad
        jz .pass
        popfd
        clc                      ; work done, reconsider idle
        ret
.pass:
        popfd
        stc                      ; pass this idle call to the next handler
        ret

global _thk_event
_thk_event:
        pushad
        cld
        push edx                 ; priority event reference data
        push ebp
        push ebx
        call _vxd_event
        add esp, 12
        popad
        ret
%endif

%ifndef TEST_VXD_ENTRY
%ifdef WIN9X
extern _vxd_pnpbatch
extern _vxd_dispatch_batch
extern _vxd_dispatch_poll
extern _vxd_poll_appy
extern _vxd_batch_appy
extern _vxd_restore_appy

%macro CALL_C_EVENT 2
global %1
%1:
        pushad
        cld
        call %2
        popad
        ret
%endmacro

%macro CALL_APPY 2
global %1
%1:
        cld
        push dword [esp+4]
        call %2
        add esp, 4
        ret
%endmacro

CALL_C_EVENT _thk_dispatch_batch, _vxd_dispatch_batch
global _thk_dispatch_poll
_thk_dispatch_poll:
        pushad
        cld
        push edx                 ; priority event reference data
        call _vxd_dispatch_poll
        add esp, 4
        popad
        ret
CALL_APPY _thk_poll_appy, _vxd_poll_appy
CALL_APPY _thk_batch_appy, _vxd_batch_appy
CALL_APPY _thk_restore_appy, _vxd_restore_appy

%define CAAFL_RING0 1            ; SHELL.INC

; SHELL.H: _SHELL_CallAtAppyTime(callback, reference, CAAFL_RING0, timeout).
global _shell_appy_event
_shell_appy_event:
        mov eax, [esp+4]
        mov edx, [esp+8]
        push dword 0
        push dword CAAFL_RING0
        push edx
        push eax
        int 20h
        dd 0017000Eh
        add esp, 16
        ret

global _shell_cancel_appy_event
_shell_cancel_appy_event:
        push dword [esp+4]
        int 20h
        dd 0017000Fh           ; _SHELL_CancelAppyTimeEvent
        add esp, 4
        ret

%endif

global _vmm_cancel_priority_event
_vmm_cancel_priority_event:
        push ebx
        push esi
        mov esi, [esp+12]
        mov ebx, [esp+16]
        VMMCALL SVC_Cancel_Priority_VM_Event
        pop esi
        pop ebx
        ret

%ifdef WIN9X
global _thk_pnpbatch
_thk_pnpbatch:
        pushad
        cld
        push ebp
        push ebx
        call _vxd_pnpbatch
        add esp, 8
        popad
        ret
%endif

%ifdef WIN9X
; u32 vmm_profile_bool(const char *key, u32 def): [386Enh] key=on/off
global _vmm_profile_bool
_vmm_profile_bool:
        push esi
        push edi
        mov edi, [esp+12]
        mov eax, [esp+16]
        xor esi, esi
        VMMCALL SVC_Get_Profile_Boolean
        pop edi
        pop esi
        ret

%endif

global _cpu_has_tsc
_cpu_has_tsc:
        push ebx
        pushfd
        pop ecx
        mov eax, ecx
        xor eax, 00200000h
        push eax
        popfd
        pushfd
        pop eax
        push ecx
        popfd
        xor eax, ecx
        test eax, 00200000h
        jz .no_tsc
        xor eax, eax
        cpuid
        cmp eax, 1
        jb .no_tsc
        mov eax, 1
        cpuid
        xor eax, eax
        bt edx, 4
        adc eax, 0
        pop ebx
        ret
.no_tsc:
        xor eax, eax
        pop ebx
        ret

; u64 cpu_rdtsc64(void), caller checks cpu_has_tsc
global _cpu_rdtsc64
_cpu_rdtsc64:
        rdtsc
        ret

; ---------------------------------------------------------------------------
; service wrappers (cdecl, preserve ebx esi edi ebp)

global _vmm_sys_vm
_vmm_sys_vm:
        push ebx
        VMMCALL SVC_Get_Sys_VM_Handle
        mov eax, ebx
        pop ebx
        ret

global _vmm_cur_vm
_vmm_cur_vm:
        push ebx
        VMMCALL SVC_Get_Cur_VM_Handle
        mov eax, ebx
        pop ebx
        ret

; u32 vmm_version(void): 0300h Windows 3.0, 030Ah Windows 3.1
global _vmm_version
_vmm_version:
        push ecx
        push esi
        VMMCALL SVC_Get_VMM_Version
        movzx eax, ax
        pop esi
        pop ecx
        ret

; u32 vmm_get_ddb(u32 id): DDB of a VxD by device id, 0 none (VMM 4.0)
global _vmm_get_ddb
_vmm_get_ddb:
        push ebx
        push ecx
        push edi
        mov eax, [esp+16]
        xor edi, edi
        xor ecx, ecx
        VMMCALL SVC_Get_DDB
        mov eax, ecx
        jnc .ok
        xor eax, eax
.ok:    pop edi
        pop ecx
        pop ebx
        ret

; u32 vmm_get_system_init_state(void), guarded entry for Windows 98/Me.
; The Appy batch and profile checks need the VMM initialization phase.
; VMM patches the dynalink on the first call. Timer and priority dispatch
; thunks do not query it. Return a retry without calling it if IF is clear.
%ifdef WIN9X
global _vmm_get_system_init_state
_vmm_get_system_init_state:
        pushfd
        pop eax
        test eax, 200h
        jnz _vmm_init_state
        mov eax, -2             ; SYSSTATE_IF_CLEAR
        ret

global _vmm_init_state
_vmm_init_state:
        push ecx
        push edx
        VMMCALL SVC_VMM_GetSystemInitState
        pop edx
        pop ecx
        ret
%endif

global _vmm_system_time
_vmm_system_time:
        VMMCALL SVC_Get_System_Time
        ret

; u32 vmm_page_alloc(u32 npages, u32 alignmask, u32 maxphyspg, u32 flags, u32 *phys, u32 *lin)
global _vmm_page_alloc
_vmm_page_alloc:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword [ebp+20]     ; flags
        push dword [ebp+24]     ; PhysAddr ptr
        push dword [ebp+16]     ; maxPhys
        push dword 0            ; minPhys
        push dword [ebp+12]     ; AlignMask
        push dword 0            ; VM
        push dword 1            ; PG_SYS
        push dword [ebp+8]      ; nPages
        VMMCALL SVC__PageAllocate
        add esp, 32
        mov ecx, [ebp+28]
        mov [ecx], edx
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; void vmm_page_free(u32 handle)
global _vmm_page_free
_vmm_page_free:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword 0            ; flags
        push dword [ebp+8]
        VMMCALL SVC__PageFree
        add esp, 8
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; u32 vmm_page_entry(u32 page, u32 *entry): the page table entry of a linear page; 0 failed
global _vmm_page_entry
_vmm_page_entry:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword 0            ; flags
        push dword [ebp+12]
        push dword 1            ; pages
        push dword [ebp+8]
        VMMCALL SVC__CopyPageTable
        add esp, 16
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; u32 vmm_map_phys(u32 phys, u32 len)
global _vmm_map_phys
_vmm_map_phys:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword 0
        push dword [ebp+12]
        push dword [ebp+8]
        VMMCALL SVC__MapPhysToLinear
        add esp, 12
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; const char *vmm_exec_path(u32 *dirlen): full path of the VMM (WIN386.EXE / VMM32.VXD),
; dirlen = characters before its file name
global _vmm_exec_path
_vmm_exec_path:
        push ebx
        VMMCALL SVC_Get_Exec_Path
        mov eax, [esp+8]
        mov [eax], ecx
        mov eax, edx
        pop ebx
        ret

; const char *vmm_config_dir(void): the directory that holds SYSTEM.INI (the Windows
; directory); the string ends with a backslash
global _vmm_config_dir
_vmm_config_dir:
        VMMCALL SVC_Get_Config_Directory
        mov eax, edx
        ret

%endif

; u32 ifs_r0io(u32 func, u32 ebx, u32 ecx, u32 edx, void *esi, void *edi,
;              u32 *err, struct ifs_r0_regs *regs)
; IFSMgr_Ring0_FileIO: rename takes the source in ESI and destination in EDX.
; Return the byte count (ECX) for D600..D603 on success, EAX otherwise.
; err receives carry. If regs is supplied, save raw EAX and ECX there.
global _ifs_r0io
_ifs_r0io:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        mov eax, [ebp+8]
        mov ebx, [ebp+12]
        mov ecx, [ebp+16]
        mov edx, [ebp+20]
        mov esi, [ebp+24]
        mov edi, [ebp+28]
%ifdef TEST_VXD_ENTRY
        ; Let the host mock set the service's EAX, ECX and CF.
        push 0
        push ecx
        push eax
        mov eax, esp
        push eax
        push edi
        push esi
        push edx
        push ebx
        call _mock_ifs_r0io
        add esp, 20
        pop eax
        pop ecx
        bt dword [esp], 0
        lea esp, [esp+4]
%else
        VMMCALL 00400032h       ; IFSMgr_Ring0_FileIO
%endif
        mov edx, [ebp+32]
        mov dword [edx], 0
        setc byte [edx]
        mov ebx, [ebp+36]
        test ebx, ebx
        jz .result
        mov [ebx], eax
        mov [ebx+4], ecx
.result:
        cmp dword [edx], 0
        jne .done
        mov edx, [ebp+8]
        sub edx, 0D600h
        cmp edx, 3
        ja .done
        mov eax, ecx
.done:  pop edi
        pop esi
        pop ebx
        pop ebp
        ret

%ifndef TEST_VXD_ENTRY
; const char *vmm_profile_string(const char *section, const char *key, const char *def):
; SYSTEM.INI [section] key=; a NULL section means [386Enh]. Returns the value or def.
global _vmm_profile_string
_vmm_profile_string:
        push esi
        push edi
        mov esi, [esp+12]
        mov edi, [esp+16]
        mov edx, [esp+20]
        VMMCALL SVC_Get_Profile_String
        mov eax, edx
        pop edi
        pop esi
        ret

; u32 vmm_heap_alloc(u32 size)
global _vmm_heap_alloc
_vmm_heap_alloc:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword 1            ; HeapZeroInit
        push dword [ebp+8]
        VMMCALL SVC__HeapAllocate
        add esp, 8
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; u32 vmm_alloc_v86_cb(void *func, u32 ref)  -> seg:off or 0
global _vmm_alloc_v86_cb
_vmm_alloc_v86_cb:
        push ebx
        push esi
        push edi
        mov esi, [esp+16]
        mov edx, [esp+20]
        VMMCALL SVC_Allocate_V86_Call_Back
        jnc .ok
        xor eax, eax
.ok:    pop edi
        pop esi
        pop ebx
        ret

; u32 vmm_set_timeout(u32 ms, void *func, u32 ref) -> handle
global _vmm_set_timeout
_vmm_set_timeout:
        push ebx
        push esi
        push edi
        mov eax, [esp+16]
        mov esi, [esp+20]
        mov edx, [esp+24]
        VMMCALL SVC_Set_Global_Time_Out
        mov eax, esi
        pop edi
        pop esi
        pop ebx
        ret

; void vmm_cancel_timeout(u32 h)
global _vmm_cancel_timeout
_vmm_cancel_timeout:
        push esi
        mov esi, [esp+8]
        VMMCALL SVC_Cancel_Time_Out
        pop esi
        ret

%ifdef WIN9X
; u32 vmm_global_event(void *func, u32 ref)
global _vmm_global_event
_vmm_global_event:
        push ebx
        push esi
        push edi
        mov esi, [esp+16]
        mov edx, [esp+20]
        VMMCALL SVC_Schedule_Global_Event
        mov eax, esi
        pop edi
        pop esi
        pop ebx
        ret

%endif

; u32 vmm_priority_event(u32 boost, u32 vm, u32 flags, u32 ref, void *func, u32 timeout)
global _vmm_priority_event
_vmm_priority_event:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        mov eax, [ebp+8]
        mov ebx, [ebp+12]
        mov ecx, [ebp+16]
        mov edx, [ebp+20]
        mov esi, [ebp+24]
        mov edi, [ebp+28]
        VMMCALL SVC_Call_Priority_VM_Event
        mov eax, esi
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

%ifndef WIN9X
; Call_When_Idle takes the recurring callback in ESI.
global _vmm_install_idle
_vmm_install_idle:
        pushad
        mov esi, _thk_idle
        VMMCALL SVC_Call_When_Idle
        popad
        ret

; Get_Crit_Section_Status returns carry set when the section is owned.
global _vmm_crit_owned
_vmm_crit_owned:
        pushad
        VMMCALL SVC_Get_Crit_Section_Status
        popad
        setc al
        movzx eax, al
        ret
%else
; void vmm_heap_free(void *p)
global _vmm_heap_free
_vmm_heap_free:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword 0
        push dword [ebp+8]
        VMMCALL SVC__HeapFree
        add esp, 8
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; Configuration Manager (Windows 95/98/ME) services: C functions, arguments copied through
%macro CMWRAP 3
global %1
%1:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
%assign i %3
%rep %3
        push dword [ebp + 4 + 4*i]
%assign i i-1
%endrep
        int 20h
        dd (0x33 << 16) | %2
        add esp, 4*%3
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
%endmacro

CMWRAP _cm_get_version, 0, 0
CMWRAP _cm_locate_devnode, 2, 3
CMWRAP _cm_get_parent, 3, 3
CMWRAP _cm_get_child, 4, 3
CMWRAP _cm_get_sibling, 5, 3
CMWRAP _cm_get_device_id, 7, 4
CMWRAP _cm_create_devnode, 11, 4
CMWRAP _cm_remove_subtree, 13, 2
CMWRAP _cm_register_device_driver, 14, 4
CMWRAP _cm_register_enumerator, 15, 3
CMWRAP _cm_call_at_appy_time, 78, 3
CMWRAP _cm_setup_devnode, 52, 2
CMWRAP _cm_get_devnode_status, 54, 4
CMWRAP _cm_get_alloc_log_conf, 59, 3
CMWRAP _cm_read_registry_value, 62, 7
CMWRAP _cm_write_registry_value, 63, 7
CMWRAP _cm_set_private_problem, 80, 3

; VMM registry services (C convention, VMM 4.0): arguments copied through
%macro REGWRAP 3
global %1
%1:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
%assign i %3
%rep %3
        push dword [ebp + 4 + 4*i]
%assign i i-1
%endrep
        int 20h
        dd 00010000h | %2
        add esp, 4*%3
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
%endmacro

REGWRAP _vmm_reg_open, 148h, 3
REGWRAP _vmm_reg_close, 149h, 1
REGWRAP _vmm_reg_enum, 14Ch, 4
REGWRAP _vmm_reg_delete_value, 14Fh, 2
REGWRAP _vmm_reg_query, 151h, 6

; void mmdevldr_register(u32 dn, void *handler, u32 ref): MMDEVLDR_Register_Device_Driver
; (EAX devnode, EBX configuration handler, ECX reference data)
global _mmdevldr_register
_mmdevldr_register:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        mov eax, [ebp+8]
        mov ebx, [ebp+12]
        mov ecx, [ebp+16]
        int 20h
        dd 044A0000h
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; CM_Call_At_Appy_Time callback: C function with the reference data on the stack
extern _vxd_appy
global _thk_appy
_thk_appy:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        cld
        push dword [ebp+8]
        call _vxd_appy
        add esp, 4
        xor eax, eax            ; CR_SUCCESS
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; CONFIGMG calls the enumerator handler as a C function
extern _vxd_cmenum
global _thk_cmenum
_thk_cmenum:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        cld
        push dword [ebp+24]
        push dword [ebp+20]
        push dword [ebp+16]
        push dword [ebp+12]
        push dword [ebp+8]
        call _vxd_cmenum
        add esp, 20
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; CONFIGMG calls the configuration handler as a C function
extern _vxd_cmconfig
global _thk_cmconfig
_thk_cmconfig:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        cld
        push dword [ebp+24]
        push dword [ebp+20]
        push dword [ebp+16]
        push dword [ebp+12]
        push dword [ebp+8]
        call _vxd_cmconfig
        add esp, 20
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
%endif

; nested execution helpers: all take the client register pointer (crs) last
%macro NESTWRAP 2
global %1
%1:
        push ebp
        push ebx
        mov ebp, [esp+12]
        VMMCALL SVC_Get_Cur_VM_Handle
        VMMCALL %2
        pop ebx
        pop ebp
        ret
%endmacro

%ifdef WIN9X
NESTWRAP _vmm_begin_nest, SVC_Begin_Nest_Exec
%endif
NESTWRAP _vmm_begin_nest_v86, SVC_Begin_Nest_V86_Exec
NESTWRAP _vmm_end_nest, SVC_End_Nest_Exec
%ifdef WIN9X
NESTWRAP _vmm_resume_exec, SVC_Resume_Exec

; void vmm_far_call(u32 seg, u32 off, void *crs)
global _vmm_far_call
_vmm_far_call:
        push ebp
        push ebx
        mov ecx, [esp+12]
        mov edx, [esp+16]
        mov ebp, [esp+20]
        VMMCALL SVC_Get_Cur_VM_Handle
        VMMCALL SVC_Simulate_Far_Call
        pop ebx
        pop ebp
        ret

%endif

; void vmm_exec_int(u32 n, void *crs)
global _vmm_exec_int
_vmm_exec_int:
        push ebp
        push ebx
        mov eax, [esp+12]
        mov ebp, [esp+16]
        VMMCALL SVC_Get_Cur_VM_Handle
        VMMCALL SVC_Exec_Int
        pop ebx
        pop ebp
        ret

; void vmm_save_client(void *buf, void *crs) / vmm_restore_client(void *buf, void *crs)
global _vmm_save_client
_vmm_save_client:
        push ebp
        push edi
        mov edi, [esp+12]
        mov ebp, [esp+16]
        VMMCALL SVC_Save_Client_State
        pop edi
        pop ebp
        ret

global _vmm_restore_client
_vmm_restore_client:
        push ebp
        push esi
        mov esi, [esp+12]
        mov ebp, [esp+16]
        VMMCALL SVC_Restore_Client_State
        pop esi
        pop ebp
        ret

; void vmm_begin_crit(void) / vmm_end_crit(void)
global _vmm_begin_crit
_vmm_begin_crit:
        push ecx
        mov ecx, 1              ; Block_Svc_Ints
        VMMCALL SVC_Begin_Critical_Section
        pop ecx
        ret

global _vmm_end_crit
_vmm_end_crit:
        VMMCALL SVC_End_Critical_Section
        ret

; u64-free cpu helpers
global _cpu_rdtsc_lo
_cpu_rdtsc_lo:
        rdtsc
        ret
%endif
