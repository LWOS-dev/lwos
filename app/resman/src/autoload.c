#include "default_volume.h"
#include "../include/resman.h"
#include "../include/keyboard.h"
#include "abi.h"
#include "fs.h"

#ifndef RM_BOOT_HOST
#define RM_BOOT_HOST "GHOST.EXE"
#endif
_Static_assert(sizeof(RM_BOOT_HOST)<=sizeof(task[0].name), "boot host name");

/* Retain the diagnostic after monitor redraws the text screen. */
int ghost_autoload_result;

/* Host and background services use separate volume handles without reprobe. */
int resman_load_path(PCSTR path, PRM_IMAGE *out, PCSTR *phase)
{
    FS_VOLUME volume = {0};
    FS_FILE file = {0};
    PRM_IMAGE image = 0;
    PVOID buffer = 0;
    DWORD length = 0, read_count = 0;
    PCSTR stage = "MOUNT";
    int rc = RM_ERR_ABI;

    if (!lw_abi_base[LW_SLOT_BLK_GET])
        goto done;
    rc = lw_mount_default(&volume);
    if (rc) goto done;
    stage = "OPEN";
    rc = fs_file_open(&volume, path, &file);
    if (rc) goto done;
    stage = "SIZE";
    rc = fs_file_size(&file, &length);
    if (rc) goto done;
    if (length < sizeof(LwpHdr) || length > 0x7ffff000u) {
        rc = RM_ERR_FORMAT;
        goto done;
    }
    stage = "ALLOC";
    buffer = kmalloc((int)length);
    if (!buffer || buffer == (PVOID)-1 || buffer == (PVOID)-2) {
        buffer = 0;
        rc = RM_ERR_MEMORY;
        goto done;
    }
    stage = "READ";
    rc = fs_file_read(&file, buffer, length, &read_count);
    if (rc) goto done;
    if (read_count != length) {
        rc = FS_ERR_IO;
        goto done;
    }
    fs_file_close(&file);
    stage = "IMAGE";
    rc = resman_image_load(buffer, length, RM_OWNER_SYSTEM, &image);
    if (rc) goto done;
    kfree(buffer);
    buffer = 0;

    rc = resman_image_set_caption(image, path);
    if (rc) goto done;

done:
    *phase = stage;
    fs_file_close(&file);
    if (buffer) kfree(buffer);
    if (rc && image) resman_image_unload(image);
    *out = rc ? 0 : image;
    return rc;
}

int resman_autoload_host(void)
{
    PCSTR stage;
    DWORD id;
    PRM_IMAGE image;
    int rc = resman_load_path("/" RM_BOOT_HOST, &image, &stage);
    if (rc) goto done;
    /* No task may run between publication of READY and input handoff. */
    DWORD flags = mem_irq_save();
    stage = "TASK";
    rc = resman_task_create(image, 0, &id);
    if (!rc) {
        memcpy(task[id].name, RM_BOOT_HOST, sizeof(RM_BOOT_HOST));
        stage = "KEYBOARD";
        rc = resman_keyboard_set_owner(id);
#ifdef RM_SESSIONS
        if (!rc) rc=session_init(id);
#endif
        if (rc) {
            /* kill/reap owns cleanup after the image becomes task-bound. */
            resman_task_kill(id);
            int exit_code;
            resman_task_reap(id, &exit_code);
        }
        image = 0;
    }
    mem_irq_restore(flags);

done:
    ghost_autoload_result = rc;
    if (image) resman_image_unload(image);
    if (rc) {
        lw_puts(RM_BOOT_HOST " AUTOLOAD FAILED: ");
        lw_puts(stage);
        lw_puts(" CODE=");
        lw_put_dword((DWORD)rc);
        lw_puts("\n\r");
    }
    return rc;
}
