#if defined(FLAT_PATH)
#include "src/i2c/i2chid/i2cif.h"
typedef struct i2c_bus_if_v2 ForwardedType;
#elif defined(BUS_PATH)
#include "src/i2c/i2chidnt/i2cbus.h"
typedef I2C_BUS ForwardedType;
#elif defined(LEGACY_PATH)
#include "src/host/nt/i2cif.h"
typedef PLAT_I2C_ACQUIRE_REPLY ForwardedType;
#elif defined(WDM_PATH)
#include "src/host/nt/wdm/wdmi2c.h"
typedef PLAT_I2C_INTERFACE ForwardedType;
#else
#error Select one compatibility entry point
#endif

typedef char forwarded_type_is_complete[sizeof(ForwardedType) > 0 ? 1 : -1];
