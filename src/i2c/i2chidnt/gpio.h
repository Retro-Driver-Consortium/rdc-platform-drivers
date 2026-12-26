/*
 * gpio.h - GPIO pads of Intel PCHs / SoCs, Bay Trail / Cherry Trail and AMD
 * FCH, for the HID over I2C code (i2chid.c): the power / reset GpioIo lines of
 * a touch pad and its GpioInt "data ready" line, and the GeneralPurposeIO
 * operation regions of _PS0 (through aml.c). Pads are read (input level) and
 * driven (output); no interrupt is taken (NT polls the pad level cheaply).
 *
 * Ported from WINAUDIO (drv/gpio.c, gpiotab.h), extended for i2chid.
 */
#ifndef GPIO_H
#define GPIO_H

typedef struct _GPIO_PIN {
    void   *Cfg;                /* pad config register VA (NULL: not resolved) */
    ULONG   Pad;
    char    Ctrl[5];
    USHORT  Pin;                /* ACPI pin number */
    UCHAR   Kind;
} GPIO_PIN;

/* resolve an ACPI pin on the controller named by its last name segment
   ("GPO0", "GPO1", ...); FALSE when the controller or pin is unknown */
BOOLEAN GpioResolvePin(const char *Ctrl4, ULONG Pin, GPIO_PIN *P);
void    GpioSet(GPIO_PIN *P, BOOLEAN High);     /* drive the pad as a GPIO output */
int     GpioGet(GPIO_PIN *P);                   /* input level 0/1, -1 unknown */
void    GpioCloseAll(void);
/* TRUE when the range lies in a window of an opened GPIO controller */
BOOLEAN GpioOwnsRange(ULONG Base, ULONG Length);

/* Default GPIO range policy when no evaluation scope names a controller. */
BOOLEAN I2cAllowAmlMemory(const void *Context, ULONGLONG Base, ULONGLONG Length);

/* Install a resource claim callback before resolving any pins. */
typedef BOOLEAN (*GPIO_CLAIM)(ULONG Base, ULONG Length);
void GpioSetClaim(GPIO_CLAIM Claim);

#endif
