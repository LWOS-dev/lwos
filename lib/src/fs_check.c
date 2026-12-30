#include "fs.h"
#include "mem.h"
#include "string.h"

typedef struct {
    PFS_VOLUME fs;
    PBYTE seen;
    FS_REPORT *report;
} SCAN;

static DWORD word32(PCBYTE bytes) {
    return bytes[0] | (DWORD)bytes[1]<<8 | (DWORD)bytes[2]<<16 | (DWORD)bytes[3]<<24;
}

static int sector(PFS_VOLUME fs, QWORD lba, PBYTE data) {
    return fs->device->read(fs->device,lba,1,data) ? FS_ERR_IO : 0;
}

static int scan_chain(SCAN *scan, DWORD cluster, DWORD length, int directory, unsigned depth) {
    PFS_VOLUME fs=scan->fs;
    FS_REPORT *report=scan->report;
    DWORD count=0;
    int ended=0;
    if (directory)report->directories++;
    else report->files++;
    if (depth>64)return FS_ERR_RANGE;
    if (!cluster && directory)report->invalid_chains++;
    while (cluster) {
        DWORD index=cluster-2;
        if (index>=fs->cluster_count) {
            report->invalid_chains++;
            return 0;
        }
        BYTE bit=1u<<(index%8);
        if (scan->seen[index/8]&bit) {
            report->shared_clusters++;
            return 0;
        }
        scan->seen[index/8]|=bit;
        count++;
        if (directory && !ended) {
            for (int i=0;i<16*fs->sectors_per_cluster;i++) {
                SFT_T child;
                int rc=fat_read_fte(fs,cluster,i,&child);
                if (rc<0)return rc;
                if (rc==FS_ENTRY_END) {ended=1;break;}
                if (rc!=FS_ENTRY_VALID || !strncmp(child.name,".          ",11) ||
                    !strncmp(child.name,"..         ",11))continue;
                rc=scan_chain(scan,child.cluster,child.length,child.attr&0x10,depth+1);
                if (rc)return rc;
            }
        }
        DWORD next;
        int status=next_cluster(fs,cluster,&next);
        if (status==FS_ERR_FORMAT) {
            report->invalid_chains++;
            return 0;
        }
        if (status<0)return status;
        cluster=status ? next : 0;
    }
    DWORD size=512u*fs->sectors_per_cluster;
    if (!directory && count!=length/size+(length%size!=0))report->wrong_lengths++;
    return 0;
}

static int check_fats(SCAN *scan) {
    PFS_VOLUME fs=scan->fs;
    FS_REPORT *report=scan->report;
    BYTE other[512];
    for (DWORD offset=0;offset<fs->fat_sectors;offset++) {
        if (sector(fs,fs->fat_lba+offset,fs->buffer))return FS_ERR_IO;
        for (unsigned copy=1;fs->fat_mirrored && copy<fs->fat_count;copy++) {
            QWORD lba=(QWORD)fs->fat_base_lba+copy*fs->fat_sectors+offset;
            if (sector(fs,lba,other))return FS_ERR_IO;
            for (unsigned i=0;i<512;i++) {
                if (other[i]!=fs->buffer[i]) {report->fat_mismatches++;break;}
            }
        }
        for (unsigned i=0;i<128;i++) {
            DWORD cluster=offset*128+i;
            if (cluster<2 || cluster-2>=fs->cluster_count)continue;
            DWORD value=word32(fs->buffer+i*4)&0x0fffffff;
            DWORD index=cluster-2;
            int used=scan->seen[index/8]&(1u<<(index%8));
            if (!value)report->free_clusters++;
            else if (!used && value!=0x0ffffff7)report->orphan_clusters++;
        }
    }
    return 0;
}

int fs_check(PFS_VOLUME fs, PBYTE seen, DWORD bytes, FS_REPORT *report) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    DWORD needed=(fs->cluster_count+7)/8;
    if (!seen || bytes<needed || !report)return FS_ERR_ARGUMENT;
    memzero(seen,needed);
    memzero(report,sizeof(*report));
    SCAN scan={fs,seen,report};
    int rc=scan_chain(&scan,fs->root_cluster,0,1,0);
    if (!rc)rc=check_fats(&scan);
    if (rc)return rc;
    if (fs->backup_lba) {
        BYTE backup[512];
        if (sector(fs,fs->boot_lba,fs->buffer) || sector(fs,fs->backup_lba,backup))
            return FS_ERR_IO;
        for (unsigned i=0;i<512;i++) {
            if (backup[i]!=fs->buffer[i]) {report->boot_errors++;break;}
        }
    }
    if (fs->fsinfo_lba) {
        PBYTE data=fs->buffer;
        if (sector(fs,fs->fsinfo_lba,data))return FS_ERR_IO;
        DWORD free=word32(data+488), hint=word32(data+492);
        if (word32(data)!=0x41615252 || word32(data+484)!=0x61417272 ||
            word32(data+508)!=0xaa550000 ||
            (free!=0xffffffffu && free!=report->free_clusters) ||
            (hint!=0xffffffffu && hint-2>=fs->cluster_count))report->info_errors++;
    }
    return 0;
}
