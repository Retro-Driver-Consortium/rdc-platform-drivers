#ifdef BASELINE_I2C
#include "i2cbus.h"
#else
#pragma pack(push, 1)
#include "i2c/nt/i2cbus.h"
struct pack_probe { char pad; int value; };
#pragma pack(pop)
#endif

#include "i2c_layout.h"
CHECK(i2c_bus_version, I2C_BUS_VERSION == 1);
CHECK(i2c_ok, I2C_OK == 0);
CHECK(i2c_pending, I2C_PENDING == 1);
CHECK(i2c_idle, I2C_IDLE == 2);
CHECK(i2c_deferred, I2C_DEFERRED == 3);
CHECK(i2c_nack, I2C_NACK == -20);
CHECK(i2c_err, I2C_ERR == -21);
CHECK(i2c_timeout, I2C_TIMEOUT == -22);
CHECK(i2c_not_ready, I2C_NOT_READY == -23);
CHECK(i2c_no_target, I2C_NO_TARGET == -24);
CHECK(i2c_denied, I2C_DENIED == -25);
CHECK(i2c_wake_failed, I2C_WAKE_FAILED == -26);

CHECK(i2c_fallback, I2C_FALLBACK == -1);

CHECK(i2c_sta, I2C_STA == 0);
CHECK(i2c_crs, I2C_CRS == 1);
CHECK(i2c_dsm, I2C_DSM == 2);
CHECK(i2c_ps0, I2C_PS0 == 3);
CHECK(i2c_ps3, I2C_PS3 == 4);
CHECK(i2c_ini, I2C_INI == 5);

CHECK(i2c_gpio_interrupt, I2C_GPIO_INTERRUPT == 0);
CHECK(i2c_gpio_reset_assert, I2C_GPIO_RESET_ASSERT == 1);
CHECK(i2c_gpio_reset_release, I2C_GPIO_RESET_RELEASE == 2);
CHECK(i2c_gpio_has_reset, I2C_GPIO_HAS_RESET == 3);

CHECK(i2c_poll_collect, I2C_POLL_COLLECT == 0);
CHECK(i2c_poll_start, I2C_POLL_START == 1);
CHECK(i2c_poll_drain, I2C_POLL_DRAIN == 2);

#ifndef BASELINE_I2C
CHECK(pack_restored, offsetof(struct pack_probe, value) == 1);
#endif
RECORD(AML_I2C_RES, AML_I2C_RES, 80, 4);
FIELD(AML_I2C_RES, Addr, 0);
FIELD(AML_I2C_RES, Speed, 4);
FIELD(AML_I2C_RES, BadSource, 8);
FIELD(AML_I2C_RES, Ctrl, 9);
FIELD(AML_I2C_RES, Ctrl4, 74);
RECORD(AML_GPIO_RES, AML_GPIO_RES, 44, 2);
FIELD(AML_GPIO_RES, Pin, 0);
FIELD(AML_GPIO_RES, IsInt, 2);
FIELD(AML_GPIO_RES, ActiveLow, 3);
FIELD(AML_GPIO_RES, Level, 4);
FIELD(AML_GPIO_RES, Shared, 5);
FIELD(AML_GPIO_RES, Ctrl, 6);
FIELD(AML_GPIO_RES, Ctrl4, 38);
RECORD(AML_CRS, AML_CRS, 748, 4);
FIELD(AML_CRS, NI2c, 0);
FIELD(AML_CRS, I2c, 4);
FIELD(AML_CRS, NGpio, 324);
FIELD(AML_CRS, Gpio, 328);
FIELD(AML_CRS, NMem, 680);
FIELD(AML_CRS, MemBase, 684);
FIELD(AML_CRS, MemLen, 716);
RECORD(I2C_METHOD_RESULT, I2C_METHOD_RESULT, 752, 8);
FIELD(I2C_METHOD_RESULT, Sta, 0);
FIELD(I2C_METHOD_RESULT, Crs, 0);
FIELD(I2C_METHOD_RESULT, DescriptorRegister, 0);
RECORD(I2C_TARGET_INFO, I2C_TARGET_INFO, 52, 2);
FIELD(I2C_TARGET_INFO, Address, 0);
FIELD(I2C_TARGET_INFO, Fast, 1);
FIELD(I2C_TARGET_INFO, RegisterCount, 2);
FIELD(I2C_TARGET_INFO, Registers, 4);
FIELD(I2C_TARGET_INFO, Name, 12);
RECORD(I2C_METHOD, I2C_METHOD, 4, 4);
RECORD(I2C_GPIO_OP, I2C_GPIO_OP, 4, 4);
RECORD(I2C_POLL_OP, I2C_POLL_OP, 4, 4);
RECORD(I2C_BUS, I2C_BUS, NATIVE(60, 112), PTR_BYTES);
FIELD(I2C_BUS, Size, 0);
FIELD(I2C_BUS, Version, 4);
SLOT(I2C_BUS, Reference, 0);
SLOT(I2C_BUS, Release, 1);
SLOT(I2C_BUS, Inventory, 2);
SLOT(I2C_BUS, Open, 3);
SLOT(I2C_BUS, Close, 4);
SLOT(I2C_BUS, Write, 5);
SLOT(I2C_BUS, Read, 6);
SLOT(I2C_BUS, WriteRead, 7);
SLOT(I2C_BUS, Evaluate, 8);
SLOT(I2C_BUS, Gpio, 9);
SLOT(I2C_BUS, Poll, 10);
SLOT(I2C_BUS, State, 11);
SLOT(I2C_BUS, Attached, 12);
