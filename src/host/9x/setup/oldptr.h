/* oldptr.h - legacy pointer detection and the installer completion hint. */
#ifndef OLDPTR_H
#define OLDPTR_H

#include <string.h>
#include "winfix.h"

static int old_mouse_value(const char *value)
{
    return !stricmp(base(value), "platmou.drv");
}

/* Windows 1.x/2.x: the backup PLATINST made when it linked PLATMO12.DRV. */
static int old_wpb_present(const char *dir, unsigned ver, int (*in_dir_fn)(const char *, const char *))
{
    return in_dir_fn(dir, ver == 0x0100 ? "WIN100.WPB" : "WIN200.WPB");
}

static const char *install_hint(int win9x_box, int nowin)
{
    return win9x_box && !nowin ? "Install the drivers from Device Manager (see above)."
                             : "Restart the computer to load it.";
}

#endif
