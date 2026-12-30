#include "../include/resman.h"
#include "abi.h"
#include "mem.h"
#include "pci.h"

/* Single PCI segment. Enumerate before scheduling, never probe BAR sizes or
 * change decoding. Re-entry into monitor must not duplicate registrations. */
enum { MAX_FUNCTIONS=512 };
static RM_PCI_DEVICE devices[MAX_FUNCTIONS];
static unsigned count;
static int ready, overflow;

static DWORD config(const RM_PCI_DEVICE *device, BYTE offset) {
    return lw_pci_read(device->bus,device->dev,device->fn,offset);
}

void resman_device_init(void) {
    count=overflow=0;
    ready=1;
    if (!lw_pci_present()) return;
    for (unsigned b=0;b<256;b++) for (unsigned d=0;d<32;d++) {
        unsigned limit=1;
        for (unsigned f=0;f<limit;f++) {
            RM_PCI_DEVICE item={.bus=b,.dev=d,.fn=f,.power=0xff};
            item.pci_id=config(&item,PCI_VENDOR_ID);
            if ((WORD)item.pci_id==0xffff) continue;
            BYTE header=config(&item,0x0c)>>16;
            if (!f && (header&PCI_HDR_MULTIFN)) limit=8;
            item.header=header&PCI_HDR_TYPE;
            item.class_rev=config(&item,PCI_REVISION);
            if (!item.header) item.subsystem=config(&item,PCI_SUBSYS_VEN);
            if (count==MAX_FUNCTIONS) { overflow=1; return; }
            devices[count++]=item;
        }
    }
}

static BYTE power_state(const RM_PCI_DEVICE *dev, DWORD command_status) {
    if (!(command_status&(1u<<20)) || dev->header>2) return 0xff;
    BYTE cap=config(dev,dev->header==2 ? 0x14 : PCI_CAP_PTR)&0xfc;
    for (unsigned hops=0;cap>=0x40 && hops<48;hops++) {
        DWORD link=config(dev,cap);
        if ((BYTE)link==1 && cap<=0xf8) {
            DWORD pm=config(dev,cap+4);
            return pm==0xffffffffu ? 0xff : pm&3;
        }
        cap=(link>>8)&0xfc;
    }
    return 0xff;
}

int resman_device(DWORD index, int status, RM_PCI_DEVICE *out) {
    if (!out || (status!=0 && status!=1)) return RM_ERR_ARGUMENT;
    if (!ready) return RM_ERR_NOT_READY;
    if (index>=count) return overflow ? RM_ERR_MEMORY : 0;
    RM_PCI_DEVICE item=devices[index];
    if (status) {
        /* Serialize CF8/CFC access with other callers on this uniprocessor. */
        DWORD flags=mem_irq_save();
        if (config(&item,0)==item.pci_id &&
            (item.header || config(&item,PCI_SUBSYS_VEN)==item.subsystem)) {
            DWORD control=config(&item,PCI_COMMAND);
            if (control!=0xffffffffu) {
                item.online=1;
                item.command=(WORD)control;
                item.power=power_state(&item,control);
            }
        }
        mem_irq_restore(flags);
    }
    *out=item;
    return 1;
}
