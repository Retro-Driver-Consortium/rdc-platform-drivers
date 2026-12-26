/* hostopt.c - the host's option table. The DEVICE= line tail of the DOS driver (winstor.asm
   copies it, upper cased, to the control block's option string and passes it through
   core_params.rsv[1]) is parsed into the control block bits; the VxD reads the same string
   from the registry Options value or the [PLATDRV] section of SYSTEM.INI (wired later).
   Options: /NOI2C /NOSMB /NOTP /NOPS2 /NOKBC /NORELOC /ALL4G /D /COM1 /S. */
#include "core.h"
#include "hostopt.h"

/* the token equals name, case-insensitive, exactly or followed by ':' (its value) */
static int opt_eq(const char *t, const char *name)
{
    while (*name) {
        u8 a = (u8)*t++, b = (u8)*name++;
        if (a >= 'a' && a <= 'z') a -= 0x20;
        if (a != b) return 0;
    }
    return *t == 0 || *t == ':';
}

void hostopt_parse(const char *s)
{
    char tok[24];
    const char *p = s;
    if (!p) return;
    for (;;) {
        int l = 0;
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (!*p) break;
        if (*p == '/' || *p == '-') p++;
        while (*p && *p != ' ' && *p != '\t' && *p != ',' && l < (int)sizeof(tok) - 1)
            tok[l++] = *p++;
        tok[l] = 0;
        if (!tok[0]) continue;
        if (opt_eq(tok, "NOI2C")) cb->opts |= OPT_NOI2C;
        else if (opt_eq(tok, "NOSMB")) cb->opts2 |= OPT2_NOSMB;
        else if (opt_eq(tok, "NOTP")) cb->opts2 |= OPT2_NOTP;
        else if (opt_eq(tok, "NOPS2")) cb->opts2 |= OPT2_NOPS2;
        else if (opt_eq(tok, "NOKBC")) cb->opts |= OPT_NOKBC;
        else if (opt_eq(tok, "NORELOC")) cb->opts2 |= OPT2_NORELOC;
        else if (opt_eq(tok, "ALL4G")) cb->opts2 |= OPT2_ALL4G;
        else if (opt_eq(tok, "D")) cb->opts |= OPT_DEBUG;
        else if (opt_eq(tok, "COM1")) cb->opts |= OPT_COM1;
        else if (opt_eq(tok, "S")) cb->opts |= OPT_SCREEN;
    }
}
