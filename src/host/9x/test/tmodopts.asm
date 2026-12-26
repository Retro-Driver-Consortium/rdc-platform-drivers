bits 32
segment _TEXT public class=CODE use32 align=4

global _test_mod_next, _test_mod_constants
; int __cdecl test_mod_next(const char **cursor, char *name, unsigned *list)
_test_mod_next:
        push esi
        push edi
        push ebx
        mov ecx, [esp+16]
        mov edi, [esp+20]
        mov ebx, [esp+24]
        mov esi, [ecx]
        mov edx, [ebx]
        call mod_next
        mov [ecx], esi
        mov [ebx], edx
        pop ebx
        pop edi
        pop esi
        ret

%include "winmod.inc"
%include "modopts.inc"

align 4
_test_mod_constants:
        dd MOD_SIGNATURE, MOD_BASE, MOD_BYTES
