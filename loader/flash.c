#include "bootdisk.h"
#include "flash.h"

static __attribute__((noreturn)) void stop(void (*print)(const char *), const char *message) {
    print(message);
    for (;;) __asm__ volatile("cli; hlt");
}

static int write_checked(DWORD lba, BYTE *data) {
    BYTE readback[512];
    if (boot_disk_write_sector(lba, data) || boot_disk_read(lba, 1, readback))
        return -1;
    for (unsigned i = 0; i < sizeof(readback); i++)
        if (readback[i] != data[i]) return -1;
    return 0;
}

__attribute__((section(".text.start")))
int flash_main(const FLASH_REQUEST *request, void (*print)(const char *)) {
    if (!request->magic) return 0;
    BYTE sector[512], mbr[512];
    DWORD count = request->bytes / 512;
    DWORD start = request->start;
    if (request->magic != FLASH_MAGIC || !count || request->bytes % 512 ||
        count > start || (QWORD)start + count != request->disk_sectors ||
        !request->request_lba || request->request_lba >= start ||
        flash_crc(request, 508) != request->checksum ||
        *(volatile DWORD *)FLASH_WRITE_TAG != FLASH_WRITE_READY)
        return -1;
    if (boot_disk_read(0, 1, sector) || flash_crc(sector, 512) != request->mbr_crc)
        return -1;

    print("FLASH: checking staged image\n\r");
    if (boot_disk_read(start, 1, mbr) || mbr[510] != 0x55 || mbr[511] != 0xaa)
        return -1;
    DWORD crc = lwft_crc32(0xffffffffu, mbr, sizeof(mbr));
    for (DWORD i = 1; i < count; i++) {
        if (boot_disk_read(start + i, 1, sector)) return -1;
        crc = lwft_crc32(crc, sector, sizeof(sector));
    }
    if (~crc != request->image_crc) return -1;

    /* Consume once, before replacing the FAT that locates this record. */
    for (unsigned i = 0; i < sizeof(sector); i++) sector[i] = 0;
    if (write_checked(request->request_lba, sector)) return -1;
    print("FLASH: writing and verifying\n\r");
    crc = lwft_crc32(0xffffffffu, mbr, sizeof(mbr));
    for (DWORD i = 1; i < count; i++) {
        if (boot_disk_read(start + i, 1, sector))
            stop(print, "FLASH: source read failed; recovery required");
        crc = lwft_crc32(crc, sector, sizeof(sector));
        if (write_checked(i, sector))
            stop(print, "FLASH: write failed; recovery required");
    }
    /* Commit the boot sector last. */
    if (~crc != request->image_crc || write_checked(0, mbr))
        stop(print, "FLASH: final verification failed; recovery required");
    stop(print, "FLASH OK - RESTART COMPUTER");
    return 0;
}
