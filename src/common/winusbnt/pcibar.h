/*
 * pcibar.h - validate a memory BAR against the mapping kept across sleep.
 * The mapped address is below 4 GB, so a 64-bit BAR's high dword is zero.
 */

#ifndef PCIBAR_H
#define PCIBAR_H

/* Restore a cleared BAR and enable decoding as one operation. */
static BOOLEAN EnablePciMem(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, ULONG Bar,
                            ULONG Cmd, ULONG Set, ULONG Clear)
{
    BOOLEAN wide = (BOOLEAN)((Bar & 6) == 4);
    ULONG current = OsPciRead(Bus, Dev, Fn, Off, 4);
    ULONG high = wide ? OsPciRead(Bus, Dev, Fn, Off + 4, 4) : 0;
    ULONG quiet = 6UL | Clear, actual;
    BOOLEAN restore = (BOOLEAN)(current != Bar || high != 0);

    if (Cmd == 0xFFFF) return FALSE;
    /* Firmware can clear either dword. Leave every other assignment alone. */
    if (current != Bar && current != 0xFFFFFFFFUL && (current & ~0xFUL) != 0) return FALSE;
    if (high != 0 && high != 0xFFFFFFFFUL) return FALSE;

    if (restore) {
        OsPciWrite(Bus, Dev, Fn, 4, Cmd & ~quiet, 2);
        /* Clearing command policy bits can take effect on the final write.
           Only memory decoding and bus mastering must be off for the BAR. */
        if (OsPciRead(Bus, Dev, Fn, 4, 2) & 6) goto command;
        if (current != Bar) OsPciWrite(Bus, Dev, Fn, Off, Bar, 4);
        if (high != 0) OsPciWrite(Bus, Dev, Fn, Off + 4, 0, 4);
        if (OsPciRead(Bus, Dev, Fn, Off, 4) != Bar ||
            (wide && OsPciRead(Bus, Dev, Fn, Off + 4, 4) != 0)) goto rollback;
    }
    OsPciWrite(Bus, Dev, Fn, 4, (Cmd | Set) & ~Clear, 2);
    actual = OsPciRead(Bus, Dev, Fn, 4, 2);
    if (actual != 0xFFFF && (actual & Set) == Set && !(actual & Clear)) return TRUE;
    if (!restore) goto command;
    if (actual & 6) {
        OsPciWrite(Bus, Dev, Fn, 4, Cmd & ~quiet, 2);
        if (OsPciRead(Bus, Dev, Fn, 4, 2) & 6) goto command;
    }

rollback:
    if (current != Bar) OsPciWrite(Bus, Dev, Fn, Off, current, 4);
    if (high != 0) OsPciWrite(Bus, Dev, Fn, Off + 4, high, 4);
command:
    OsPciWrite(Bus, Dev, Fn, 4, Cmd, 2);
    return FALSE;
}

/* Restore D0 before checking the BAR or touching the controller. */
static BOOLEAN RestorePciD0(UCHAR Bus, UCHAR Dev, UCHAR Fn, UCHAR Pm)
{
    ULONG state;

    if (!Pm) return TRUE;
    state = OsPciRead(Bus, Dev, Fn, Pm + 4, 2);
    if (!(state & 3)) return TRUE;
    if (state == 0xFFFF) return FALSE;
    OsPciWrite(Bus, Dev, Fn, Pm + 4, state & ~0x8003UL, 2); /* preserve PME status */
    OsSleepMs(10);
    return (BOOLEAN)((OsPciRead(Bus, Dev, Fn, Pm + 4, 2) & 3) == 0);
}

#endif
