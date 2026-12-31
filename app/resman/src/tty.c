#include "../include/resman.h"
#include "../include/keyboard.h"
#include "mem.h"

/* Single persistent console. No window IDs, video addresses or caller buffers
 * in the terminal state. Only the attachment owns the optional HID route. */
static WORD initial_cells[TTY_CELLS];
TTY_SCREEN tty0={0,TTY_COLS,TTY_ROWS,TTY_CELLS,initial_cells};
static int keys[TTY_QUEUE];
static DWORD head, used, owner, generation, handle, local;

static void erase(BYTE attr) {
    tty0.cursor=0;
    for (unsigned i=0;i<tty0.capacity;i++) tty0.cells[i]=(attr<<8)|' ';
}

void resman_tty_init(void) {
    erase(7);
}

static void emit(BYTE c, BYTE attr) {
    WORD blank=(attr<<8)|' ';
    switch (c) {
    case '\r': tty0.cursor-=tty0.cursor%tty0.cols; return;
    case '\n': tty0.cursor+=tty0.cols-tty0.cursor%tty0.cols; break;
    case '\b':
        if (tty0.cursor) tty0.cells[--tty0.cursor]=blank;
        return;
    case '\t': {
        unsigned spaces=8-(tty0.cursor%tty0.cols)%8;
        while (spaces--) emit(' ',attr);
        return;
    }
    default:
        if (c<32) return;
        tty0.cells[tty0.cursor++]=(attr<<8)|c;
    }
    if (tty0.cursor>=tty0.capacity) {
        unsigned i=0;
        for (;i<tty0.capacity-tty0.cols;i++) tty0.cells[i]=tty0.cells[i+tty0.cols];
        for (;i<tty0.capacity;i++) tty0.cells[i]=blank;
        tty0.cursor-=tty0.cols;
    }
}

int resman_tty_owns(DWORD token) {
    return token && token==handle && current_task && current_task->id==owner;
}

static int attach(DWORD flags, PDWORD out) {
    if (!out || flags>TTY_LOCAL_INPUT || !current_task) return RM_ERR_ARGUMENT;
    DWORD saved=mem_irq_save();
    int rc=RM_ERR_NOT_READY;
    if (!handle && (!flags || resman_input_claim(current_task->id)==RM_OK)) {
        if (!++generation) ++generation;
        *out=handle=generation;
        owner=current_task->id;
        local=flags;
        rc=RM_OK;
    }
    mem_irq_restore(saved);
    return rc;
}

/* Called with interrupts masked, before task slot reuse. */
void resman_tty_task_gone(DWORD id) {
    if (handle && owner==id) {
        handle=head=used=0;
        if (local && id) resman_input_release(id);
        local=0;
    }
}

static int detach(DWORD token) {
    DWORD saved=mem_irq_save();
    int rc=resman_tty_owns(token) ? RM_OK : RM_ERR_NOT_READY;
    if (rc==RM_OK) resman_tty_task_gone(owner);
    mem_irq_restore(saved);
    return rc;
}

/* A single attached task is both the test client and presenter in v1.
 * No IRQ or other task writes to the cell array or the key ring. */
void resman_tty_discard(void) { head=used=0; }

static int feed(DWORD token, int key) {
    if (!resman_tty_owns(token) || !session_input(owner)) return RM_ERR_NOT_READY;
    if (key<0 || key>=VK_LBUTTON) return RM_ERR_ARGUMENT;
    if (used==TTY_QUEUE) return RM_ERR_QUEUE_FULL;
    keys[(head+used++)%TTY_QUEUE]=key;
    return RM_OK;
}
static int read_key(DWORD token, int *key) {
    if (!resman_tty_owns(token) || !session_input(owner)) return RM_ERR_NOT_READY;
    if (!key) return RM_ERR_ARGUMENT;
    if (!used) return 0;
    *key=keys[head];
    head=(head+1)%TTY_QUEUE;
    used--;
    return 1;
}
static int write_text(DWORD token, PCSTR data, DWORD size, BYTE attr) {
    if (!resman_tty_owns(token)) return RM_ERR_NOT_READY;
    if (!data && size) return RM_ERR_ARGUMENT;
    for (DWORD i=0;i<size;i++) emit((BYTE)data[i],attr);
    return RM_OK;
}
static int clear(DWORD token, BYTE attr) {
    if (!resman_tty_owns(token)) return RM_ERR_NOT_READY;
    erase(attr);
    return RM_OK;
}
static int snapshot(DWORD token, TTY_SCREEN *out) {
    if (!resman_tty_owns(token)) return RM_ERR_NOT_READY;
    if (!out || !out->cells || out->capacity<tty0.capacity) return RM_ERR_ARGUMENT;
    out->cursor=tty0.cursor;
    out->cols=tty0.cols;
    out->rows=tty0.rows;
    for (DWORD i=0;i<tty0.capacity;i++) out->cells[i]=tty0.cells[i];
    return RM_OK;
}
static int move_cursor(DWORD token, DWORD x, DWORD y) {
    if (!resman_tty_owns(token)) return RM_ERR_NOT_READY;
    if (x>=tty0.cols || y>=tty0.rows) return RM_ERR_ARGUMENT;
    tty0.cursor=y*tty0.cols+x;
    return RM_OK;
}
static int resize(DWORD token, DWORD cols, DWORD rows) {
    if (!resman_tty_owns(token)) return RM_ERR_NOT_READY;
    if (!cols || !rows || (QWORD)cols*rows>0x7fffffffu/sizeof(WORD))
        return RM_ERR_ARGUMENT;
    if (cols==tty0.cols && rows==tty0.rows) return RM_OK;
    DWORD count=cols*rows;
    WORD *cells=initial_cells;
    if (count>TTY_CELLS) {
        cells=kmalloc(count*sizeof(WORD));
        if (!cells || cells==(PWORD)-1 || cells==(PWORD)-2) return RM_ERR_MEMORY;
    }
    WORD *old=tty0.cells;
    tty0=(TTY_SCREEN){0,cols,rows,count,cells};
    erase(7);
    if (old!=initial_cells) kfree(old);
    return RM_OK;
}
const TTY_OPS resman_tty={attach,detach,feed,read_key,write_text,clear,snapshot,move_cursor,resize};
