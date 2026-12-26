/* The entire method must be one Return of a single encoded operand.
   The caller decides which operand types are valid for the field. */
static const u8 *acpi_single_return(const u8 *body, const u8 *end)
{
    if (end - body > 1 && body[0] == 0xa4 &&
        acpi_aml_arg(body + 1, end, "", 0) == end) return body + 1;
    return NULL;
}
