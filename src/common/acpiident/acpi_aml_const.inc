/* an integer constant object at p: its encoded length, 0 when p is none */
int acpi_aml_const(const u8 *p, const u8 *end, u32 *v)
{
    if (p >= end) return 0;
    switch (*p) {
    case 0x00: *v = 0; return 1;
    case 0x01: *v = 1; return 1;
    case 0xFF: *v = 0xFFFFFFFFUL; return 1;
    case 0x0A: if (end - p < 2) return 0; *v = p[1]; return 2;
    case 0x0B: if (end - p < 3) return 0; *v = p[1] | ((u32)p[2] << 8); return 3;
    case 0x0C: if (end - p < 5) return 0; *v = *(const u32 *)(p + 1); return 5;
    case 0x0E: if (end - p < 9) return 0; *v = *(const u32 *)(p + 1); return 9;
    }
    return 0;
}

int acpi_segch(u8 c, int first)
{
    return (c >= 'A' && c <= 'Z') || c == '_' || (!first && c >= '0' && c <= '9');
}
