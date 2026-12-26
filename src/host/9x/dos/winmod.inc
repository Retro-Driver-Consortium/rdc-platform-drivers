; DOS side of the PLATCORE module window and optional header extension.
FN_LOADMOD      equ 11
MOD_SIGNATURE   equ 444F4D52h
MOD_BASE        equ 80200000h
MOD_BYTES       equ 80000h
MOD_BACKING     equ 2 * MOD_BYTES
