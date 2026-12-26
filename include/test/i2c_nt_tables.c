#if defined(BASELINE_I2C)
#ifdef USB_WDM
#include "wdmi2c.h"
#else
#include "i2cif.h"
#endif
#elif defined(USB_WDM)
#include "i2c/nt/wdmi2c.h"
#else
#include "i2c/nt/i2cif.h"
#endif

struct _I2C_TARGET { int marker; };
static I2C_TARGET fixture_target = { 17 };
unsigned int fixture_seen;

static void TEST_NT_CALL reference(void) { fixture_seen |= 1U; }
static void TEST_NT_CALL release(void) { fixture_seen |= 2U; }

static int TEST_NT_CALL inventory(int *controllers, int *candidates, BOOLEAN *fallback)
{
    *controllers = 2;
    *candidates = 3;
    *fallback = TRUE;
    return I2C_OK;
}

static int TEST_NT_CALL open(int controller, int candidate, UCHAR address,
                             I2C_TARGET **target, I2C_TARGET_INFO *info)
{
    if (controller != 1 || candidate != I2C_FALLBACK || address != 0x2c)
        return I2C_NO_TARGET;
    *target = &fixture_target;
    info->Address = address;
    info->Registers[0] = 0x1234;
    return I2C_OK;
}

static void TEST_NT_CALL close(I2C_TARGET *target)
{
    if (target == &fixture_target)
        fixture_seen |= 4U;
}

static int TEST_NT_CALL write(I2C_TARGET *target, const UCHAR *buf, ULONG len)
{
    return target == &fixture_target && len == 1 && buf[0] == 0x4d ? I2C_OK : I2C_ERR;
}

static int TEST_NT_CALL read(I2C_TARGET *target, BOOLEAN fast, UCHAR *buf, ULONG len)
{
    if (target != &fixture_target || !fast || len != 1)
        return I2C_ERR;
    buf[0] = 0x6a;
    return I2C_OK;
}

static int TEST_NT_CALL write_read(I2C_TARGET *target, BOOLEAN fast,
                                   const UCHAR *out, ULONG out_len,
                                   UCHAR *in, ULONG in_len)
{
    if (write(target, out, out_len) != I2C_OK)
        return I2C_ERR;
    return read(target, fast, in, in_len);
}

static int TEST_NT_CALL evaluate(I2C_TARGET *target, I2C_METHOD method,
                                 I2C_METHOD_RESULT *result)
{
    if (target != &fixture_target)
        return I2C_NO_TARGET;
    switch (method) {
    case I2C_STA:
        result->Sta = ((ULONGLONG)1 << 32) | 15;
        return I2C_OK;
    case I2C_CRS:
        result->Crs.NI2c = 1;
        result->Crs.I2c[0].Addr = 0x2c;
        result->Crs.MemLen[7] = 0x9876;
        return I2C_OK;
    case I2C_DSM:
        result->DescriptorRegister = 0x4321;
        return I2C_OK;
    default:
        return I2C_ERR;
    }
}

static int TEST_NT_CALL gpio(I2C_TARGET *target, I2C_GPIO_OP op, BOOLEAN *value)
{
    if (target != &fixture_target || op != I2C_GPIO_HAS_RESET)
        return I2C_ERR;
    *value = TRUE;
    return I2C_OK;
}

static int TEST_NT_CALL poll(I2C_TARGET *target, I2C_POLL_OP op, UCHAR *buf, ULONG len)
{
    return op == I2C_POLL_COLLECT ? read(target, TRUE, buf, len) : I2C_IDLE;
}

static int TEST_NT_CALL state(I2C_TARGET *target)
{
    return target == &fixture_target ? I2C_OK : I2C_NO_TARGET;
}

static void TEST_NT_CALL attached(I2C_TARGET *target)
{
    if (target == &fixture_target)
        fixture_seen |= 8U;
}

#define NATIVE_BUS { sizeof(I2C_BUS), I2C_BUS_VERSION, reference, release, \
                     inventory, open, close, write, read, write_read, evaluate, \
                     gpio, poll, state, attached }
#if defined(USB_WDM) && !defined(TEST_NATIVE_SLOTS_ONLY)
static void NTAPI interface_reference(PVOID context)
{
    if (context == &fixture_target)
        fixture_seen |= 16U;
}

static void NTAPI interface_dereference(PVOID context)
{
    if (context == &fixture_target)
        fixture_seen |= 32U;
}

const PLAT_I2C_INTERFACE fixture_interface = {
    { sizeof(PLAT_I2C_INTERFACE), PLAT_I2C_PNP_VERSION, &fixture_target,
      interface_reference, interface_dereference },
    1, I2C_FALLBACK, NATIVE_BUS
};
#else
const I2C_BUS fixture_native = NATIVE_BUS;
#endif
