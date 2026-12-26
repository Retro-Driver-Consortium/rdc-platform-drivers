static void eisaid(u32 v, char *out)
{
    /* compressed EISA id (big endian bytes in the AML dword) */
    u8 b0 = (u8)v, b1 = (u8)(v >> 8), b2 = (u8)(v >> 16), b3 = (u8)(v >> 24);
    static const char hx[] = "0123456789ABCDEF";
    out[0] = (char)('@' + ((b0 >> 2) & 0x1F));
    out[1] = (char)('@' + (((b0 & 3) << 3) | (b1 >> 5)));
    out[2] = (char)('@' + (b1 & 0x1F));
    out[3] = hx[b2 >> 4];
    out[4] = hx[b2 & 15];
    out[5] = hx[b3 >> 4];
    out[6] = hx[b3 & 15];
    out[7] = 0;
}

/* Name (xxxx, value): the string or EISA id */
static int name_id(const u8 *p, const u8 *end, char *out)
{
    if (p < end && *p == 0x0D) {
        int i;
        for (i = 0; i < 8 && p + 1 + i < end && p[1 + i]; i++) out[i] = (char)p[1 + i];
        out[i] = 0;
        return 1;
    }
    if (p + 5 <= end && *p == 0x0C) {
        eisaid(*(const u32 *)(p + 1), out);
        return 1;
    }
    return 0;
}
