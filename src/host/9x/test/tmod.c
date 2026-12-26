/* The same flat module is linked at each test base. The suffix identifies
   which image ran. All effects leave through the actual import slots. */
#include "core.h"
#include "i2cif.h"
#include "winmod.h"
#include "tmodwire.h"

extern void *(PLATMOD_CALL *test_kmalloc)(u32);
extern void (PLATMOD_CALL *test_kfree)(void *);
extern void (PLATMOD_CALL *test_log)(const char *, ...);
extern void (PLATMOD_CALL *test_delay)(u32);
extern u32 (PLATMOD_CALL *test_ms)(void);
extern const u32 *test_opts;
extern const struct i2c_bus_if *test_bus;
extern void (PLATMOD_CALL *test_pointer)(u8, int, u16, u16, s8, s8, u8);
extern void (PLATMOD_CALL *test_key)(u8, u16, u8);

#if TEST_MODULE == 2
extern const struct test_caps *test_caps;
extern const volatile struct plat_peer_slot *test_peer;
#endif

static void note(char phase)
{
    test_log("%c%c", phase, '0' + TEST_MODULE);
}

static void attach(u32 owner)
{
    if (owner == 0xA8) note('A');
}

const struct i2c_client test_client = { attach, NULL, NULL, NULL, NULL };

int PLATMOD_CALL tmod_init(void)
{
    void *memory = test_kmalloc(16);
    if (!memory) return 1;
    test_kfree(memory);
    test_delay(2);
    if (test_ms() != 73 || test_bus->version != I2C_IF_VERSION) return 1;
#if TEST_MODULE == 2
    if (!test_caps || test_caps->version != 0x0123 || test_caps->size != 8 ||
        test_caps->word != 0x8000006eUL || !test_peer ||
        test_peer->signature != 0x52454550UL || test_peer->version != 1 ||
        test_peer->size != 24 || test_peer->owner || test_peer->linear ||
        test_peer->length || test_peer->generation) return 1;
#endif
    note('I');
    return (*test_opts & OPT_NOI2C) != 0;
}

void PLATMOD_CALL tmod_irq(void)
{
    note('Q');
}

void PLATMOD_CALL tmod_poll(void)
{
    note('P');
#if TEST_MODULE == 2
    if (test_caps->version != 0x0123 || test_caps->size != 8 ||
        test_caps->word != 0x8000006eUL) note('C');
    if (!(test_peer->generation & 1)) {
        if (test_peer->owner == TEST_PEER_OWNER && test_peer->length >= 16) {
            volatile u32 *p = (volatile u32 *)test_peer->linear;
            if (p[0] != TEST_PEER_READ) note('E');
            p[1] = TEST_PEER_WRITE;
            p[2] = test_peer->generation;
        } else if (!test_peer->owner && (test_peer->linear || test_peer->length)) {
            note('E');
        }
    }
#endif
    test_pointer(TEST_MODULE, 1, 1234, 5678, 0, 0, 1);
    test_key(TEST_MODULE, 0x31, 0);
}

void PLATMOD_CALL tmod_shutdown(void)
{
    note('S');
}

void PLATMOD_CALL tmod_resume(void)
{
    note('R');
}
