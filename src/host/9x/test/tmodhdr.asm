; Header and import slots for the two Watcom-linked flat test modules.
bits 32
segment _HDR public class=CODE use32 align=4
segment _DATA public class=DATA use32 align=4
segment _END public class=ZZEND use32 align=4

extern tmod_init_, tmod_poll_, tmod_irq_, tmod_shutdown_, tmod_resume_
extern _test_client

segment _HDR
        db 'RMOD'
        dd 1
        dw 1, TEST_IF_MINOR
        dd 1
        dd image_end - TEST_BASE
        dd TEST_BASE
        dd tmod_init_ - TEST_BASE, tmod_poll_ - TEST_BASE
        dd tmod_irq_ - TEST_BASE, tmod_shutdown_ - TEST_BASE, tmod_resume_ - TEST_BASE
        dd imports - TEST_BASE, 9+2*TEST_IF_MINOR, _test_client - TEST_BASE
        db 'TESTMOD '

align 4
imports:
%macro svc 2
        dd %1, _test_%2 - TEST_BASE
%endmacro
        svc 1, kmalloc
        svc 2, kfree
        svc 3, log
        svc 4, delay
        svc 5, ms
        svc 6, opts
        svc 7, bus
        svc 8, pointer
        svc 9, key
%if TEST_IF_MINOR
        svc 10, caps
        svc 11, peer
%endif

segment _DATA
%macro slot 1
global _test_%1
_test_%1: dd 0
%endmacro
        slot kmalloc
        slot kfree
        slot log
        slot delay
        slot ms
        slot opts
        slot bus
        slot pointer
        slot key
%if TEST_IF_MINOR
        slot caps
        slot peer
%endif

segment _END
        db 0                            ; materialize end in the raw file
image_end:
