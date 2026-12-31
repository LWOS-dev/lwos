#include "arch/cc.h"
#include "resman.h"

void *memset(void *dst, int value, size_t n) {
    BYTE *p = dst;
    while (n--)
        *p++ = (BYTE)value;
    return dst;
}
void *memmove(void *dst, const void *src, size_t n) {
    BYTE *d = dst;
    const BYTE *s = src;
    if ((DWORD)d <= (DWORD)s)
        return memcpy(dst, src, n);
    while (n) {
        --n;
        d[n] = s[n];
    }
    return dst;
}
int memcmp(const void *left, const void *right, size_t n) {
    const BYTE *a = left, *b = right;
    while (n--) {
        if (*a != *b)
            return *a - *b;
        a++;
        b++;
    }
    return 0;
}
void net_assert(void) {
    rm_task_exit(RM_ERR_FORMAT);
    __builtin_trap();
}
u32_t sys_now(void) { return rm_uptime_ms(); }
