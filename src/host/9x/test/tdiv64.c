/* tdiv64.c - core\tscdiv.h against the compiler's own 64-bit arithmetic. */
#include <stdio.h>
#include "core.h"
#include "tscdiv.h"

static unsigned failures;

static void check(int ok, const char *what, u32 a, u32 b, u32 c)
{
    if (ok) return;
    if (failures++ < 8) printf("FAIL: %s %08lx %08lx %08lx\n", what, a, b, c);
}

static u32 seed = 0x12345678UL;
static u32 next(void)
{
    u32 v;
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    v = seed >> (seed % 29);        /* small and large values alike */
    return v;
}

int main(void)
{
    static const u32 edge[] = { 1, 2, 3, 1193, 11932UL, 0x7FFFFFFFUL, 0x80000000UL,
                                0xFFFFFFFEUL, 0xFFFFFFFFUL, 10000UL, 3000000UL };
    u32 i, a, b, c, hi, lo;
    u64 n, q;
    for (i = 0; i < 200000UL; i++) {
        a = next(); b = next(); c = next();
        if (i < 1331UL) {
            a = edge[i % 11]; b = edge[i / 11 % 11]; c = edge[i / 121];
        }
        if (!c) c = 1;
        n = (u64)a * b;
        q = n / c;
        check(rdcu_muldiv(a, b, c) == (q > 0xFFFFFFFFUL ? 0xFFFFFFFFUL : (u32)q), "muldiv", a, b, c);
        hi = a; lo = b;
        n = ((u64)hi << 32) | lo;
        q = n / c;
        check(rdcu_div64(n, c) == (q > 0xFFFFFFFFUL ? 0xFFFFFFFFUL : (u32)q), "div64", hi, lo, c);
        check(tsc_ms(n, c) == (u32)q, "tsc_ms", hi, lo, c);
    }
    /* 50 days at 3 GHz: the millisecond count has passed 2^32 and goes on */
    n = (u64)3000000UL * 4320000000.0;
    check(tsc_ms(n, 3000000UL) == (u32)(n / 3000000UL), "tsc_ms wrap", (u32)(n >> 32), (u32)n, 3000000UL);
    check(tsc_ms(n, 0) == 0, "tsc_ms by zero", 0, 0, 0);
    if (failures) {
        printf("tdiv64: FAIL (%u)\n", failures);
        return 1;
    }
    printf("tdiv64: PASS\n");
    return 0;
}
