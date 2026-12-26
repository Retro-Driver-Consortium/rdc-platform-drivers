/* PkgLength: total length (from its first byte), *n = encoding bytes */
static u32 pkglen(const u8 *p, int *n)
{
    int k = p[0] >> 6, i;
    u32 len;
    if (!k) {
        *n = 1;
        return p[0] & 0x3F;
    }
    len = p[0] & 0x0F;
    for (i = 0; i < k; i++) len |= (u32)p[1 + i] << (4 + 8 * i);
    *n = k + 1;
    return len;
}
