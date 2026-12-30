#ifndef _LW_CONSOLE_H
#define _LW_CONSOLE_H
#include "resman.h"
/* CRT binds this EXE's stdout once. Custom lwp_main entries may bind manually.
 * Output is unbuffered; attributes belong to this EXE's BSS. The terminal's
 * shared cursor lets synchronous child EXEs continue at the current position.
 * No VGA cursor, framebuffer access or shared ABI-global stdout is involved.
 */
/* 返回字符或 VK_*；失败返回 -1。不回显。 */
static inline int console_readkey(PCLW_ENV env) {
    if (env->vi.mode==LW_VI_TTY)return env->vi.tty->readkey();
    LW_WINDOW_EVENT event;
    DWORD id = env->vi.window_id;
    for (;;) {
        int rc=rm_window_poll(id, &event);
        if (rc<0)return -1;
        if (rc==1) {
            if (event.type==LW_WINDOW_KEY)return event.value;
            continue; /* 跳过焦点通知 */
        }
        if (rm_window_wait(id)!=RM_OK)
            return -1;
    }
}
int stdio_init(PCLW_ENV env);
int stdio_set_cursor(DWORD x, DWORD y);
void stdio_get_cursor(PDWORD x, PDWORD y);
void stdio_set_attr(BYTE attr);
#endif
