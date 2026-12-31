#ifndef LW_SESSION_H
#define LW_SESSION_H
#include "stdint.h"
enum { SESSION_IDLE, SESSION_QUEUED, SESSION_LOADING, SESSION_STARTING,
       SESSION_READY, SESSION_FAILED, SESSION_EXITED };
typedef struct {
    DWORD request, state, slot, task;
    int code, foreground, wanted;
    DWORD owner, epoch;
} SESSION_INFO;
typedef struct {
    int (*launch)(DWORD slot, PDWORD request);
    int (*query)(DWORD request, SESSION_INFO *info);
    int (*ready)(void);
    DWORD (*begin)(void); /* display epoch, or zero if not granted */
    void (*end)(int presented);
    int (*role)(void);
} SESSION_OPS;
enum { SESSION_NONE, SESSION_TTY, SESSION_GHOST };
#endif
