#include "crt.h"
#include "stdio.h"
#include "string.h"

static PCSTR model(DWORD id) {
    switch (id) {
    case 0x12378086: return "Intel 440FX";
    case 0x70008086: return "Intel PIIX3";
    case 0x70108086: return "PIIX3 IDE";
    case 0x71138086: return "PIIX4 PM";
    case 0x29c08086: return "Intel Q35";
    case 0x29188086: return "ICH9 LPC";
    case 0x29228086: return "ICH9 SATA";
    case 0x29308086: return "ICH9 SMBus";
    case 0x100e8086: return "Intel 82540EM";
    case 0x10f58086: return "Intel 82567LM";
    case 0x11111234: return "Standard VGA";
    default: return "PCI";
    }
}

static PCSTR role(DWORD code) {
    switch (code>>16) {
    case 0x0100: return "SCSI storage";
    case 0x0101: return "IDE storage";
    case 0x0106: return ((code>>8)&255)==1 ? "SATA AHCI" : "SATA storage";
    case 0x0108: return "NVM storage";
    case 0x0200: return "Ethernet";
    case 0x0280: return "Network";
    case 0x0300: return "VGA display";
    case 0x0380: return "Display";
    case 0x0401: case 0x0403: return "Audio";
    case 0x0600: return "Host bridge";
    case 0x0601: return "ISA bridge";
    case 0x0604: return "PCI bridge";
    case 0x0680: return "Other bridge";
    case 0x0c03: return "USB controller";
    case 0x0c05: return "SMBus";
    default: return 0;
    }
}

static PCSTR toggle(WORD value, unsigned mask) {
    return (value&mask) ? "ON" : "OFF";
}

int main(int argc,char **argv) {
    int status=argc==2 && !strcmp(argv[1],"status");
    if (argc!=1 && !status && !(argc==2 && !strcmp(argv[1],"list"))) {
        printf("Usage: dev [list|status]\n");
        return 1;
    }
    if (!rm_base || !rm_version || rm_version()<2 || !rm_device) {
        printf("dev: requires RESMAN v2\n");
        return 1;
    }
    if (status) printf("PCI ID                             IO   MEM  BM   POWER\n");
    else printf("NAME           PCI ID                             FUNCTION\n");
    for (DWORD i=0;;i++) {
        RM_PCI_DEVICE d;
        int rc=rm_device(i,status,&d);
        if (!rc) { printf("PCI functions: %u\n",i); return 0; }
        if (rc<0) { printf("dev: incomplete registry (%d)\n",rc); return 1; }
        char id[40];
        snprintf(id,sizeof(id),"%04X:%04X-%08X@%02X:%02X.%u",
                 d.pci_id&65535,d.pci_id>>16,d.subsystem,d.bus,d.dev,d.fn);
        if (!status) {
            PCSTR name=model(d.pci_id), function=role(d.class_rev);
            printf("%-14s %-34s ",name,id);
            if (function) printf("%s\n",function);
            else printf("Class %06X\n",d.class_rev>>8);
        } else if (!d.online) printf("%-34s unavailable\n",id);
        else {
            printf("%-34s %-4s %-4s %-4s ",id,toggle(d.command,1),
                   toggle(d.command,2),toggle(d.command,4));
            if (d.power==0xff) printf("unknown\n");
            else printf("D%u\n",d.power);
        }
    }
}
