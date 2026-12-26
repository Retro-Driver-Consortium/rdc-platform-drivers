#include <string.h>
#include "sha256.h"

static unsigned long rotate_right(unsigned long value, unsigned bits)
{
    return (value >> bits) | (value << (32 - bits));
}

static void sha256_block(S2Sha256 *hash)
{
    static const unsigned long constants[64] = {
        0x428a2f98UL, 0x71374491UL, 0xb5c0fbcfUL, 0xe9b5dba5UL,
        0x3956c25bUL, 0x59f111f1UL, 0x923f82a4UL, 0xab1c5ed5UL,
        0xd807aa98UL, 0x12835b01UL, 0x243185beUL, 0x550c7dc3UL,
        0x72be5d74UL, 0x80deb1feUL, 0x9bdc06a7UL, 0xc19bf174UL,
        0xe49b69c1UL, 0xefbe4786UL, 0x0fc19dc6UL, 0x240ca1ccUL,
        0x2de92c6fUL, 0x4a7484aaUL, 0x5cb0a9dcUL, 0x76f988daUL,
        0x983e5152UL, 0xa831c66dUL, 0xb00327c8UL, 0xbf597fc7UL,
        0xc6e00bf3UL, 0xd5a79147UL, 0x06ca6351UL, 0x14292967UL,
        0x27b70a85UL, 0x2e1b2138UL, 0x4d2c6dfcUL, 0x53380d13UL,
        0x650a7354UL, 0x766a0abbUL, 0x81c2c92eUL, 0x92722c85UL,
        0xa2bfe8a1UL, 0xa81a664bUL, 0xc24b8b70UL, 0xc76c51a3UL,
        0xd192e819UL, 0xd6990624UL, 0xf40e3585UL, 0x106aa070UL,
        0x19a4c116UL, 0x1e376c08UL, 0x2748774cUL, 0x34b0bcb5UL,
        0x391c0cb3UL, 0x4ed8aa4aUL, 0x5b9cca4fUL, 0x682e6ff3UL,
        0x748f82eeUL, 0x78a5636fUL, 0x84c87814UL, 0x8cc70208UL,
        0x90befffaUL, 0xa4506cebUL, 0xbef9a3f7UL, 0xc67178f2UL
    };
    unsigned long words[64], a, b, c, d, e, f, g, h;
    unsigned i;

    for (i = 0; i < 16; ++i) {
        const unsigned char *p = hash->block + i * 4;
        words[i] = (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3];
    }
    for (; i < 64; ++i) {
        unsigned long x = words[i - 15], y = words[i - 2];
        words[i] = words[i - 16] + (rotate_right(x, 7) ^ rotate_right(x, 18) ^ (x >> 3)) +
                   words[i - 7] + (rotate_right(y, 17) ^ rotate_right(y, 19) ^ (y >> 10));
    }
    a = hash->state[0]; b = hash->state[1]; c = hash->state[2]; d = hash->state[3];
    e = hash->state[4]; f = hash->state[5]; g = hash->state[6]; h = hash->state[7];
    for (i = 0; i < 64; ++i) {
        unsigned long sum_a = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
        unsigned long sum_e = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
        unsigned long majority = (a & b) ^ (a & c) ^ (b & c);
        unsigned long t = h + sum_e + ((e & f) ^ (~e & g)) + constants[i] + words[i];
        h = g; g = f; f = e; e = d + t;
        d = c; c = b; b = a; a = t + sum_a + majority;
    }
    hash->state[0] += a; hash->state[1] += b; hash->state[2] += c; hash->state[3] += d;
    hash->state[4] += e; hash->state[5] += f; hash->state[6] += g; hash->state[7] += h;
}

void s2_sha256_init(S2Sha256 *hash)
{
    static const unsigned long initial[] = {
        0x6a09e667UL, 0xbb67ae85UL, 0x3c6ef372UL, 0xa54ff53aUL,
        0x510e527fUL, 0x9b05688cUL, 0x1f83d9abUL, 0x5be0cd19UL
    };
    memcpy(hash->state, initial, sizeof(initial));
    hash->used = 0;
    hash->length = 0;
}

void s2_sha256_feed(S2Sha256 *hash, const void *data, unsigned n)
{
    const unsigned char *bytes = data;

    hash->length += n;
    while (n) {
        unsigned take = sizeof(hash->block) - hash->used;
        if (take > n)
            take = n;
        memcpy(hash->block + hash->used, bytes, take);
        hash->used += take;
        bytes += take;
        n -= take;
        if (hash->used == sizeof(hash->block)) {
            sha256_block(hash);
            hash->used = 0;
        }
    }
}

static void big_endian(unsigned char *p, unsigned long word)
{
    unsigned i;
    for (i = 0; i < 4; ++i)
        p[i] = (unsigned char)(word >> (24 - i * 8));
}

void s2_sha256_finish(S2Sha256 *hash, unsigned char digest[32])
{
    unsigned i;

    hash->block[hash->used++] = 0x80;
    if (hash->used > 56) {
        memset(hash->block + hash->used, 0, sizeof(hash->block) - hash->used);
        sha256_block(hash);
        hash->used = 0;
    }
    memset(hash->block + hash->used, 0, 56 - hash->used);
    big_endian(hash->block + 56, hash->length >> 29);
    big_endian(hash->block + 60, hash->length << 3);
    sha256_block(hash);
    for (i = 0; i < 8; ++i)
        big_endian(digest + i * 4, hash->state[i]);
}
