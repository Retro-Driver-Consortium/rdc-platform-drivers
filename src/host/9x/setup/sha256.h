#ifndef PLAT_SETUP_SHA256_H
#define PLAT_SETUP_SHA256_H

/* SHA-256 over byte streams, for the installer's file identity checks. */
typedef struct {
    unsigned long state[8], length;
    unsigned used;
    unsigned char block[64];
} S2Sha256;

void s2_sha256_init(S2Sha256 *);
void s2_sha256_feed(S2Sha256 *, const void *, unsigned);
void s2_sha256_finish(S2Sha256 *, unsigned char [32]);

#endif
