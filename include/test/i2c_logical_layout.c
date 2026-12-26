#pragma pack(push, 1)
#include "plat_i2c_bus.h"
struct pack_probe { char pad; int value; };
#pragma pack(pop)

#include "i2c_layout.h"
CHECK(plat_i2c_bus_version, PLAT_I2C_BUS_VERSION == 1);

CHECK(plat_i2c_ok, PLAT_I2C_OK == 0);
CHECK(plat_i2c_pending, PLAT_I2C_PENDING == 1);
CHECK(plat_i2c_idle, PLAT_I2C_IDLE == 2);
CHECK(plat_i2c_deferred, PLAT_I2C_DEFERRED == 3);
CHECK(plat_i2c_nack, PLAT_I2C_NACK == -20);
CHECK(plat_i2c_err, PLAT_I2C_ERR == -21);
CHECK(plat_i2c_timeout, PLAT_I2C_TIMEOUT == -22);
CHECK(plat_i2c_not_ready, PLAT_I2C_NOT_READY == -23);
CHECK(plat_i2c_no_target, PLAT_I2C_NO_TARGET == -24);
CHECK(plat_i2c_denied, PLAT_I2C_DENIED == -25);
CHECK(plat_i2c_wake_failed, PLAT_I2C_WAKE_FAILED == -26);
CHECK(plat_i2c_unsupported, PLAT_I2C_UNSUPPORTED == -27);

CHECK(plat_i2c_method_sta, PLAT_I2C_METHOD_STA == 0);
CHECK(plat_i2c_method_ps0, PLAT_I2C_METHOD_PS0 == 1);
CHECK(plat_i2c_method_ps3, PLAT_I2C_METHOD_PS3 == 2);
CHECK(plat_i2c_method_ini, PLAT_I2C_METHOD_INI == 3);

CHECK(plat_i2c_gpio_interrupt, PLAT_I2C_GPIO_INTERRUPT == 0);
CHECK(plat_i2c_gpio_reset_assert, PLAT_I2C_GPIO_RESET_ASSERT == 1);
CHECK(plat_i2c_gpio_reset_release, PLAT_I2C_GPIO_RESET_RELEASE == 2);
CHECK(plat_i2c_gpio_has_reset, PLAT_I2C_GPIO_HAS_RESET == 3);

CHECK(plat_i2c_poll_collect, PLAT_I2C_POLL_COLLECT == 0);
CHECK(plat_i2c_poll_start, PLAT_I2C_POLL_START == 1);
CHECK(plat_i2c_poll_drain, PLAT_I2C_POLL_DRAIN == 2);

CHECK(plat_i2c_speed_standard, PLAT_I2C_SPEED_STANDARD == 0);
CHECK(plat_i2c_speed_fast, PLAT_I2C_SPEED_FAST == 1);

CHECK(plat_i2c_provenance_firmware, PLAT_I2C_PROVENANCE_FIRMWARE == 0);
CHECK(plat_i2c_provenance_probed, PLAT_I2C_PROVENANCE_PROBED == 1);

CHECK(plat_i2c_cap_sta, PLAT_I2C_CAP_STA == 0x01);
CHECK(plat_i2c_cap_ps0, PLAT_I2C_CAP_PS0 == 0x02);
CHECK(plat_i2c_cap_ps3, PLAT_I2C_CAP_PS3 == 0x04);
CHECK(plat_i2c_cap_ini, PLAT_I2C_CAP_INI == 0x08);
CHECK(plat_i2c_cap_interrupt, PLAT_I2C_CAP_INTERRUPT == 0x10);
CHECK(plat_i2c_cap_reset, PLAT_I2C_CAP_RESET == 0x20);

CHECK(pack_restored, offsetof(struct pack_probe, value) == 1);
RECORD(PLAT_I2C_TARGET, PLAT_I2C_TARGET, 4, 4);
RECORD(PLAT_I2C_CANDIDATE, PLAT_I2C_CANDIDATE, 24, 4);
FIELD(PLAT_I2C_CANDIDATE, Id, 0);
FIELD(PLAT_I2C_CANDIDATE, Owner, 4);
FIELD(PLAT_I2C_CANDIDATE, Generation, 8);
FIELD(PLAT_I2C_CANDIDATE, Address, 12);
FIELD(PLAT_I2C_CANDIDATE, Speed, 13);
FIELD(PLAT_I2C_CANDIDATE, Provenance, 14);
FIELD(PLAT_I2C_CANDIDATE, RegisterCount, 15);
FIELD(PLAT_I2C_CANDIDATE, Registers, 16);
RECORD(PLAT_I2C_TARGET_INFO, PLAT_I2C_TARGET_INFO, 12, 2);
FIELD(PLAT_I2C_TARGET_INFO, Address, 0);
FIELD(PLAT_I2C_TARGET_INFO, Speed, 1);
FIELD(PLAT_I2C_TARGET_INFO, RegisterCount, 2);
FIELD(PLAT_I2C_TARGET_INFO, Capabilities, 3);
FIELD(PLAT_I2C_TARGET_INFO, Registers, 4);
RECORD(PLAT_I2C_BUS, PLAT_I2C_BUS, NATIVE(60, 112), 4);
FIELD(PLAT_I2C_BUS, Size, 0);
FIELD(PLAT_I2C_BUS, Version, 4);
SLOT(PLAT_I2C_BUS, Reference, 0);
SLOT(PLAT_I2C_BUS, Release, 1);
SLOT(PLAT_I2C_BUS, Inventory, 2);
SLOT(PLAT_I2C_BUS, Open, 3);
SLOT(PLAT_I2C_BUS, Close, 4);
SLOT(PLAT_I2C_BUS, Write, 5);
SLOT(PLAT_I2C_BUS, Read, 6);
SLOT(PLAT_I2C_BUS, WriteRead, 7);
SLOT(PLAT_I2C_BUS, Evaluate, 8);
SLOT(PLAT_I2C_BUS, Gpio, 9);
SLOT(PLAT_I2C_BUS, Poll, 10);
SLOT(PLAT_I2C_BUS, State, 11);
SLOT(PLAT_I2C_BUS, Attached, 12);

#ifdef PLAT_I2C_NATIVE_NT
CHECK(native_alias_size, sizeof(PLAT_I2C_BUS_NT_V1) == sizeof(I2C_BUS));
#endif
