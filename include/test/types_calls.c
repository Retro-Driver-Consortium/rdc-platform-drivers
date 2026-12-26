#include "plat_types.h"

/* The compiler must accept both declarations as the same function type. */
PLAT_EXTERN_C plat_u32 PLAT_CALL flat_call(plat_u32 value);
extern plat_u32 TEST_CALL flat_call(plat_u32 value);

PLAT_EXTERN_C plat_u32 PLAT_NT_CALL nt_call(plat_u32 value);
extern plat_u32 TEST_NT_CALL nt_call(plat_u32 value);

plat_u32 use_calls(plat_u32 value)
{
    return nt_call(flat_call(value));
}
