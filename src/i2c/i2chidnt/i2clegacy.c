/*
 * i2clegacy.c - combined host adapter. The table is linked into the same
 * image and no name lookup, file reference or IOCTL is required.
 */
#include "i2cctrl.h"
#include "i2chid.h"
#include "platpm.h"

static BOOLEAN LegacyReference;

void I2cHidInit(void)
{
    I2cControllerInit();
    if (!LegacyReference) {
        I2cControllerBus.Reference();
        LegacyReference = TRUE;
    }
    I2cHidStart(&I2cControllerBus);
}

void I2cHidShutdown(void)
{
    I2cHidStop();
    if (LegacyReference) I2cControllerBus.Release();
    LegacyReference = FALSE;
    I2cControllerShutdown();
}

void I2cHidSuspend(void)
{
    I2cHidClientSuspend();
    I2cControllerSuspend();
}

void I2cHidResume(void)
{
    I2cControllerResume();
    I2cHidClientResume();
}

int I2cHidDescribe(int Index, char *Buf, int Size)
{
    int controllers = I2cControllerCount();

    if (Index < controllers) return I2cControllerDescribe(Index, Buf, Size);
    return I2cHidDescribeDevice(Index - controllers, Buf, Size);
}

BOOLEAN I2cHidInfo(int Index, UCHAR *Kind, char *Name, int NameSize, char *Detail, int DetailSize)
{
    int controllers = I2cControllerCount();

    if (Index < controllers)
        return I2cControllerInfo(Index, Kind, Name, NameSize, Detail, DetailSize);
    return I2cHidDeviceInfo(Index - controllers, Kind, Name, NameSize, Detail, DetailSize);
}
