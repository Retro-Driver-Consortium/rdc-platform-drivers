/* Offline PS/2 restore, shared with the host fixture. */

static int ps2_import_backup(const char *backup, FILE *classes, FILE *enumeration,
                             const char *data, const char *cleanup,
                             int *stand_in, int *restored, int *left, int apply)
{
    FILE *in, *out, *clear;
    int valid = 0, replay = 0;
    in = fopen(backup, "rt");
    out = fopen(data, "wb");
    clear = fopen(cleanup, "wb");
    if (in && out && clear)
        valid = ps2_prepare_import(in, out, clear, classes, enumeration, stand_in, restored, left, &replay);
    if (in) fclose(in);
    if (out && fclose(out)) valid = 0;
    if (clear && fclose(clear)) valid = 0;
    if (apply && valid && replay) valid = ps2_dos_regedit(data, NULL);
    if (apply && valid && *restored) valid = ps2_dos_regedit(cleanup, NULL);
    return valid;
}

static int ps2_import_current(const char *backup, int *stand_in, int *restored, int *left, int apply)
{
    char scratch[4][sizeof("PLATP000.$$$")];
    FILE *classes, *enumeration;
    unsigned n, acquired = 0;
    int result = 0;

    /* Reserve all four names before passing any of them to REGEDIT. */
    for (n = 0; n < 1000 && acquired < 4; n++) {
        sprintf(scratch[acquired], "PLATP%03u.$$$", n);
        if (ps2_reserve(scratch[acquired])) acquired++;
    }
    if (acquired != 4)
        warn("Could not reserve four PS/2 scratch files in SYSTEM (PLATP000.$$$ through PLATP999.$$$)%s", "");  /* DRAFT */
    else if (ps2_dos_regedit(scratch[0], PS2_CLASS_KEY "Mouse") &&
             ps2_dos_regedit(scratch[1], "HKEY_LOCAL_MACHINE\\Enum")) {
        classes = fopen(scratch[0], "rb");
        enumeration = fopen(scratch[1], "rb");
        if (classes && enumeration)
            result = ps2_import_backup(backup, classes, enumeration, scratch[2], scratch[3],
                                       stand_in, restored, left, apply);
        if (enumeration) fclose(enumeration);
        if (classes) fclose(classes);
    }
    while (acquired) {
        const char *file = scratch[--acquired];
        if (remove(file)) warn("PS/2 scratch file left in SYSTEM: %s", file);  /* DRAFT */
    }
    return result;
}
