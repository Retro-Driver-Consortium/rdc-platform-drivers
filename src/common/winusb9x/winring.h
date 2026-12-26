/* winring.h - DOS event ring shared by 16- and 32-bit Open Watcom code. */
#ifndef WINRING_H
#define WINRING_H

#define WIN_RING_SIGNATURE  0x52434452UL /* bytes R D C R */
#define WIN_RING_VERSION    0x0001
#define WIN_RING_HEADER     0x0020
#define WIN_RING_ENTRY      0x0010
#define WIN_RING_COUNT      0x0040       /* PLATDRV resident entry count */
#define WIN_RING_RESET      0x0001
#define WIN_RING_OVERFLOW   0x0002

#define WIN_RING_REL        0
#define WIN_RING_ABS        1
#define WIN_RING_KEY        2
#define WIN_RING_RESYNC     3

/* Source ID of the platform in-tree I2C pointer, the only source this writer uses. */
#define WIN_RING_SRC_PLAT_I2C  0x10  /* retired DOS platform writer */
#define WIN_RING_SRC_MOD_I2C   0x11  /* DOS I2C module */

#define WIN_RING_KEY_BREAK     0x01
#define WIN_RING_KEY_EXTENDED  0x02
#define WIN_RING_ALL_KEYS_UP   0x01 /* kind RESYNC only */

#pragma pack(push, 4)
struct win_event_ring {
    unsigned long signature;
    unsigned short version;
    unsigned short header_size;
    unsigned short entry_size;
    unsigned short count;
    unsigned short generation;
    unsigned short flags;
    unsigned long lost;
    unsigned short head;
    unsigned short tail;
    unsigned char padding[8];
};

struct win_event_entry {
    unsigned char kind;
    unsigned char source;
    unsigned char flags;
    unsigned char buttons;
    unsigned short x; /* s16 delta for REL, u16 coordinate for ABS */
    unsigned short y;
    signed char wheel;
    signed char hwheel;
    unsigned short key;
    unsigned long reserved;
};
#pragma pack(pop)

#endif
