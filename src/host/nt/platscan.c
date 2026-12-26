/*
 * platscan.c - I2C PCI inventory and probe for platnt.sys and plati2c.sys.
 * The combined image retains its PciReloc 2 boot-wide move.
 */

#include "ntdrv.h"
#include "platpm.h"
#include "gpio.h"
#include "i2cctrl.h"
#include "platclaim.h"

void PlatScan(PDRIVER_OBJECT Drv, BOOLEAN Combined)
{
    ULONG bus, dev, fn;
    ULONG mode;

    /* with I2cHid off no I2C function is claimed or moved (I2cPciProbe would only
       return), so a driver loaded later finds it as the firmware left it */
    mode = Combined ? OsGetConfig("I2cHid", 1) : 1;
    I2cControllerSetMode(mode);

    PlatClaimSetDriver(Drv);
    GpioSetClaim(PlatClaimGpioWindow);
    if (Combined && OsGetConfig("PciReloc", 1) == 2) {
        UsbPciRelocateAll();
    }

    I2cPciInventoryBegin();
    for (bus = 0; bus < 256; bus++) {
        for (dev = 0; dev < 32; dev++) {
            for (fn = 0; fn < 8; fn++) {
                ULONG id = OsPciRead((UCHAR)bus, (UCHAR)dev, (UCHAR)fn, 0, 4);
                ULONG cls;

                if (id == 0xFFFFFFFF || id == 0) {
                    if (fn == 0) {
                        break;
                    }
                    continue;
                }
                cls = OsPciRead((UCHAR)bus, (UCHAR)dev, (UCHAR)fn, 8, 4) >> 8;

                if (mode != 0) {
                    UCHAR b = (UCHAR)bus, d = (UCHAR)dev, f = (UCHAR)fn;
                    BOOLEAN match = I2cPciMatch(id, cls);

                    /* Inventory includes controllers whose claims fail and
                       class 0C80 controllers which have no probe here. */
                    if (match || (cls >> 8) == 0x0C80) I2cPciRemember(b, d, f);
                    if (match && PlatClaimFunction(Drv, b, d, f, 0x1000)) {
                        I2cPciProbe(b, d, f, id, cls);
                    }
                }

                if (fn == 0 && !(OsPciRead((UCHAR)bus, (UCHAR)dev, 0, 0x0E, 1) & 0x80)) {
                    break;
                }
            }
        }
    }
}
