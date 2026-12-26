/* evring.h - DOS core's single, serialized event writer. */
#ifndef EVRING_H
#define EVRING_H

#include "winring.h"

/* The caller supplies an aligned header followed by count entries. INIT runs
   before the reader can attach. At most eight distinct source IDs per load. */
void ring_init(volatile struct win_event_ring *ring, unsigned short count);
void ring_put_pointer(unsigned char source, int absolute, unsigned short x, unsigned short y,
                      signed char wheel, signed char hwheel, unsigned char buttons);
void ring_put_key(unsigned char source, unsigned short code, unsigned char flags);
void ring_tick(void);
void ring_resume(void);

#endif
