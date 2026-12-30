#ifndef LW_TTY_H
#define LW_TTY_H
#include "stdint.h"

enum { TTY_COLS=80, TTY_ROWS=25, TTY_CELLS=TTY_COLS*TTY_ROWS,
       TTY_QUEUE=128, TTY_LOCAL_INPUT=1 };
typedef struct {
    DWORD cursor;
    DWORD cols, rows, capacity; /* capacity in cells */
    WORD *cells; /* low byte glyph, high byte text attribute */
} TTY_SCREEN;

/* One persistent TTY0. An attachment is task-bound and expires on detach.
 * feed/read carry decoded keys. read returns 1, 0 (empty), or an RM error.
 * Output is independent of input, including echo. */
typedef struct {
    int (*attach)(DWORD flags, PDWORD handle);
    int (*detach)(DWORD handle);
    int (*feed)(DWORD handle, int key);
    int (*read)(DWORD handle, int *key);
    int (*write)(DWORD handle, PCSTR bytes, DWORD length, BYTE attr);
    int (*clear)(DWORD handle, BYTE attr);
    int (*snapshot)(DWORD handle, TTY_SCREEN *out);
    int (*move)(DWORD handle, DWORD x, DWORD y);
    /* Changing geometry starts a blank screen. Same size preserves contents. */
    int (*resize)(DWORD handle, DWORD cols, DWORD rows);
} TTY_OPS;
#endif
