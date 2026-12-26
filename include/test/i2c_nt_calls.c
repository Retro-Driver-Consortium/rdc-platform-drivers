#ifdef USB_WDM
#include "i2c/nt/wdmi2c.h"
extern const PLAT_I2C_INTERFACE fixture_interface;
#else
#include "i2c/nt/i2cif.h"
extern const I2C_BUS fixture_native;
#endif

#include "i2c/nt/i2cif.h"

extern unsigned int fixture_seen;
extern const PLAT_I2C_BUS fixture_logical;
extern const PLAT_I2C_ACQUIRE_REPLY fixture_nt_reply;
extern int fixture_nt_dropped;
int i2c_logical_calls(void);
#define EXPECT(test) do { if (!(test)) return __LINE__; } while (0)

/* Endpoint name and WDM interface IDs from record 0009 section 2.2. */
static const WCHAR expected_name[] = L"\\Device\\PlatI2c";
static const WCHAR endpoint_name[] = PLAT_I2C_NAME;

#ifdef USB_WDM
static const GUID expected_native_id = {0xade4dd26, 0xbec8, 0x48a5,
    {0x9e, 0xdc, 0x8c, 0x42, 0x37, 0xbc, 0xf0, 0x31}};
static const GUID expected_logical_id = {0x343fb2fe, 0x9851, 0x471e,
    {0x90, 0xe8, 0x98, 0x07, 0x8a, 0x0e, 0xf5, 0x58}};

static int same_guid(const GUID *actual, const GUID *expected)
{
    const UCHAR *a = (const UCHAR *)actual;
    const UCHAR *b = (const UCHAR *)expected;
    unsigned int i;

    for (i = 0; i < sizeof(*actual); ++i)
        if (a[i] != b[i])
            return 0;
    return 1;
}
#endif

int __cdecl i2c_entry(void)
{
#ifdef USB_WDM
    const PLAT_I2C_BUS_NT_V1 *bus = &fixture_interface.Bus;
#else
    const PLAT_I2C_BUS_NT_V1 *bus = &fixture_native;
#endif
    int controllers, candidates;
    struct { BOOLEAN value; UCHAR guard; } answer;
    I2C_TARGET *target;
    I2C_TARGET_INFO info;
    I2C_METHOD_RESULT method;
    UCHAR request = 0x4d, reply;
    unsigned int i;

    EXPECT(sizeof(endpoint_name) == sizeof(expected_name));
    for (i = 0; i < sizeof(endpoint_name) / sizeof(endpoint_name[0]); ++i)
        EXPECT(endpoint_name[i] == expected_name[i]);

#ifdef USB_WDM
    EXPECT(same_guid(&PlatI2cInterfaceId, &expected_native_id));
    EXPECT(same_guid(&PlatI2cLogicalInterfaceId, &expected_logical_id));
    fixture_interface.Header.InterfaceReference(fixture_interface.Header.Context);
    EXPECT(fixture_interface.Controller == 1 && fixture_interface.Candidate == I2C_FALLBACK);
#endif
    bus->Reference();
    answer.guard = 0x5b;
    EXPECT(bus->Inventory(&controllers, &candidates, &answer.value) == I2C_OK);
    EXPECT(controllers == 2 && candidates == 3 && answer.value && answer.guard == 0x5b);
    EXPECT(bus->Open(1, I2C_FALLBACK, 0x2c, &target, &info) == I2C_OK);
    EXPECT(target && info.Address == 0x2c && info.Registers[0] == 0x1234);
    EXPECT(bus->Write(target, &request, 1) == I2C_OK);
    EXPECT(bus->Read(target, TRUE, &reply, 1) == I2C_OK && reply == 0x6a);
    reply = 0;
    EXPECT(bus->WriteRead(target, TRUE, &request, 1, &reply, 1) == I2C_OK && reply == 0x6a);
    EXPECT(bus->Evaluate(target, I2C_STA, &method) == I2C_OK);
    EXPECT(method.Sta == (((ULONGLONG)1 << 32) | 15));
    EXPECT(bus->Evaluate(target, I2C_CRS, &method) == I2C_OK);
    EXPECT(method.Crs.NI2c == 1 && method.Crs.I2c[0].Addr == 0x2c &&
           method.Crs.MemLen[7] == 0x9876);
    EXPECT(bus->Evaluate(target, I2C_DSM, &method) == I2C_OK);
    EXPECT(method.DescriptorRegister == 0x4321);
    answer.value = FALSE;
    EXPECT(bus->Gpio(target, I2C_GPIO_HAS_RESET, &answer.value) == I2C_OK);
    EXPECT(answer.value && answer.guard == 0x5b);
    reply = 0;
    EXPECT(bus->Poll(target, I2C_POLL_COLLECT, &reply, 1) == I2C_OK && reply == 0x6a);
    EXPECT(bus->State(target) == I2C_OK);
    bus->Attached(target);
    bus->Close(target);
    bus->Release();
#ifdef USB_WDM
    fixture_interface.Header.InterfaceDereference(fixture_interface.Header.Context);
    EXPECT(fixture_seen == 63);
#else
    EXPECT(fixture_seen == 15);
#endif
    EXPECT(i2c_logical_calls() == 0);
    EXPECT(fixture_nt_reply.Bus == &fixture_logical);
    fixture_nt_reply.Drop(fixture_nt_reply.Bus);
    EXPECT(fixture_nt_dropped == 1);
    return 0;
}
