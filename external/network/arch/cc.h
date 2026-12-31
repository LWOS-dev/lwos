#ifndef LWOS_LWIP_CC
#define LWOS_LWIP_CC
#define LWIP_NO_STDDEF_H 1
#define LWIP_NO_STDINT_H 1
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_LIMITS_H 1
#define LWIP_NO_CTYPE_H 1
#define INT_MAX 2147483647
#define NULL ((void *)0)
typedef unsigned int size_t, mem_ptr_t, u32_t;
typedef int s32_t;
typedef int ptrdiff_t;
typedef unsigned short u16_t;
typedef short s16_t;
typedef unsigned char u8_t;
typedef signed char s8_t;
#define LWIP_PLATFORM_DIAG(x) ((void)0)
void net_assert(void) __attribute__((noreturn));
#define LWIP_PLATFORM_ASSERT(x) net_assert()
#include "mem.h"
#include "string.h"
void *memset(void *, int, size_t);
void *memmove(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
#endif
