/* winmod.h - DOS PLATCORE flat module ABI (32-bit x86, little endian).
 *
 * The file starts with this 64-byte header. image_size is the exact file
 * length. Include initialized bytes for all static storage (including any
 * zero-filled data). Link at load_base, aligned to four bytes, with no
 * runtime relocations. Images must fit entirely within the module window.
 * All offsets are from load_base. An entry offset of zero means absent.
 * Init returns zero for success and undoes its own work on failure. The
 * other entries return void. IRQ, when declared, is a deferred check called
 * before that module's poll on each core poll, with no hardware IRQ argument.
 * All entries and imported functions use the PLATMOD_CALL convention.
 *
 * An import slot is an aligned, writable dword in the image outside the
 * header and import table. The loader fills it before init. OPTS is a
 * pointer to the read-only u32 option word. BUS_IF is the table itself,
 * with its native Watcom calling convention. The core owns ring_tick.
 * Interface 1.0 images may import services 1 to 9. Interface 1.1
 * adds a read-only capability snapshot and a read-only live peer slot.
 * The module writes evidence through the published linear address in the
 * core's mapped 4 MB conventional window, under the peer block's evidence
 * sequence word. It neither modifies the slot nor writes key state there.
 *
 * client_offset may be zero, or point to a native struct i2c_client in
 * the image. Init may fill the struct. The loader owns its bus image
 * reference and registers it once after successful init, including replay
 * of started owners. Bus callbacks cover controller lifecycle. Module
 * shutdown and resume entries cover the DOS enhanced-mode handover.
 */
#ifndef WINMOD_H
#define WINMOD_H

#include <stdint.h>

/* Open Watcom's 32-bit register calling convention (-3r). */
#define PLATMOD_CALL __watcall

#define PLAT_MOD_SIGNATURE 0x444f4d52UL /* 'RMOD' */
#define PLAT_MOD_HEADER_VERSION 1
#define PLAT_MOD_IF_MAJOR 1
#define PLAT_MOD_IF_MINOR 1
#define PLAT_MOD_HAS_IRQ 1

#define PLAT_MOD_BASE  0x80200000UL
#define PLAT_MOD_BYTES 0x00080000UL
#define PLAT_MOD_STAGE (PLAT_MOD_BASE + PLAT_MOD_BYTES)

enum {
    PLAT_SVC_KMALLOC = 1,       /* void *kmalloc(u32 size) */
    PLAT_SVC_KFREE,             /* void kfree(void *ptr) */
    PLAT_SVC_KPRINTF,           /* void kprintf(const char *format, ...) */
    PLAT_SVC_MDELAY,            /* void mdelay(u32 ms) */
    PLAT_SVC_PLAT_MS,           /* u32 plat_ms(void) */
    PLAT_SVC_OPTS,              /* const u32 * */
    PLAT_SVC_BUS_IF,            /* const struct i2c_bus_if * (i2cif.h) */
    PLAT_SVC_RING_PUT_POINTER,  /* ring_put_pointer (evring.h) */
    PLAT_SVC_RING_PUT_KEY,      /* ring_put_key (evring.h) */
    PLAT_SVC_CAPS = 10,        /* const struct plat_mod_caps * */
    PLAT_SVC_PEER = 11         /* const volatile struct plat_peer_slot * */
};

#pragma pack(push, 1)
struct plat_mod_caps {
    uint16_t version, size;
    uint32_t word;
};

/* Starts at WIN_CB_PEER in winapi.h. Copy only under an even, unchanged
 * generation. An unpublished slot has owner zero.
 * INT 2Fh AL=0Bh owner: BX holds the first two bytes of the owner string, CX
 * the last two; the dword in memory reads RDCH for the winhid owner.
 * ESI=EDI=0 clears only if (CX << 16) | BX equals the live owner or the
 * slot is empty.
 * A refused clear returns AX=FFFFh and leaves the slot unchanged. Each
 * successful clear advances the generation by two, even when the slot is
 * already empty. Only a valid identical publish by the current owner
 * preserves the generation. */
struct plat_peer_slot {
    uint32_t signature;       /* 52454550h (PEER) */
    uint16_t version, size;   /* 1, 24 */
    uint32_t owner, linear, length, generation;
};

struct winmod_header {
    uint32_t signature, header_version;
    uint16_t if_major, if_minor;
    uint32_t flags, image_size, load_base;
    uint32_t init, poll, irq, shutdown, resume;
    uint32_t imports, import_count, client_offset;
    char name[8];                    /* ASCII, space padded */
};

struct winmod_import {
    uint32_t service, slot;
};
#pragma pack(pop)

#endif
