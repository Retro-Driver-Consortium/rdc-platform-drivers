/*
 * platpm.h - the power management entries the modules add for record 0002,
 * section 5 (Power), and the host calls around a system sleep: before the
 * devices power down I2cHidSuspend, and on wake I2cHidResume.
 *
 * I2cHidInit, I2cHidService and I2cHidShutdown are declared in WINUSB's
 * winusbnt.h, which the host reduces; these new entries go here so that they
 * do not sit in a header another lane is cutting.
 */

#ifndef PLATPM_H
#define PLATPM_H

/* Read-only PCI inventory is independent of which functions the host claims. */
void    I2cPciInventoryBegin(void);
BOOLEAN I2cPciMatch(ULONG Id, ULONG Class);
void    I2cPciRemember(UCHAR Bus, UCHAR Dev, UCHAR Fn);

/* i2chid.c */
void    I2cHidSuspend(void);
void    I2cHidResume(void);

#endif
