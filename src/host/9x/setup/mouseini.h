/* SYSTEM.INI mouse edits for Windows 95/98/ME, also used by the host test. */

#if defined(UNINST) || defined(WINFIX_TEST)
/* Restore Windows' PS/2 mouse driver (VMOUSE with MSMOUSE.VXD). */
static void vmouse_remove(TEXT *t, const char *unused)
{
    char cur[VMAX], old[VMAX];
    int current, saved;
    (void)unused;

    current = ini_find(t, "386Enh", "mouse", cur);
    if (current == -2 || (current >= 0 && strstr(strlwr(cur), "msmouse")))
        return;
    saved = ini_find(t, SAVESEC, "Old386Mouse", old);
    if (saved == -2)
        return;
    if (saved == -1 || !old[0]) {
        if (current < 0 || stricmp(cur, "*vmd") ||
            ini_find(t, "boot", "mouse.drv", old) < 0 || stricmp(old, "platmou.drv"))
            return;
        strcpy(old, "*vmouse, msmouse.vxd");
    }
    ini_set(t, "386Enh", "mouse", old);
    printf("  [386Enh] mouse=%s\n", old);
}
#endif
