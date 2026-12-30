/* Read-only primary MBR listing. Changes require the exact P04 lab layout. */
#include "abi.h"
#include "crt.h"
#include "fs.h"
#include "mem.h"
#include "stdio.h"
#include "string.h"

enum { FIRST = 131072, END = 524288, ALIGN = 2048, TABLE = 446 };
_Static_assert(sizeof(MBR_T)==16, "MBR entry");
static PBLKDEV disk;
static BYTE original[512], buf[512], verify[512];
static MBR_T entries[4];

static int fail(PCSTR reason) {
    printf("part: %s\n",reason);
    return 1;
}
static int equal(PCBYTE a, PCBYTE b, unsigned n) {
    while (n--) if (*a++!=*b++) return 0;
    return 1;
}
static DWORD get32(PCBYTE p) {
    return p[0] | (DWORD)p[1]<<8 | (DWORD)p[2]<<16 | (DWORD)p[3]<<24;
}
static void put32(PBYTE p,DWORD v) {
    for (int i=0;i<4;i++,v>>=8) p[i]=(BYTE)v;
}
static DWORD number(PCSTR s) {
    DWORD v=0;
    while (*s) {
        if (*s<'0' || *s>'9' || v>END/10) return 0;
        v=v*10+(*s++-'0');
    }
    return v<=END ? v : 0;
}
static int empty(const MBR_T *e) {
    static const BYTE zero[16]={0};
    return equal((PCBYTE)e,zero,16);
}
static int valid(void) {
    MBR_T *sys=entries;
    if (original[510]!=0x55 || original[511]!=0xaa ||
        sys->flag!=0x80 || sys->series!=12 || sys->lba!=2048 ||
        sys->lba_count!=128992 || disk->read(disk,2048,1,buf) ||
        buf[510]!=0x55 || buf[511]!=0xaa || buf[11] || buf[12]!=2 ||
        buf[13]!=1 || get32(buf+28)!=2048 || get32(buf+32)!=128992) return 0;
    for (int i=1;i<4;i++) {
        MBR_T *e=&entries[i];
        if (empty(e)) continue;
        if (e->flag || e->series!=12 || e->lba<FIRST || e->lba>=END ||
            !e->lba_count || e->lba_count>END-e->lba ||
            e->lba%ALIGN || e->lba_count%ALIGN) return 0;
        for (int j=1;j<i;j++) {
            MBR_T *other=&entries[j];
            if (other->lba<e->lba+e->lba_count && e->lba<other->lba+other->lba_count)
                return 0;
        }
    }
    return 1;
}
static void volume_label(char label[12]) {
    memcpy(label,buf+71,11);
    label[11]=0;
    for (int i=10;i>=0 && label[i]==' ';i--) label[i]=0;
}

static int list(int lab) {
    if (original[510]!=0x55 || original[511]!=0xaa) return fail("invalid MBR signature");
    printf("%s sectors=%llu bytes/sector=512 id=%x\n",
           lab?"P04":"MBR",disk->sectors,get32(original+440));
    printf("slot active type start end(exclusive) sectors\n");
    for (int i=0;i<4;i++) {
        MBR_T *e=&entries[i];
        if (empty(e)) { printf("%u free\n",i+1); continue; }
        QWORD end=(QWORD)e->lba+e->lba_count;
        printf("%u %s %x %u %llu %u\n",i+1,e->flag?"*":"-",e->series,
               e->lba,end,e->lba_count);
        if (!e->lba || !e->lba_count || end>disk->sectors) {
            printf("  invalid partition range\n");
            continue;
        }
        if (e->series!=0x0b && e->series!=0x0c) continue;
        if (disk->read(disk,e->lba,1,buf)) return fail("BPB read failed");
        if (buf[510]==0x55 && buf[511]==0xaa && buf[12]==2 && !buf[11] && buf[13]) {
            char label[12];
            volume_label(label);
            printf("  BPB hidden=%u sectors=%u spc=%u label=%s\n",
                   get32(buf+28),get32(buf+32),buf[13],label);
        } else printf("  no FAT32 BPB\n");
    }
    if (!lab) return 0;
    DWORD pos=FIRST;
    while (pos<END) {
        DWORD next=END, after=END;
        for (int i=1;i<4;i++)
            if (entries[i].lba>=pos && entries[i].lba<next) {
                next=entries[i].lba;
                after=next+entries[i].lba_count;
            }
        if (next>pos) printf("gap [%u,%u) %u MiB\n",pos,next,(next-pos)/ALIGN);
        pos=after;
    }
    return 0;
}
static int store_sector(DWORD lba) {
    return disk->write(disk,lba,1,buf) || disk->read(disk,lba,1,verify) ||
           !equal(verify,buf,512);
}

static int make_label(PCSTR text, BYTE label[11]) {
    unsigned len=strlen(text);
    if (!len || len>11) return 0;
    for (unsigned i=0;i<11;i++) {
        char c=i<len ? to_upper(text[i]) : ' ';
        if (i<len && !(c>='A' && c<='Z') && !(c>='0' && c<='9') &&
            c!='_' && c!='-') return 0;
        label[i]=c;
    }
    return 1;
}

static DWORD fat_size(DWORD size) {
    /* 128 entries per sector, two reserved entries and two FAT copies. */
    return (size-32+2+129)/130;
}

static int blank_metadata(const MBR_T *e) {
    DWORD sectors=32+2*fat_size(e->lba_count)+1;
    for (DWORD i=0;i<sectors;i++) {
        if (disk->read(disk,e->lba+i,1,buf)) return 0;
        for (unsigned j=0;j<512;j++) if (buf[j]) return 0;
    }
    return 1;
}

/* Inspect the P04 FAT32 profile, without changing the shell's default volume. */
static int check_volume(DWORD slot) {
    FS_VOLUME volume;
    MBR_T *e=&entries[slot-1];
    if (fs_mount_partition(&volume,disk,slot) ||
        disk->read(disk,e->lba,1,buf) || get32(buf+28)!=e->lba ||
        get32(buf+32)!=e->lba_count || volume.fat_count!=2 ||
        volume.root_cluster!=2 || volume.fsinfo_lba!=e->lba+1 ||
        volume.fat_base_lba!=e->lba+32 || buf[50]!=6 || buf[51] ||
        disk->read(disk,e->lba+6,1,verify) || !equal(buf,verify,512))
        return fail("invalid volume or backup BPB");
    char label[12];
    volume_label(label);
    if (disk->read(disk,volume.fsinfo_lba,1,buf) ||
        get32(buf)!=0x41615252 || get32(buf+484)!=0x61417272 ||
        get32(buf+508)!=0xaa550000) return fail("invalid FSInfo");
    if (disk->read(disk,volume.fat_base_lba,1,buf) ||
        disk->read(disk,volume.fat_base_lba+volume.fat_sectors,1,verify) ||
        !equal(buf,verify,512) || !(get32(buf+8)&0x0fffffff))
        return fail("invalid FAT headers");
    if (disk->read(disk,volume.data_lba,1,buf)) return fail("root read failed");
    printf("part: check OK slot=%u label=%s clusters=%u\n",slot,label,volume.cluster_count);
    return 0;
}

/* Quick format: one sector per cluster, two mirrored FATs, root cluster 2.
 * Publish the primary BPB last. No writes to data clusters beyond the root. */
static int format(const MBR_T *e, PCBYTE label) {
    DWORD base=e->lba, size=e->lba_count;
    DWORD fat=fat_size(size), clusters=size-32-2*fat;
    if (clusters<65525) return fail("FAT32 needs at least 33 MiB");
    memzero(buf,512);
    for (DWORD i=0;i<32;i++) if (store_sector(base+i)) return 1;
    for (int copy=0;copy<2;copy++) {
        put32(buf,0x0ffffff8);
        put32(buf+4,0x0fffffff);
        put32(buf+8,0x0fffffff);
        for (DWORD i=0;i<fat;i++) {
            if (store_sector(base+32+copy*fat+i)) return 1;
            if (!i) memzero(buf,512);
        }
    }
    if (label) {
        memcpy(buf,label,11);
        buf[11]=0x08;
    }
    if (store_sector(base+32+2*fat)) return 1;
    memzero(buf,512);
    put32(buf,0x41615252);
    put32(buf+484,0x61417272);
    put32(buf+488,clusters-1);
    put32(buf+492,3);
    put32(buf+508,0xaa550000);
    if (store_sector(base+1) || store_sector(base+7)) return 1;
    memzero(buf,512);
    buf[0]=0xeb; buf[1]=0x58; buf[2]=0x90;
    memcpy(buf+3,"LWOS    ",8);
    buf[12]=2; buf[13]=1; buf[14]=32; buf[16]=2;
    buf[21]=0xf8; buf[24]=63; buf[26]=255;
    put32(buf+28,base); put32(buf+32,size); put32(buf+36,fat);
    put32(buf+44,2); buf[48]=1; buf[50]=6;
    buf[64]=0x80; buf[66]=0x29; put32(buf+67,0x50340000^base);
    memcpy(buf+71,"NO NAME    FAT32   ",19);
    if (label) memcpy(buf+71,label,11);
    buf[90]=0xeb; buf[91]=0xfe;
    buf[510]=0x55; buf[511]=0xaa;
    return store_sector(base+6) || disk->flush(disk) || store_sector(base);
}

int main(int argc,char **argv) {
    int apply=argc>1 && !strcmp(argv[argc-1],"--apply");
    if (apply) argc--;
    int create=argc==5 && !strcmp(argv[1],"create");
    int remove=argc==3 && !strcmp(argv[1],"delete");
    int fmt=argc==3 && !strcmp(argv[1],"format");
    int init=argc==4 && !strcmp(argv[1],"init");
    int check=argc==3 && !apply && !strcmp(argv[1],"check");
    if (!create && !remove && !fmt && !init && !check && !(argc==2 && !apply && !strcmp(argv[1],"list"))) {
        printf("part list | create SLOT START_LBA MiB | delete SLOT | format SLOT\n");
        printf("part init SLOT LABEL | check SLOT (read only)\n");
        printf("Slots 2-4. Preview by default. Append --apply to write lab disk.\n");
        return 1;
    }
    if (lw_blk_count()!=1 || !(disk=lw_blk_get(0)) || disk->sector_size!=512 ||
        !disk->read || disk->read(disk,0,1,original))
        return fail("requires one readable 512-byte-sector disk");
    memcpy(entries,original+TABLE,64);
    int lab=disk->sectors==END && equal(original+440,(PCBYTE)"P04L",4);
    if (argc==2) return list(lab && valid());
    if (!lab) return fail("requires P04 marked lab image");
    if (!valid()) return fail("unexpected layout or BPB");
    DWORD slot=number(argv[2]);
    if (slot<2 || slot>4) return fail("use slot 2-4");
    MBR_T *e=&entries[slot-1];
    if (create) {
        if (!empty(e)) return fail("slot occupied");
        DWORD mib=number(argv[4]);
        if (mib<33 || mib>(END-FIRST)/ALIGN) return fail("size 33-192 MiB");
        *e=(MBR_T){0,{254,255,255},12,{254,255,255},number(argv[3]),mib*ALIGN};
        if (!valid()) return fail("range, alignment or overlap");
    } else if (empty(e)) return fail("empty slot");
    if (check) return check_volume(slot);
    BYTE label[11];
    if (init) {
        if (!make_label(argv[3],label)) return fail("label: 1-11 letters, digits, _ or -");
        if (!blank_metadata(e)) return fail("metadata not blank or unreadable");
        printf("FAT32 label=%s\n",argv[3]);
    }
    printf("part: %s %s %u [%u,%u)\n",apply?"apply":"preview",argv[1],slot,e->lba,e->lba+e->lba_count);
    if (!apply) return 0;
    if (!disk->write || !disk->flush || disk->read(disk,0,1,buf) || !equal(buf,original,512))
        return fail("disk changed or read-only");
    if (fmt || init) {
        if (format(e,init ? label : 0)) return fail("format incomplete");
    } else {
        if (remove) memzero(e,sizeof(*e));
        memcpy(buf+TABLE+(slot-1)*16,e,16);
        if (store_sector(0)) return fail("MBR write or verify failed");
    }
    if (disk->flush(disk)) return fail("flush failed");
    if ((fmt || init) && check_volume(slot)) return 1;
    printf("part: %s OK\n",argv[1]);
    return 0;
}
