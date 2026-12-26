#include "plat_types.h"

/* A leading byte makes each scalar's alignment visible in the struct size. */
#define CHECK_SCALAR(type, width) \
    struct align_##type { char prefix; type value; }; \
    typedef char size_##type[(sizeof(type) == (width)) ? 1 : -1]; \
    typedef char alignment_##type[ \
        (sizeof(struct align_##type) == 2 * (width)) ? 1 : -1]

CHECK_SCALAR(plat_u8, 1);
CHECK_SCALAR(plat_s8, 1);
CHECK_SCALAR(plat_u16, 2);
CHECK_SCALAR(plat_s16, 2);
CHECK_SCALAR(plat_u32, 4);
CHECK_SCALAR(plat_s32, 4);
