#include <stddef.h>

#define CHECK(name, test) typedef char check_##name[(test) ? 1 : -1]
#define RECORD(name, type, bytes, alignment) \
    struct align_##name { char pad; type value; }; \
    CHECK(name##_size, sizeof(type) == (bytes)); \
    CHECK(name##_alignment, offsetof(struct align_##name, value) == (alignment))
#define FIELD(type, member, offset) \
    CHECK(type##_##member, offsetof(type, member) == (offset))
#define SLOT(type, member, index) FIELD(type, member, 8 + (index) * sizeof(void *))
#define PTR_BYTES (sizeof(void *))
#define NATIVE(x86, x64) (PTR_BYTES == 4 ? (x86) : (x64))
