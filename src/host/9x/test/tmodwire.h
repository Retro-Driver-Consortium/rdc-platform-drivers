/* Wire fixture declarations shared by the flat module and its host. */
#ifndef TMODWIRE_H
#define TMODWIRE_H

struct test_caps {
    u16 version, size;
    u32 word;
};

/* Allow the fixture to link against the 1.0 tree and reach its refusal. */
#if PLAT_MOD_IF_MINOR == 0
struct plat_peer_slot {
    u32 signature;
    u16 version, size;
    u32 owner, linear, length, generation;
};
#endif

#define TEST_PEER_OWNER 0x48434452UL
#define TEST_PEER_READ 0x11223344UL
#define TEST_PEER_WRITE 0x55667788UL

#endif
