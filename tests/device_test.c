#include <assert.h>
#include "abi.h"
#include "../app/resman/include/resman.h"

static PVOID table[LW_SLOT_COUNT];
PVOID *lw_abi_base=table;
static unsigned reads;
static int gone, cycle, full;
static DWORD command=0x100003;
static int available(void) {return 1;}
static DWORD read_config(BYTE b,BYTE d,BYTE f,BYTE off) {
    reads++;
    if (!full && (b || d!=7 || (f!=0 && f!=3) || (gone && f==3))) return ~0u;
    switch (off) {
    case 0: return 0x100e8086;
    case 4: return command;
    case 8: return 0x02000001;
    case 12: return 0x800000;
    case 0x2c: return 0x12345678;
    case 0x34: return 0x50;
    case 0x50: return cycle ? 0x5005 : 0x6005;
    case 0x60: return 1;
    case 0x64: return 3;
    default: return 0;
    }
}
int main(void) {
    table[LW_SLOT_PCI_PRESENT]=(PVOID)available;
    table[LW_SLOT_PCI_READ_DWORD]=(PVOID)read_config;
    RM_PCI_DEVICE d;
    assert(resman_device(0,0,&d)==RM_ERR_NOT_READY);
    resman_device_init();
    reads=0;
    assert(resman_device(0,0,&d)==1 && d.fn==0);
    assert(resman_device(1,0,&d)==1 && d.fn==3 && d.dev==7 && d.subsystem==0x12345678);
    assert(!reads && !resman_device(2,0,&d));
    assert(resman_device(1,1,&d)==1 && d.online && d.command==3 && d.power==3);
    cycle=1; command=0x100004; reads=0;
    assert(resman_device(1,1,&d)==1 && d.command==4 && d.power==255 && reads<60);
    gone=1;
    assert(resman_device(1,1,&d)==1 && !d.online);
    assert(resman_device(1,0,&d)==1 && d.fn==3);
    full=1;
    resman_device_init();
    assert(resman_device(512,0,&d)==RM_ERR_MEMORY);
    return 0;
}
