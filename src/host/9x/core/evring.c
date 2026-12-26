/* evring.c - writer for the DOS input event ring (record 0006, section 4.3). */
#include "evring.h"

#define SOURCE_LIMIT 8
#define MOTION_RESERVE 4

struct ring_source {
    unsigned char id;
    unsigned char buttons;
    unsigned char keyboard;
};

static volatile struct win_event_ring *ring;
static struct ring_source sources[SOURCE_LIMIT];
static unsigned int source_count, resync_pending, resync_next;

void ring_init(volatile struct win_event_ring *block, unsigned short count)
{
    unsigned int i;

    ring = block;
    source_count = resync_pending = resync_next = 0;
    if (!ring) return;

    ring->version = WIN_RING_VERSION;
    ring->header_size = WIN_RING_HEADER;
    ring->entry_size = WIN_RING_ENTRY;
    ring->count = count;
    ring->generation = 0;
    ring->flags = 0;
    ring->lost = 0;
    ring->tail = 0;
    /* The resident block is zero-filled before INIT. Head belongs to the reader. */
    for (i = 0; i < sizeof(ring->padding); ++i) ring->padding[i] = 0;
    ring->signature = WIN_RING_SIGNATURE;
}

static int writable(void)
{
    return ring && !(ring->flags & WIN_RING_RESET);
}

static unsigned int slots_free(void)
{
    unsigned int head = ring->head;
    unsigned int tail = ring->tail;
    unsigned int count = ring->count;

    /* Leave one slot vacant to distinguish full from empty. */
    if (count < 2) return 0;
    return (head > tail ? head : head + count) - tail - 1;
}

static void publish(const struct win_event_entry *entry)
{
    volatile struct win_event_entry *entries =
        (volatile struct win_event_entry *)((volatile unsigned char *)ring + WIN_RING_HEADER);
    unsigned short tail = ring->tail;

    entries[tail] = *entry;
    if (++tail == ring->count) tail = 0;
    ring->tail = tail;
}

static unsigned int source_index(unsigned char id)
{
    unsigned int i;

    for (i = 0; i < source_count; ++i)
        if (sources[i].id == id) return i;

    if (source_count == SOURCE_LIMIT) {
        if (writable()) ++ring->lost;
        return SOURCE_LIMIT;
    }
    sources[i].id = id;
    sources[i].buttons = 0;
    sources[i].keyboard = 0;
    if (resync_pending || (ring->flags & WIN_RING_RESET)) resync_pending |= 1U << i;
    ++source_count;
    return i;
}

static void put(const struct win_event_entry *entry, unsigned int source, int priority)
{
    if (slots_free() > (priority ? 0 : MOTION_RESERVE)) {
        publish(entry);
        return;
    }
    ++ring->lost;
    if (!priority) return;

    if (!(ring->flags & WIN_RING_OVERFLOW)) resync_pending = (1U << source_count) - 1;
    resync_pending |= 1U << source;
    ring->flags |= WIN_RING_OVERFLOW;
}

void ring_put_pointer(unsigned char source, int absolute, unsigned short x, unsigned short y,
                      signed char wheel, signed char hwheel, unsigned char buttons)
{
    struct win_event_entry entry = {0};
    unsigned int index;
    int changed;

    if (!ring) return;
    index = source_index(source);
    if (index == SOURCE_LIMIT) return;

    changed = buttons != sources[index].buttons;
    sources[index].buttons = buttons;
    if (!writable()) return;
    entry.kind = absolute ? WIN_RING_ABS : WIN_RING_REL;
    entry.source = source;
    entry.buttons = buttons;
    entry.x = x;
    entry.y = y;
    entry.wheel = wheel;
    entry.hwheel = hwheel;
    put(&entry, index, changed);
}

void ring_put_key(unsigned char source, unsigned short code, unsigned char flags)
{
    struct win_event_entry entry = {0};
    unsigned int index;

    if (!ring) return;
    index = source_index(source);
    if (index == SOURCE_LIMIT) return;

    sources[index].keyboard = 1;
    if (!writable()) return;
    entry.kind = WIN_RING_KEY;
    entry.source = source;
    entry.flags = flags & (WIN_RING_KEY_BREAK | WIN_RING_KEY_EXTENDED);
    entry.buttons = sources[index].buttons;
    entry.key = code;
    put(&entry, index, 1);
}

void ring_tick(void)
{
    struct win_event_entry entry = {0};
    if (!writable() || !resync_pending) return;

    entry.kind = WIN_RING_RESYNC;
    /* Continue at the next source when a tick runs out of room. A source
       that drops another transition waits its turn again. */
    while (resync_pending && slots_free()) {
        unsigned int i = resync_next;

        if (++resync_next == source_count) resync_next = 0;
        if (!(resync_pending & (1U << i))) continue;
        entry.source = sources[i].id;
        entry.buttons = sources[i].buttons;
        entry.flags = sources[i].keyboard ? WIN_RING_ALL_KEYS_UP : 0;
        publish(&entry);
        resync_pending &= ~(1U << i);
    }
    if (!resync_pending) ring->flags &= ~WIN_RING_OVERFLOW;
}

void ring_resume(void)
{
    unsigned int i;

    if (!ring) return;

    /* Publish the reset request before changing the generation. The DOS
       thunk serializes writer calls and the reader runs after it returns. */
    ring->flags |= WIN_RING_RESET;
    ++ring->generation;
    /* A resync reports all keys up for every known keyboard. */
    for (i = 0; i < source_count; ++i) sources[i].buttons = 0;
    resync_pending = (1U << source_count) - 1;
    resync_next = 0;
}
