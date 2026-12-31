#include "default_volume.h"
#include "abi.h"
#include "crt.h"
#include "fs.h"
#include "stdio.h"

int main(int argc,char **argv) {
    if (argc>2 || (argc==2 && (argv[1][0]<'1' || argv[1][0]>'4' || argv[1][1]))) {
        printf("Usage: df [MBR-slot 1-4]\n");
        return FS_ERR_ARGUMENT;
    }
    FS_VOLUME volume;
    int rc;
    DWORD slot;
    PBLKDEV device=lw_default_device(&slot);
    rc=fs_mount_partition(&volume,device,argc==2 ? (DWORD)(argv[1][0]-'0') : slot);
    DWORD free;
    if (!rc)rc=fs_space(&volume,&free);
    if (rc)return rc;
    DWORD size=volume.sectors_per_cluster*512;
    printf("FAT32 data bytes: total=%llu used=%llu free=%llu\n",
           (QWORD)volume.cluster_count*size,(QWORD)(volume.cluster_count-free)*size,
           (QWORD)free*size);
    printf("cluster=%u bytes free clusters=%u\n",size,free);
    return 0;
}
