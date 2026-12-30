/* Read-only PCI configuration mechanism 1 inventory, segment 0. */
#include "abi.h"
#include "mem.h"
#include "pci.h"
#include "stdio.h"
#include "string.h"

/* CF8/CFC form one transaction on this single-CPU system. */
static DWORD config(BYTE bus, BYTE device, BYTE fn, BYTE offset) {
    DWORD flags = mem_irq_save();
    DWORD value = lw_pci_read(bus, device, fn, offset);
    mem_irq_restore(flags);
    return value;
}

static PCSTR vendor(WORD id) {
    switch (id) {
    case 0x8086: return "Intel";
    case 0x1022: return "AMD";
    case 0x1002: return "AMD/ATI";
    case 0x10de: return "NVIDIA";
    case 0x10ec: return "Realtek";
    case 0x14e4: return "Broadcom";
    case 0x1234: return "QEMU";
    case 0x1af4: return "Virtio";
    case 0x1b36: return "Red Hat";
    case 0x15ad: return "VMware";
    case 0x80ee: return "VirtualBox";
    default: return "Unknown";
    }
}

static PCSTR role(WORD code, BYTE interface) {
    switch (code) {
    case 0x0100: return "SCSI";
    case 0x0101: return "IDE";
    case 0x0104: return "RAID";
    case 0x0106: return interface == 1 ? "SATA AHCI" : "SATA";
    case 0x0108: return interface == 2 ? "NVMe" : "NVM";
    case 0x0200: return "Ethernet";
    case 0x0300: return "VGA";
    case 0x0401: return "Audio";
    case 0x0403: return "HD audio";
    case 0x0600: return "Host bridge";
    case 0x0601: return "ISA bridge";
    case 0x0604: return "PCI bridge";
    case 0x0700: return "Serial";
    case 0x0c03: return "USB";
    case 0x0c05: return "SMBus";
    }
    switch (code >> 8) {
    case 1: return "Storage";
    case 2: return "Network";
    case 3: return "Display";
    case 4: return "Multimedia";
    case 5: return "Memory";
    case 6: return "Bridge";
    case 7: return "Communication";
    case 8: return "System";
    case 9: return "Input";
    case 12: return "Serial bus";
    case 13: return "Wireless";
    default: return "Other";
    }
}

int main(int argc, char **argv) {
    int verbose = argc == 2 && !strcmp(argv[1], "-v");
    int numeric = argc == 2 && !strcmp(argv[1], "-n");
    if (argc != 1 && !verbose && !numeric) {
        printf("Usage: lspci [-n | -v]\n");
        return 1;
    }
    if (!lw_pci_present || !lw_pci_read) {
        printf("lspci: PCI ABI unavailable\n");
        return 1;
    }
    DWORD flags = mem_irq_save();
    int present = lw_pci_present();
    mem_irq_restore(flags);
    if (!present) {
        printf("lspci: PCI configuration unavailable\n");
        return 1;
    }
    for (unsigned bus = 0; bus < 256; bus++) {
        for (unsigned dev = 0; dev < 32; dev++) {
            unsigned functions = 1;
            for (unsigned fn = 0; fn < functions; fn++) {
                DWORD id = config(bus, dev, fn, PCI_VENDOR_ID);
                if ((WORD)id == 0xffff) continue;
                if (!fn && (config(bus, dev, fn, 0x0c) & (PCI_HDR_MULTIFN << 16)))
                    functions = 8;
                DWORD cls = config(bus, dev, fn, PCI_REVISION);
                printf("%02x:%02x.%u %04x %04x:%04x", bus, dev, fn,
                       cls >> 16, id & 0xffff, id >> 16);
                if (!numeric)
                    printf(" %s %s", vendor((WORD)id), role(cls >> 16, cls >> 8));
                if (verbose) {
                    DWORD cmd = config(bus, dev, fn, PCI_COMMAND);
                    printf(" IO%c MEM%c BM%c", cmd & 1 ? '+' : '-',
                           cmd & 2 ? '+' : '-', cmd & 4 ? '+' : '-');
                }
                putchar('\n');
            }
        }
    }
    return 0;
}
