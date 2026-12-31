#ifndef LW_SESSION_MODEL_H
#define LW_SESSION_MODEL_H
#include "stdint.h"
enum { SESSION_COUNT=8 };
typedef struct {
    DWORD base, overlay, generation;
} SESSION_SLOT;
typedef struct {
    SESSION_SLOT slot[SESSION_COUNT];
    int fgconsole, wantconsole;
    DWORD wanted_generation, owner, epoch;
} SESSION_SET;

static inline DWORD session_top(const SESSION_SET *set,int n) {
    if ((unsigned)n>=SESSION_COUNT) return 0;
    const SESSION_SLOT *s=&set->slot[n];
    return s->overlay ? s->overlay : s->base;
}
static inline void session_set_host(SESSION_SET *set,int n,int overlay,DWORD id) {
    SESSION_SLOT *s=&set->slot[n];
    if (overlay) s->overlay=id;
    else s->base=id;
    if (!session_top(set,n)) s->generation++;
}
static inline void session_request(SESSION_SET *set,int n) {
    if (!session_top(set,n)) return;
    set->wantconsole=n==set->fgconsole ? -1 : n;
    set->wanted_generation=set->slot[n].generation;
}
static inline int session_target(const SESSION_SET *set) {
    int n=set->wantconsole;
    if (session_top(set,n) && set->slot[n].generation==set->wanted_generation) return n;
    if (session_top(set,set->fgconsole)) return set->fgconsole;
    for (int i=0;i<SESSION_COUNT;i++) if (session_top(set,i)) return i;
    return -1;
}
static inline void session_commit(SESSION_SET *set,int n) {
    set->wantconsole=-1;
    set->fgconsole=n;
    set->owner=session_top(set,n);
    set->epoch++;
}
static inline int session_expired(DWORD now,DWORD deadline) {
    return (int)(now-deadline)>=0;
}
#endif
