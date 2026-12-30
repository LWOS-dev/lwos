#ifndef LW_FLASH_H
#define LW_FLASH_H
#include "stdint.h"
#include "lwft.h"

/* One little-endian sector, produced by MKFAT on the boot disk. */
#define FLASH_MAGIC 0x31464c57u /* WLF1 */
#define FLASH_BASE 0x180000u
#define FLASH_LIMIT 0x200000u
#define FLASH_WRITE_VEC 0xa038u
#define FLASH_WRITE_TAG 0xa03cu
#define FLASH_WRITE_READY 0x31575242u
typedef struct {
    DWORD magic, start, bytes, disk_sectors;
    DWORD image_crc, mbr_crc, boot_crc, program_crc;
    DWORD request_lba;
    BYTE reserved[472];
    DWORD checksum;
} FLASH_REQUEST;
_Static_assert(sizeof(FLASH_REQUEST) == 512, "flash request sector");

static inline DWORD flash_crc(PCVOID data, DWORD size) {
    return ~lwft_crc32(0xffffffffu, data, size);
}
typedef int (*FLASH_ENTRY)(const FLASH_REQUEST *, void (*)(const char *));
#endif
