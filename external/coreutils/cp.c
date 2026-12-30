#include "file_cmd.h"

int main(int argc,char **argv) {
    char source[256],dest[256];
    FS_VOLUME fs;
    int rc=file_command(&fs,argc,argv,2,source,dest);
    if (rc)return rc;
    FS_FILE input={0};
    FS_REPLACE update={0};
    rc=fs_file_open(&fs,source,&input);
    if (!rc)rc=fs_replace_begin(&fs,dest,&update);
    if (!rc && input.entry_pos.lba==update.target.lba &&
        input.entry_pos.pos==update.target.pos)rc=FS_ERR_ARGUMENT;
    BYTE data[4096];
    while (!rc && input.position<input.length) {
        DWORD count,written;
        rc=fs_file_read(&input,data,sizeof(data),&count);
        if (!rc && !count)rc=FS_ERR_IO;
        if (!rc)rc=fs_file_write(&update.file,data,count,&written);
        if (!rc && count!=written)rc=FS_ERR_IO;
    }
    fs_file_close(&input);
    return update.file.opened ? fs_replace_finish(&update,rc) : rc;
}
