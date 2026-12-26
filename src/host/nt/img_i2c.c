/*
 * img_i2c.c - DesignWare I2C controllers for NT 3.1-4.0.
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
    PlatScan(Drv, FALSE);
    I2cControllerInit();
}

static void Service(BOOLEAN Boot)
{
    (void)Boot;
    I2cControllerService();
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
