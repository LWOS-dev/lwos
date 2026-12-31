#include "default_volume.h"
#include "abi.h"
#include "crt.h"
#include "fs.h"
#include "stdio.h"

int main(int argc,char **argv) {
    if (argc>2 || (argc==2 && (argv[1][0]<'1' || argv[1][0]>'4' || argv[1][1]))) {
        printf("Usage: fsck [MBR-slot 1-4] (read only)\n");
        return FS_ERR_ARGUMENT;
    }
    FS_VOLUME volume;
    int rc;
    DWORD slot;
    PBLKDEV device=lw_default_device(&slot);
    rc=fs_mount_partition(&volume,device,argc==2 ? (DWORD)(argv[1][0]-'0') : slot);
    if (rc)return rc;
    DWORD bytes=(volume.cluster_count+7)/8;
    PBYTE seen=rm_alloc(bytes,0,0);
    if (!seen)return RM_ERR_MEMORY;
    FS_REPORT report;
    rc=fs_check(&volume,seen,bytes,&report);
    rm_free(seen);
    if (rc)return rc;
    printf("files=%u dirs=%u free=%u orphan=%u\n",report.files,report.directories,
           report.free_clusters,report.orphan_clusters);
    printf("invalid=%u shared/cyclic=%u length=%u\n",report.invalid_chains,
           report.shared_clusters,report.wrong_lengths);
    printf("FAT mismatch=%u backup=%u FSInfo=%u\n",report.fat_mismatches,
           report.boot_errors,report.info_errors);
    if (report.orphan_clusters || report.invalid_chains || report.shared_clusters ||
        report.wrong_lengths || report.fat_mismatches || report.boot_errors ||
        report.info_errors)return FS_ERR_FORMAT;
    printf("fsck: OK (read only)\n");
    return 0;
}
