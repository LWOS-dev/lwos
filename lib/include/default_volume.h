#ifndef LW_DEFAULT_VOLUME_H
#define LW_DEFAULT_VOLUME_H
#include "abi.h"
#include "fs.h"

/* ABI.BIN owns the boot-time policy. Older providers used disk 0, first FAT32. */
static inline PBLKDEV lw_default_device(PDWORD slot) {
    *slot = 0;
    if (!lw_abi_base || !lw_abi_base[LW_SLOT_BLK_GET]) return 0;
    BYTE index = 0;
    if (lw_abi_base[LW_SLOT_VOLUME_TAG] == (PVOID)LW_VOLUME_V1) {
        const LW_VOLUME_CONFIG *cfg = lw_abi_base[LW_SLOT_VOLUME_CONFIG];
        if (!cfg || cfg->device >= BLKDEV_MAX_DEVICES || cfg->slot > 4) return 0;
        index = cfg->device;
        *slot = cfg->slot;
    }
    return lw_blk_get(index);
}

static inline int lw_mount_default(PFS_VOLUME fs) {
    DWORD slot;
    PBLKDEV device = lw_default_device(&slot);
    return fs_mount_partition(fs, device, slot);
}
#endif
