#include "abi.h"
#include "crt.h"
#include "fs.h"
#include "flash.h"
#include "mem.h"
#include "path.h"
#include "stdio.h"
#include "string.h"

static int file_crc(PFS_VOLUME volume, PCSTR path, PDWORD crc) {
    FS_FILE file = {0};
    int rc = fs_file_open(volume, path, &file);
    if (rc) return rc;
    DWORD remaining = file.length, value = 0xffffffffu;
    BYTE data[512];
    while (remaining) {
        DWORD n;
        rc = fs_file_read(&file, data, sizeof(data), &n);
        if (rc || !n) {
            rc = FS_ERR_IO;
            break;
        }
        value = lwft_crc32(value, data, n);
        remaining -= n;
    }
    fs_file_close(&file);
    *crc = ~value;
    return rc;
}

static int publish(PFS_VOLUME volume, FLASH_REQUEST *request) {
    FS_FILE file = {0};
    int rc = fs_touch(volume, "/FLASH.REQ");
    if (rc) return rc;
    rc = fs_file_open(volume, "/FLASH.REQ", &file);
    if (rc) return rc;
    BYTE empty[512] = {0};
    DWORD n;
    if (file.length && file.length != 512) rc = FS_ERR_FORMAT;
    if (!rc) rc = fs_file_write(&file, empty, sizeof(empty), &n);
    DWORD lba = volume->data_lba + file.first_cluster - 2;
    fs_file_close(&file);
    if (rc || n != 512 || fs_sync(volume)) return FS_ERR_IO;
    if (!request) return 0;
    if (lba >= request->start) return FS_ERR_RANGE;
    request->request_lba = lba;
    request->checksum = flash_crc(request, 508);
    PBLKDEV disk = volume->device;
    if (disk->write(disk, lba, 1, request) || fs_sync(volume) ||
        disk->read(disk, lba, 1, empty)) return FS_ERR_IO;
    for (unsigned i = 0; i < sizeof(empty); i++)
        if (empty[i] != ((PCBYTE)request)[i]) return FS_ERR_IO;
    return 0;
}

static int arm(PFS_VOLUME volume, PCSTR expected) {
    if (strlen(expected) != 8) return FS_ERR_ARGUMENT;
    DWORD crc = 0;
    for (unsigned i = 0; i < 8; i++) {
        char c = to_upper(expected[i]);
        if (c >= '0' && c <= '9') crc = crc * 16 + c - '0';
        else if (c >= 'A' && c <= 'F') crc = crc * 16 + c - 'A' + 10;
        else return FS_ERR_ARGUMENT;
    }
    if (*(volatile DWORD *)FLASH_WRITE_TAG != FLASH_WRITE_READY) return RM_ERR_ABI;
    /* FLASH v1 still requires the staged extent to end at disk capacity. */
    if ((QWORD)volume->data_lba + volume->cluster_count != volume->device->sectors) {
        printf("mkfat: FLASH requires volume end at disk end\n");
        return FS_ERR_RANGE;
    }
    FLASH_REQUEST request = {.magic = FLASH_MAGIC};
    int rc = fs_stage_tail(volume, "/UPDATE.IMG", 0, &request.start, &request.bytes);
    if (rc) return rc;
    SFT_T entry;
    rc = fs_lookup(volume, "/UPDATE.IMG", &entry);
    if (rc) return rc;
    if (volume->data_lba + entry.cluster - 2 != request.start ||
        request.bytes % 512 || request.bytes / 512 > request.start ||
        volume->device->sectors > 0xffffffffu) return FS_ERR_RANGE;
    request.disk_sectors = (DWORD)volume->device->sectors;
    rc = file_crc(volume, "/UPDATE.IMG", &request.image_crc);
    if (rc) return rc;
    if (request.image_crc != crc) return FS_ERR_FORMAT;
    rc = file_crc(volume, "/FLASH.EXE", &request.program_crc);
    if (rc) return rc;
    PBLKDEV disk = volume->device;
    BYTE sector[512];
    if (disk->read(disk, request.start, 1, sector)) return FS_ERR_IO;
    if (sector[510] != 0x55 || sector[511] != 0xaa) return FS_ERR_FORMAT;
    if (disk->read(disk, 0, 1, sector)) return FS_ERR_IO;
    request.mbr_crc = flash_crc(sector, 512);
    MBR_T partition;
    memcpy(&partition, sector + 446, sizeof(partition));
    if (partition.flag != 0x80 || (QWORD)partition.lba + partition.lba_count != disk->sectors)
        return FS_ERR_FORMAT;
    for (int i = 1; i < 4; i++)
        if (sector[446 + 16*i + 4]) return FS_ERR_FORMAT;
    if (disk->read(disk, partition.lba, 1, sector)) return FS_ERR_IO;
    request.boot_crc = flash_crc(sector, 512);
    return publish(volume, &request);
}

int main(int argc, char **argv) {
    int move = argc == 3 && !strcmp(argv[1], "--move");
    int enable = argc == 3 && !strcmp(argv[1], "--arm");
    int disable = argc == 2 && !strcmp(argv[1], "--off");
    if (!enable && !disable && !move && (argc != 2 || argv[1][0] == '-')) {
        printf("Usage: mkfat [--move] FILE | --arm CRC32 | --off\n");
        return FS_ERR_ARGUMENT;
    }
    if (lw_blk_count() != 1) {
        printf("mkfat: requires exactly one registered disk\n");
        return FS_ERR_ARGUMENT;
    }
    char path[256];
    FS_VOLUME volume = {0};
    DWORD start = 0, bytes = 0;
    int rc = fs_mount(&volume, lw_blk_get(0));
    if (enable || disable) {
        /* A failed replacement must not leave a previous request armed. */
        if (!rc) {
            FS_FILE previous = {0};
            rc = fs_file_open(&volume, "/FLASH.REQ", &previous);
            if (!rc) {
                fs_file_close(&previous);
                rc = publish(&volume, 0);
            }
            else if (rc == FS_ERR_NOT_FOUND) rc = 0;
        }
        if (!rc && enable) rc = arm(&volume, argv[2]);
        if (rc) printf("mkfat: flash request failed %d\n", rc);
        else printf("mkfat: FLASH %s\n", enable ? "armed" : "disabled");
        return rc;
    }
    if (!rc) {
        QWORD end = (QWORD)volume.data_lba + volume.cluster_count;
        QWORD disk = volume.device->sectors;
        if (end <= 0xffffffffu && disk <= 0xffffffffu)
            printf("mkfat: volume end=%u disk end=%u (exclusive)\n", (DWORD)end, (DWORD)disk);
        else
            printf("mkfat: volume end=%x:%x disk end=%x:%x (hex, exclusive)\n",
                   (DWORD)(end >> 32), (DWORD)end, (DWORD)(disk >> 32), (DWORD)disk);
    }
    if (!rc) rc = lw_path_resolve(lw_env_cwd(lw_env), argv[argc-1], path, sizeof(path));
    if (!rc) rc = fs_stage_tail(&volume, path, move, &start, &bytes);
    if (rc) {
        if (rc == FS_ERR_NOFREE) printf("mkfat: volume tail occupied\n");
        else if (rc == FS_ERR_RANGE) printf("mkfat: unsupported geometry or volume out of range\n");
        else if (rc == FS_ERR_NOT_FOUND) printf("mkfat: file not found\n");
        else printf("mkfat: error %d\n", rc);
        return rc;
    }
    DWORD sectors = 1 + (bytes - 1) / 512;
    printf("mkfat: %s %s LBA=%u sectors=%u bytes=%u\n",
           move ? "staged" : "plan", path, start, sectors, bytes);
    if (sectors > start) printf("mkfat: image overlaps a write starting at LBA 0\n");
    return 0;
}
