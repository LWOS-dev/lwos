#ifndef RM_SESSION_H
#define RM_SESSION_H
#include "../../../lib/include/session.h"
extern const SESSION_OPS session_ops;
int session_init(DWORD tty);
int session_enabled(void);
void session_hotkey(int slot);
int session_gone(DWORD id,int code);
void session_inherit(DWORD parent,DWORD id);
void session_reaped(DWORD id);
int session_graphical(DWORD id);
int session_input(DWORD id);
int session_worker_start(int (*entry)(PCLW_ENV),PDWORD id);
void resman_route_input(DWORD id);
void resman_tty_discard(void);
#endif
