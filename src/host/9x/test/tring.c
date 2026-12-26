/* Host tests for the DOS ring writer and a test-only version 1 reader. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "evring.h"

static struct {
    struct win_event_ring header;
    struct win_event_entry entries[WIN_RING_COUNT];
} memory;

static volatile struct win_event_ring *const ring = &memory.header;
static unsigned int checks;

struct reader {
    unsigned short generation;
    int position;
    unsigned char buttons;
    unsigned short key;
};

static void check(int ok, const char *message)
{
    ++checks;
    if (ok) return;
    printf("FAIL: %s\n", message);
    exit(1);
}

/* Return 1 for an entry, 0 for empty or absent, -1 for a reset. Overflow
   entries go through the same read path and the writer owns overflow. */
static int ring_reader_poll(struct reader *reader, struct win_event_entry *entry)
{
    const volatile unsigned char *bytes = (const volatile unsigned char *)ring;
    unsigned short head, generation;

    if (ring->signature != WIN_RING_SIGNATURE || ring->version != WIN_RING_VERSION ||
        ring->header_size < WIN_RING_HEADER || ring->entry_size < WIN_RING_ENTRY) return 0;
    generation = ring->generation;
    if ((ring->flags & WIN_RING_RESET) || generation != reader->generation) {
        memset(reader, 0, sizeof(*reader));
        reader->generation = generation;
        ring->head = 0;
        ring->tail = 0;
        ring->flags &= ~WIN_RING_RESET;
        return -1;
    }
    head = ring->head;
    if (head == ring->tail) return 0;
    *entry = *(const volatile struct win_event_entry *)
        (bytes + ring->header_size + (unsigned long)head * ring->entry_size);
    if (++head == ring->count) head = 0;
    ring->head = head;
    return 1;
}

static void start(void)
{
    memset(&memory, 0, sizeof(memory));
    ring_init(ring, WIN_RING_COUNT);
}

static void test_put_and_wrap(void)
{
    struct reader reader = {0};
    struct win_event_entry entry;
    unsigned int i;

    start();
    check(ring->signature == WIN_RING_SIGNATURE && ring->version == 1 &&
          ring->header_size == 32 && ring->entry_size == 16 && ring->count == 64,
          "header initialized");
    ring_put_pointer(9, 0, (unsigned short)-31, 51, -1, -2, 3);
    ring_put_pointer(9, 1, 65000, 64000, 0, 0, 0);
    ring_put_key(255, 0xabcd, WIN_RING_KEY_BREAK | WIN_RING_KEY_EXTENDED);
    check(ring->tail == 3 && ring->head == 0, "writer only advanced tail");
    check(ring_reader_poll(&reader, &entry) == 1 && entry.kind == WIN_RING_REL &&
          entry.source == 9 && entry.flags == 0 && entry.buttons == 3 &&
          (short)entry.x == -31 && entry.y == 51 && entry.wheel == -1 &&
          entry.hwheel == -2 && entry.key == 0 && entry.reserved == 0, "relative entry");
    check(ring_reader_poll(&reader, &entry) == 1 && entry.kind == WIN_RING_ABS &&
          entry.x == 65000 && entry.y == 64000 && entry.buttons == 0, "absolute entry");
    check(ring_reader_poll(&reader, &entry) == 1 && entry.kind == WIN_RING_KEY &&
          entry.source == 255 && entry.key == 0xabcd && entry.flags == 3 &&
          entry.buttons == 0 && entry.x == 0 && entry.y == 0 && entry.reserved == 0, "key entry");

    for (i = 0; i < 2 * WIN_RING_COUNT; ++i) {
        ring_put_key(255, (unsigned short)i, 0);
        check(ring_reader_poll(&reader, &entry) == 1 && entry.key == i, "entry in wrap order");
    }
    check(ring_reader_poll(&reader, &entry) == 0 && ring->head == 3 && ring->tail == 3,
          "both indices wrapped and the ring is empty");
    ring->signature = 0;
    ring->tail = 4;
    check(ring_reader_poll(&reader, &entry) == 0 && ring->head == 3, "reader treats missing signature as absent");
}

static void test_overflow(void)
{
    struct reader reader = {0};
    struct win_event_entry entry;
    unsigned int i;

    start();
    for (i = 0; i < 59; ++i) ring_put_pointer(11, 0, 1, 0, 0, 0, 0);
    ring_put_pointer(11, 0, 1, 0, 0, 0, 0);
    check(ring->tail == 59 && ring->lost == 1 && ring->flags == 0, "motion preserves four slots");
    ring_put_pointer(11, 0, 0, 0, 0, 0, 1);
    ring_put_key(91, 10, 0);
    ring_put_pointer(11, 0, 0, 0, 0, 0, 0);
    ring_put_key(92, 11, 0);
    check(ring->tail == 63 && ring->lost == 1, "button transitions and keys use all four slots");
    ring_put_pointer(11, 0, 0, 0, 0, 0, 4);
    ring_put_key(92, 11, WIN_RING_KEY_BREAK);
    ring_tick();
    check(ring->tail == 63 && ring->lost == 3 && ring->flags == WIN_RING_OVERFLOW,
          "full ring drops two events and leaves resync pending");

    check(ring_reader_poll(&reader, &entry) == 1 && entry.kind == WIN_RING_REL &&
          ring->flags == WIN_RING_OVERFLOW, "overflow leaves queued entries readable");
    ring_tick();
    check(ring->tail == 0 && ring->flags == WIN_RING_OVERFLOW, "one free slot queues one resync");
    for (i = 1; i < 59; ++i) check(ring_reader_poll(&reader, &entry) == 1, "queued motion remains readable");
    check(ring_reader_poll(&reader, &entry) == 1 && entry.buttons == 1, "queued press remains");
    check(ring_reader_poll(&reader, &entry) == 1 && entry.kind == WIN_RING_KEY && entry.source == 91, "first queued key remains");
    check(ring_reader_poll(&reader, &entry) == 1 && entry.buttons == 0, "queued release remains");
    check(ring_reader_poll(&reader, &entry) == 1 && entry.kind == WIN_RING_KEY && entry.source == 92, "second queued key remains");

    ring_tick();
    check(ring->flags == 0 && ring->lost == 3, "idle tick completes resync and clears overflow");
    check(ring_reader_poll(&reader, &entry) == 1 && entry.kind == WIN_RING_RESYNC &&
          entry.source == 11 && entry.buttons == 4 && entry.flags == 0, "resync carries dropped button level");
    for (i = 91; i <= 92; ++i) {
        check(ring_reader_poll(&reader, &entry) == 1 && entry.kind == WIN_RING_RESYNC &&
              entry.source == i && entry.flags == WIN_RING_ALL_KEYS_UP &&
              entry.key == 0 && entry.reserved == 0, "each keyboard gets all keys up");
    }
    check(ring_reader_poll(&reader, &entry) == 0, "one resync per source");
}

static void test_reset(void)
{
    struct reader reader = {0};
    struct win_event_entry entry;
    unsigned char saved[sizeof(memory.entries)];
    unsigned int i;

    start();
    for (i = 0; i < 6; ++i)
        ring_put_pointer((unsigned char)(20 + i), 0, 1, 0, 0, 0, 1);
    ring_put_key(23, 21, 0);
    check(ring_reader_poll(&reader, &entry) == 1, "reader advanced before resume");
    reader.position = 41;
    reader.buttons = 1;
    reader.key = 5;
    memcpy(saved, memory.entries, sizeof(saved));

    ring_resume();
    check(ring->generation == 1 && ring->flags == WIN_RING_RESET && ring->head == 1 && ring->tail == 7,
          "resume advances generation and leaves both indices alone");
    ring_put_pointer(20, 0, 0, 0, 0, 0, 2);
    ring_put_pointer(20, 0, 0, 0, 0, 0, 0);
    ring_put_pointer(22, 1, 200, 300, 0, 0, 4);
    ring_put_key(26, 21, WIN_RING_KEY_BREAK);
    ring_put_pointer(27, 0, 0, 0, 0, 0, 8);
    ring_put_key(200, 0, 0);  /* Ninth source has no slot. */
    ring_tick();
    check(memcmp(saved, memory.entries, sizeof(saved)) == 0 &&
          ring->head == 1 && ring->tail == 7 && ring->lost == 0 && ring->flags == WIN_RING_RESET,
          "writer is quiet while the reader owns the reset");
    check(ring_reader_poll(&reader, &entry) == -1 && !reader.position && !reader.buttons && !reader.key &&
          reader.generation == 1 && !ring->head && !ring->tail && !ring->flags, "reader resets itself and acknowledges");

    ring_tick();
    for (i = 0; i < 8; ++i) {
        check(ring_reader_poll(&reader, &entry) == 1 && entry.kind == WIN_RING_RESYNC &&
              entry.source == 20 + i && entry.buttons == (i == 2 ? 4 : i == 7 ? 8 : 0) &&
              entry.flags == (i == 3 || i == 6 ? WIN_RING_ALL_KEYS_UP : 0),
              "resume clears old levels and resyncs events recorded during reset");
    }
    check(ring_reader_poll(&reader, &entry) == 0, "reset discarded the old entries");
    ring_put_key(23, 123, 0);
    check(ring_reader_poll(&reader, &entry) == 1 && entry.kind == WIN_RING_KEY && entry.key == 123,
          "writer accepts events after acknowledgement");
    ring_resume();
    ring->flags &= ~WIN_RING_RESET;
    reader.position = 42;
    check(ring_reader_poll(&reader, &entry) == -1 && reader.generation == 2 &&
          !reader.position && !ring->head && !ring->tail, "changed generation also resets reader");

    start();
    reader.generation = 0;
    ring_resume();
    ring_put_pointer(9, 0, 0, 0, 0, 0, 1);
    check(ring_reader_poll(&reader, &entry) == -1, "reader acknowledges an initially empty reset");
    ring_tick();
    check(ring_reader_poll(&reader, &entry) == 1 && entry.kind == WIN_RING_RESYNC &&
          entry.source == 9 && entry.buttons == 1, "first source during reset still gets a resync");
}

/* Model the sections checked against winstor.asm by ringcheck.py. */
enum { EXT_VERSION = 2, EXT_SIZE = 3, EXT_INSTANCE = 4, EXT_TABLE = 6, EXT_SUM = 8 };
#define EXT_SIGNATURE 0x50434452UL
#define MODEL_CS 0x3579
#define MODEL_RING 0x0BA8
#define MODEL_EXT 0x0FC8

struct mux_regs {
    unsigned long eax, ebx, ecx, edx, esi, edi, ebp;
    unsigned short ds, es, flags;
};

static unsigned long get_dword(const unsigned short *field)
{
    return field[0] | ((unsigned long)field[1] << 16);
}

static void set_dword(unsigned short *field, unsigned long value)
{
    field[0] = (unsigned short)value;
    field[1] = (unsigned short)(value >> 16);
}

static void set_table(unsigned short *ext, unsigned long table)
{
    unsigned int i;
    unsigned short sum = (unsigned short)(0x4452 + 0x5043);

    set_dword(ext, 0);
    set_dword(ext + EXT_TABLE, table);
    ext[EXT_SUM] = 0;
    for (i = EXT_VERSION; i < 16; ++i) sum = (unsigned short)(sum + ext[i]);
    ext[EXT_SUM] = (unsigned short)(0U - sum);
    set_dword(ext, EXT_SIGNATURE);
}

static void load_extension(unsigned short *ext)
{
    unsigned long instance = get_dword(ext + EXT_INSTANCE) + 1;

    set_dword(ext, 0);
    set_dword(ext + EXT_INSTANCE, instance ? instance : 1);
    set_table(ext, 0);
}

static void mux_call(unsigned short *ext, struct mux_regs *r)
{
    switch (r->eax & 0xff) {
    case 0x08:
        r->edi = (r->edi & 0xffff0000UL) | MODEL_RING;
        r->es = MODEL_CS;
        break;
    case 0x09:
        r->edi = (r->edi & 0xffff0000UL) | MODEL_EXT;
        r->es = MODEL_CS;
        break;
    case 0x0a:
        set_table(ext, r->edx);
        break;
    default:
        r->eax |= 0xffff;
        return;
    }
    r->eax &= 0xffff0000UL;
}

static void check_extension(const unsigned short *ext, unsigned long instance, unsigned long table)
{
    unsigned int i;
    unsigned short sum = 0;

    for (i = 0; i < 16; ++i) sum = (unsigned short)(sum + ext[i]);
    check(get_dword(ext) == EXT_SIGNATURE && !sum, "published extension has a valid checksum");
    check(ext[EXT_VERSION] == 1 && ext[EXT_SIZE] == 32 &&
          get_dword(ext + EXT_INSTANCE) == instance && get_dword(ext + EXT_TABLE) == table,
          "published extension has the expected version, size, instance and pointer");
}

static void test_extension(void)
{
    unsigned short ext[16] = {0, 0, 1, 32};
    const struct mux_regs input = {
        0xfedcc100UL, 0x12345678UL, 0x87654321UL, 0x89abcdefUL,
        0x153789abUL, 0x3456789aUL, 0xabcdefffUL, 0x1357, 0x2468, 0x0203
    };
    struct mux_regs actual, expected;
    unsigned int fn;

    load_extension(ext);
    check_extension(ext, 1, 0);
    for (fn = 8; fn <= 11; ++fn) {
        actual = expected = input;
        actual.eax |= fn;
        expected.eax = 0xfedc0000UL;
        if (fn == 8 || fn == 9) {
            expected.es = MODEL_CS;
            expected.edi = 0x34560000UL | (fn == 8 ? MODEL_RING : MODEL_EXT);
        }
        if (fn == 11) expected.eax |= 0xffff;
        mux_call(ext, &actual);
        check(actual.eax == expected.eax && actual.ebx == expected.ebx &&
              actual.ecx == expected.ecx && actual.edx == expected.edx &&
              actual.esi == expected.esi && actual.edi == expected.edi &&
              actual.ebp == expected.ebp && actual.ds == expected.ds &&
              actual.es == expected.es && actual.flags == expected.flags,
              "multiplex results and register preservation");
        check_extension(ext, 1, fn >= 10 ? input.edx : 0);
    }
    set_table(ext, 0);
    check_extension(ext, 1, 0);
    load_extension(ext);
    check_extension(ext, 2, 0);
    set_dword(ext + EXT_INSTANCE, 0xffffffffUL);
    load_extension(ext);
    check_extension(ext, 1, 0);
}

#define VALUE(name, value) printf(#name " %lu\n", (unsigned long)(value))
#define HEADER(name, member) VALUE(WR_##name, offsetof(struct win_event_ring, member))
#define ENTRY(name, member) VALUE(WRE_##name, offsetof(struct win_event_entry, member))

static void print_layout(void)
{
    struct header_alignment { char byte; struct win_event_ring header; };

    VALUE(WIN_RING_SIGNATURE, WIN_RING_SIGNATURE);
    VALUE(WIN_RING_VERSION, WIN_RING_VERSION);
    VALUE(WIN_RING_HEADER, sizeof(struct win_event_ring));
    VALUE(WIN_RING_ENTRY, sizeof(struct win_event_entry));
    VALUE(WIN_RING_COUNT, WIN_RING_COUNT);
    VALUE(WIN_RING_RESET, WIN_RING_RESET);
    VALUE(WIN_RING_OVERFLOW, WIN_RING_OVERFLOW);
    HEADER(SIGNATURE, signature);
    HEADER(VERSION, version);
    HEADER(HEADER_SIZE, header_size);
    HEADER(ENTRY_SIZE, entry_size);
    HEADER(COUNT, count);
    HEADER(GENERATION, generation);
    HEADER(FLAGS, flags);
    HEADER(LOST, lost);
    HEADER(HEAD, head);
    HEADER(TAIL, tail);
    HEADER(PADDING, padding);
    ENTRY(KIND, kind);
    ENTRY(SOURCE, source);
    ENTRY(FLAGS, flags);
    ENTRY(BUTTONS, buttons);
    ENTRY(X, x);
    ENTRY(Y, y);
    ENTRY(WHEEL, wheel);
    ENTRY(HWHEEL, hwheel);
    ENTRY(KEY, key);
    ENTRY(RESERVED, reserved);
    check(WIN_RING_HEADER == sizeof(struct win_event_ring) && sizeof(unsigned short) == 2 &&
          !(offsetof(struct header_alignment, header) & 1) &&
          !(offsetof(struct win_event_ring, head) & 1) && !(offsetof(struct win_event_ring, tail) & 1) &&
          WIN_RING_ENTRY == sizeof(struct win_event_entry), "C size and word alignment");
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--layout") == 0) {
        print_layout();
        return 0;
    }
    test_put_and_wrap();
    test_overflow();
    test_reset();
    test_extension();
    printf("DOS event ring: %u checks passed\n", checks);
    return 0;
}
