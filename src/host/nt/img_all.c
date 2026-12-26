/*
 * img_all.c - legacy combined host with the I2C provider only.
 */
#include "ntdrv.h"
#include "platimg.h"
#include "i2cctrl.h"
#include "i2cif_query.h"
#include "platver.h"

ULONG UsbPollWantMs = 0;

static void Init(PDRIVER_OBJECT Drv)
{
    NtI2cLogicalInit();
    PlatScan(Drv, TRUE);
    I2cControllerInit();
}

static void Service(BOOLEAN Boot)
{
    I2cControllerService();
#ifndef USB_WDM
    if (!Boot) NtClockCheck();
#else
    (void)Boot;
#endif
}

static NTSTATUS Control(PIRP Irp)
{
    if (IoGetCurrentIrpStackLocation(Irp)->Parameters.DeviceIoControl.IoControlCode ==
        IOCTL_PLAT_I2C_QUERY)
        return NtI2cQuery(Irp, &I2cControllerBus);
    return NtI2cProviderControl(Irp);
}

const PLAT_IMAGE PlatImage = {
    PLAT_IMAGE_NAME, PLAT_FILE_VERSION_STRING, PLAT_SERVICE_NAME,
    PLAT_I2C_NAME, NULL,
    Init, Service, NULL, I2cControllerSuspend, I2cControllerResume,
    I2cControllerShutdown, NULL, Control
};
