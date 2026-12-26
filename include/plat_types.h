#ifndef PLAT_TYPES_H
#define PLAT_TYPES_H

#include <limits.h>

typedef unsigned char plat_u8;
typedef signed char plat_s8;
typedef unsigned short plat_u16;
typedef signed short plat_s16;

typedef char plat_check_char[
    (CHAR_BIT == 8 && UCHAR_MAX == 255 &&
     SCHAR_MIN == (-127 - 1) && SCHAR_MAX == 127) ? 1 : -1];
typedef char plat_check_short[
    (sizeof(short) == 2 && USHRT_MAX == 65535U &&
     SHRT_MIN == (-32767 - 1) && SHRT_MAX == 32767) ? 1 : -1];

#if ULONG_MAX == 4294967295UL
typedef unsigned long plat_u32;
typedef signed long plat_s32;
typedef char plat_check_long[
    (sizeof(long) == 4 && LONG_MIN == (-2147483647L - 1L) &&
     LONG_MAX == 2147483647L) ? 1 : -1];
#else
typedef unsigned int plat_u32;
typedef signed int plat_s32;
typedef char plat_check_int[
    (sizeof(int) == 4 && UINT_MAX == 4294967295UL &&
     INT_MIN == (-2147483647L - 1L) && INT_MAX == 2147483647L) ? 1 : -1];
#endif

#if defined(__WATCOMC__) && defined(__386__) && \
    (defined(__WINDOWS__) || defined(__NT__) || defined(__DOS__))
#define PLAT_WATCOM_FLAT_X86
#endif

#if defined(_WIN32) || defined(PLAT_WATCOM_FLAT_X86)
typedef char plat_check_native_int[
    (sizeof(int) == 4 && UINT_MAX == 4294967295UL &&
     INT_MIN == (-2147483647L - 1L) && INT_MAX == 2147483647L) ? 1 : -1];
#endif

/* Fixtures may predefine either macro to select an emulated convention. */
#ifndef PLAT_NT_CALL
#if (defined(_MSC_VER) && defined(_M_IX86)) || \
    (defined(PLAT_WATCOM_FLAT_X86) && defined(__NT__))
#define PLAT_NT_CALL __stdcall
#else
#define PLAT_NT_CALL
#endif
#endif

#ifndef PLAT_CALL
#if defined(PLAT_WATCOM_FLAT_X86)
#define PLAT_CALL __watcall
#elif defined(_MSC_VER) && defined(_M_IX86)
#define PLAT_CALL __stdcall
#else
#define PLAT_CALL
#endif
#endif

#undef PLAT_WATCOM_FLAT_X86

#ifdef __cplusplus
#define PLAT_EXTERN_C extern "C"
#else
#define PLAT_EXTERN_C extern
#endif

#endif /* PLAT_TYPES_H */
