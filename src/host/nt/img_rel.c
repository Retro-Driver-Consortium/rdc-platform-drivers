/*
 * img_rel.c - opt-in global PCI relocation at NT boot.
 */
#include "ntdrv.h"
#include "platimg.h"
#include "platver.h"

ULONG UsbPollWantMs = 0;

static void Init(PDRIVER_OBJECT Drv)
{
    (void)Drv;
    if (OsGetConfig("PciReloc", 0) == 2) {
        UsbPciRelocateAll();
    }
}

const PLAT_IMAGE PlatImage = {
    PLAT_IMAGE_NAME, PLAT_FILE_VERSION_STRING, PLAT_SERVICE_NAME,
    NULL, NULL,
    Init, NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
