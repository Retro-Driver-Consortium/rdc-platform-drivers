/* tscdiv.h - the DOS core's and PLAT.386's arithmetic on the time stamp counter, with no
   call to a compiler helper (no clib3r module in PLATCORE.BIN and PLAT.386).
   Include it once in an image, after core.h. */
#ifndef PLAT_TSCDIV_H
#define PLAT_TSCDIV_H

u32 rdcu_div64(u64 n, u32 d);
u32 rdcu_muldiv(u32 a, u32 b, u32 c);
#include "rdcuqdiv.c"

/* the low 32 bits of ticks / per_ms: the millisecond count wraps and does not stick
   at 2^32 - 1, which is where rdcu_div64 alone would hold it */
static u32 tsc_ms(u64 ticks, u32 per_ms)
{
    rdcu_u64 x;
    x.v = ticks;
    if (per_ms) x.w[1] %= per_ms;
    return rdcu_div64(x.v, per_ms);
}

/* A time stamp counter rate that cannot be right is refused: under 10 MHz (the slowest
   processor with a counter runs at 60 MHz) or over 20 GHz. */
#define TSC_KHZ_MIN 10000UL
#define TSC_KHZ_MAX 20000000UL

#endif
