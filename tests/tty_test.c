#include <assert.h>
#include "../app/resman/include/resman.h"
#include "../app/resman/include/keyboard.h"

TASK task[TASK_MAX];
PTASK current_task;
static DWORD keyboard_owner;
int session_input(DWORD id) { (void)id; return 1; }
static WORD storage[132*43];
PVOID kmalloc(int size) { return (unsigned)size<=sizeof(storage) ? storage : 0; }
void kfree(PVOID ptr) { assert(ptr==storage); }
int resman_input_claim(DWORD id) {
    if (keyboard_owner) return RM_ERR_NOT_READY;
    keyboard_owner=id;
    return RM_OK;
}
void resman_input_release(DWORD id) {
    assert(id==keyboard_owner);
    keyboard_owner=0;
}

int main(void) {
    const TTY_OPS *t=&resman_tty;
    WORD cells[132*43];
    TTY_SCREEN s={.cells=cells,.capacity=132*43};
    DWORD h,old;
    int key;
    task[1].id=1; task[2].id=2;
    current_task=&task[1];
    resman_tty_init();
    assert(t->attach(TTY_LOCAL_INPUT,&h)==0 && keyboard_owner==1);
    assert(!t->snapshot(h,&s) && !s.cursor && s.cells[0]==0x720);
    assert(!t->move(h,79,24) && !t->snapshot(h,&s) && s.cursor==1999);
    assert(t->move(h,80,24)==RM_ERR_ARGUMENT && !t->move(h,0,0));
    assert(!t->write(h,"ab\b\tX\nY\rZ",9,0x1e));
    assert(!t->snapshot(h,&s) && s.cursor==81 && s.cells[1]==0x1e20 &&
           s.cells[8]==0x1e58 && s.cells[80]==0x1e5a);
    assert(!t->clear(h,7));
    for (int i=0;i<TTY_ROWS;i++) {
        char c='A'+i;
        for (int j=0;j<TTY_COLS;j++) assert(!t->write(h,&c,1,7));
    }
    assert(!t->snapshot(h,&s) && s.cursor==1920 && s.cells[0]==0x742 &&
           s.cells[1919]==0x759 && s.cells[1920]==0x720);
    for (int i=0;i<TTY_QUEUE;i++) assert(!t->feed(h,i));
    assert(t->feed(h,1)==RM_ERR_QUEUE_FULL);
    for (int i=0;i<TTY_QUEUE;i++) assert(t->read(h,&key)==1 && key==i);
    assert(!t->read(h,&key) && !t->feed(h,'x'));
    current_task=&task[2];
    assert(t->attach(0,&old)==RM_ERR_NOT_READY);
    assert(t->clear(h,7)==RM_ERR_NOT_READY && t->detach(h)==RM_ERR_NOT_READY);
    resman_tty_task_gone(1);
    assert(!keyboard_owner);
    old=h;
    assert(!t->attach(0,&h) && h!=old && !keyboard_owner);
    assert(t->snapshot(old,&s)==RM_ERR_NOT_READY && !t->read(h,&key));
    assert(!t->snapshot(h,&s) && s.cells[0]==0x742);
    assert(!t->resize(h,132,43));
    assert(!t->move(h,131,42) && !t->write(h,"X",1,7));
    assert(!t->snapshot(h,&s) && s.cols==132 && s.rows==43);
    assert(s.cursor==132*42 && s.cells[132*42-1]==0x758);
    assert(t->resize(h,999,999)==RM_ERR_MEMORY);
    assert(!t->snapshot(h,&s) && s.cols==132);
    assert(!t->resize(h,80,25));
    assert(!t->detach(h) && t->detach(h)==RM_ERR_NOT_READY);
    return 0;
}
