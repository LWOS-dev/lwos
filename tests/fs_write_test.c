/* Host test: gcc -fno-builtin -ffunction-sections -fdata-sections
 * -Wl,--gc-sections -Ilib/include tests/fs_write_test.c lib/src/{fs,mem,string}.c
 */
#include "fs.h"
#include "mem.h"
#include "string.h"
extern int printf(const char *, ...);
static BYTE disk[20][512];
static int writes, fail_at, read_fail, flush_fail;
static int rd(PBLKDEV d, QWORD lba, DWORD count, PVOID out) {
    (void)d;
    if (read_fail || lba >= 20 || count != 1)return -1;
    memcpy(out, disk[lba], 512); return 0;
}
static int wr(PBLKDEV d, QWORD lba, DWORD count, PCVOID in) {
    (void)d;
    if (++writes == fail_at || lba >= 20 || count != 1)return -1;
    memcpy(disk[lba], in, 512); return 0;
}
static int flush(PBLKDEV d) { (void)d; return flush_fail ? -1 : 0; }
static BLKDEV dev = {.sector_size=512, .sectors=20, .read=rd, .write=wr, .flush=flush};
static void put32(PBYTE p, DWORD v) {
    for (int i=0;i<4;i++)p[i]=(BYTE)(v >> (i*8));
}
static DWORD get32(PCBYTE p) {
    return (DWORD)p[0] | ((DWORD)p[1]<<8) | ((DWORD)p[2]<<16) | ((DWORD)p[3]<<24);
}
static void fat(DWORD c, DWORD v) {
    put32(disk[1]+c*4, v); put32(disk[2]+c*4, v);
}
static void fixture(PFS_VOLUME fs) {
    memzero(disk, sizeof(disk)); memzero(fs, sizeof(*fs));
    writes=fail_at=read_fail=flush_fail=0;
    fs->device=&dev; fs->mounted=1; fs->sectors_per_cluster=1;
    fs->fat_lba=fs->fat_base_lba=1; fs->fat_sectors=1;
    fs->fat_count=2; fs->fat_mirrored=1;
    fs->data_lba=3; fs->root_cluster=2; fs->cluster_count=8;
    fat(2, 0x0fffffff);
}
#define CHECK(x) do {if (!(x)) {printf("FAIL %d: %s\n",__LINE__,#x);return 1;}} while(0)
int main(void) {
    FS_VOLUME fs; FS_FILE f={0}; SFT_T e; FEP_T pos;
    BYTE data[1200], out[1200]; DWORD n;
    for(int i=0;i<1200;i++)data[i]=(BYTE)(i%251);
    fixture(&fs);
    DWORD value=0xdeadbeef;
    read_fail=1;
    CHECK(get_fat(&fs,0,&value)==FS_ERR_RANGE);
    CHECK(get_fat(&fs,1,&value)==FS_ERR_RANGE);
    CHECK(get_fat(&fs,fs.cluster_count+2,&value)==FS_ERR_RANGE);
    CHECK(get_fat(&fs,0xffffffffu,&value)==FS_ERR_RANGE);
    CHECK(value==0xdeadbeef);
    read_fail=0;
    CHECK(!get_fat(&fs,2,&value) && value==0x0fffffff);
    DWORD available;
    CHECK(!fs_space(&fs,&available) && available==7);
    fs.cluster_hint=9;
    fat(9,0xfffffff);
    CHECK(!find_free_cluser(&fs,&available) && available==3);
    CHECK(!fs_space(&fs,&available) && available==6);
    fixture(&fs);
    FS_REPORT report;
    BYTE seen[1];
    CHECK(!fs_check(&fs,seen,sizeof(seen),&report) && report.free_clusters==7);
    CHECK(!fs_check(&fs,seen,sizeof(seen),&report) && !writes);
    fat(3,3);fat(4,0x0fffffff);
    CHECK(!dir_create_entry(&fs,2,"LOOP    BIN",&e,&pos));
    CHECK(!dir_update_entry(&fs,&pos,3,512));
    CHECK(!dir_create_entry(&fs,2,"BAD     BIN",&e,&pos));
    CHECK(!dir_update_entry(&fs,&pos,0,0));
    put32(disk[3]+pos.pos+28,5);
    disk[2][12]=4;
    fs.fsinfo_lba=12;fs.boot_lba=13;fs.backup_lba=14;
    disk[14][0]=1;
    int before_check=writes;
    CHECK(!fs_check(&fs,seen,sizeof(seen),&report));
    CHECK(report.shared_clusters==1 && report.orphan_clusters==1 && report.wrong_lengths==1);
    CHECK(report.fat_mismatches==1 && report.info_errors==1 && report.boot_errors==1);
    CHECK(writes==before_check);
    fixture(&fs);
    FS_REPLACE tx={0};
    CHECK(!fs_replace_begin_parents(&fs,"/PARENT/NEW.BIN",&tx));
    CHECK(fs_replace_finish(&tx,FS_ERR_FORMAT)==FS_ERR_FORMAT);
    CHECK(!fs_lookup(&fs,"/PARENT",&e) && (e.attr&16));
    CHECK(fs_lookup(&fs,"/PARENT/NEW.BIN",&e)==FS_PATH_ERROR);
    fixture(&fs);
    CHECK(!fs_replace_begin(&fs,"/KEEP.BIN",&tx));
    CHECK(!fs_file_write(&tx.file,data,700,&n) && n==700);
    CHECK(!fs_replace_finish(&tx,0));
    CHECK(!fs_replace_begin(&fs,"/KEEP.BIN",&tx));
    CHECK(!fs_file_write(&tx.file,"lost",4,&n));
    CHECK(fs_replace_finish(&tx,FS_ERR_FORMAT)==FS_ERR_FORMAT);
    CHECK(!fs_file_open(&fs,"/KEEP.BIN",&f));
    CHECK(!fs_file_read(&f,out,sizeof(out),&n) && n==700);
    for (DWORD i=0;i<n;i++)CHECK(out[i]==data[i]);
    CHECK(!fs_file_close(&f));
    CHECK(!fs_replace_begin(&fs,"/KEEP.BIN",&tx));
    CHECK(!fs_file_write(&tx.file,"new",3,&n));
    fail_at=writes+2; /* target sector fails after temporary entry is removed */
    CHECK(fs_replace_finish(&tx,0)==FS_ERR_IO);
    CHECK(!fs_lookup(&fs,"/KEEP.BIN",&e) && e.length==700);
    CHECK(!fs_replace_begin(&fs,"/KEEP.BIN",&tx));
    CHECK(!fs_file_write(&tx.file,"new",3,&n));
    CHECK(!fs_replace_finish(&tx,0));
    CHECK(!fs_lookup(&fs,"/KEEP.BIN",&e) && e.length==3);
    CHECK(!get32(disk[1]+12) && !get32(disk[1]+16));
    fixture(&fs);
    CHECK(dir_create_entry(&fs,2,"WRITE   TXT",&e,&pos)==0);
    CHECK(fs_file_open(&fs,"/WRITE.TXT",&f)==0);
    CHECK(fs_file_write(&f,0,0,&n)==0 && n==0 && !f.first_cluster);
    CHECK(fs_file_write(&f,data,700,&n)==0 && n==700 && f.length==700);
    CHECK(f.first_cluster==3 && get32(disk[1]+12)==4 && get32(disk[2]+12)==4);
    CHECK(disk[5][188]==0 && disk[5][511]==0);
    CHECK(fs_file_seek(&f,0,FS_SEEK_SET)==0);
    CHECK(fs_file_read(&f,out,1200,&n)==0 && n==700);
    for(int i=0;i<700;i++)CHECK(out[i]==data[i]);
    CHECK(fs_file_seek(&f,500,FS_SEEK_SET)==0);
    CHECK(fs_file_write(&f,"abcdefghijklmnopqrst",20,&n)==0 && n==20 && f.length==700);
    CHECK(fs_file_seek(&f,499,FS_SEEK_SET)==0);
    CHECK(fs_file_read(&f,out,22,&n)==0 && out[0]==data[499] && out[1]=='a' && out[20]=='t' && out[21]==data[520]);
    CHECK(fs_file_seek(&f,0,FS_SEEK_END)==0);
    CHECK(fs_file_write(&f,data,500,&n)==0 && f.length==1200 && f.position==1200);
    CHECK(fs_file_close(&f)==0 && fs_file_open(&fs,"/WRITE.TXT",&f)==0 && f.length==1200);
    CHECK(fs_file_seek(&f,700,FS_SEEK_SET)==0);
    CHECK(fs_file_read(&f,out,500,&n)==0 && n==500);
    for(int i=0;i<500;i++)CHECK(out[i]==data[i]);
    CHECK(fs_file_write(&f,data,0xffffffffu,&n)==FS_ERR_RANGE && n==0);
    CHECK(fs_file_write(&f,0,1,&n)==FS_ERR_ARGUMENT);
    CHECK(fs_file_write(&f,data,1,0)==FS_ERR_ARGUMENT);
    disk[3][11]|=1;
    CHECK(fs_file_write(&f,data,1,&n)==FS_ERR_READ_ONLY);
    disk[3][11]&=~1;
    CHECK(fs_file_close(&f)==0);

    /* 只剩一个空闲簇：第一轮可提交，第二轮报告空间不足。 */
    fixture(&fs); CHECK(dir_create_entry(&fs,2,"FULL    TXT",&e,&pos)==0);
    for(DWORD c=4;c<10;c++)fat(c,0xfffffff);
    CHECK(fs_file_open(&fs,"/FULL.TXT",&f)==0);
    CHECK(fs_file_write(&f,data,700,&n)==FS_ERR_NOFREE && n==512 && f.length==512 && f.position==512);
    CHECK(!f.write_failed && get32(disk[3]+28)==512);
    CHECK(fs_file_close(&f)==0);

    /* 数据写失败：未引用的新簇被回收，句柄需关闭。 */
    fixture(&fs); CHECK(dir_create_entry(&fs,2,"FAIL    TXT",&e,&pos)==0);
    CHECK(fs_file_open(&fs,"/FAIL.TXT",&f)==0);
    fail_at=writes+3; /* 两份 FAT 写成功，数据写失败。 */
    CHECK(fs_file_write(&f,data,20,&n)==FS_ERR_IO && !n && !f.length && f.write_failed);
    CHECK(get32(disk[1]+12)==0 && get32(disk[2]+12)==0);
    CHECK(fs_file_read(&f,out,1,&n)==FS_ERR_IO);
    CHECK(fs_file_close(&f)==0);

    /* 目录项写失败：文件首簇仍未知，不释放可能已发布的簇。 */
    fixture(&fs); CHECK(dir_create_entry(&fs,2,"META    TXT",&e,&pos)==0);
    CHECK(fs_file_open(&fs,"/META.TXT",&f)==0);
    fail_at=writes+4;
    CHECK(fs_file_write(&f,data,20,&n)==FS_ERR_IO && !n && !f.length && f.write_failed);
    CHECK(get32(disk[1]+12)!=0 && get32(disk[3]+28)==0);
    CHECK(fs_file_close(&f)==0);

    /* 原有长度以内的断链不可当作正常追加来补。 */
    fixture(&fs); CHECK(dir_create_entry(&fs,2,"SHORT   TXT",&e,&pos)==0);
    fat(3,0xfffffff); CHECK(dir_update_entry(&fs,&pos,3,700)==0);
    CHECK(fs_file_open(&fs,"/SHORT.TXT",&f)==0);
    CHECK(fs_file_seek(&f,512,FS_SEEK_SET)==0);
    CHECK(fs_file_write(&f,data,10,&n)==FS_ERR_FORMAT && n==0);
    CHECK(fs_file_close(&f)==0);

    fixture(&fs); CHECK(dir_create_entry(&fs,2,"SYNC    TXT",&e,&pos)==0);
    CHECK(fs_file_open(&fs,"/SYNC.TXT",&f)==0); flush_fail=1;
    CHECK(fs_file_write(&f,data,10,&n)==FS_ERR_IO && n==0 && f.write_failed);
    CHECK(fs_file_close(&f)==0);
    /* 第二份 FAT 连接失败：已提交的 512 字节保留，不能释放新簇。 */
    fixture(&fs); CHECK(dir_create_entry(&fs,2,"LINK    TXT",&e,&pos)==0);
    CHECK(fs_file_open(&fs,"/LINK.TXT",&f)==0);
    fail_at=writes+9;
    CHECK(fs_file_write(&f,data,700,&n)==FS_ERR_IO && n==512 && f.length==512);
    CHECK(f.write_failed && get32(disk[1]+12)==4 && get32(disk[2]+12)!=4);
    CHECK(get32(disk[1]+16)!=0);
    CHECK(fs_file_close(&f)==0);

    /* 现有碎片链覆盖不分配新簇。 */
    fixture(&fs); CHECK(dir_create_entry(&fs,2,"FRAG    TXT",&e,&pos)==0);
    fat(3,7);fat(7,0xfffffff);CHECK(dir_update_entry(&fs,&pos,3,700)==0);
    CHECK(fs_file_open(&fs,"/FRAG.TXT",&f)==0);
    CHECK(fs_file_seek(&f,500,FS_SEEK_SET)==0);
    CHECK(fs_file_write(&f,data,30,&n)==0 && n==30 && f.length==700);
    CHECK(disk[4][500]==data[0] && disk[8][0]==data[12] && get32(disk[1]+16)==0);
    CHECK(fs_file_close(&f)==0);
    fixture(&fs); CHECK(dir_create_entry(&fs,2,"TRUNC   TXT",&e,&pos)==0);
    CHECK(fs_file_open(&fs,"/TRUNC.TXT",&f)==0);
    CHECK(fs_file_write(&f,data,1200,&n)==0 && n==1200);
    DWORD old=f.first_cluster;
    CHECK(fs_file_truncate(&f)==0 && !f.length && !f.position && !f.first_cluster);
    CHECK(get32(disk[1]+old*4)==0 && get32(disk[2]+old*4)==0);
    CHECK(fs_file_write(&f,"short\n",6,&n)==0 && n==6);
    CHECK(fs_file_close(&f)==0 && fs_file_open(&fs,"/TRUNC.TXT",&f)==0);
    CHECK(f.length==6 && fs_file_read(&f,out,1200,&n)==0 && n==6);
    CHECK(fs_file_truncate(&f)==0 && fs_file_truncate(&f)==0);
    f.attr|=1;CHECK(fs_file_truncate(&f)==FS_ERR_READ_ONLY);
    CHECK(fs_file_close(&f)==0 && fs_file_truncate(&f)==FS_ERR_BAD_HANDLE);

    fixture(&fs); CHECK(dir_create_entry(&fs,2,"CYCLE   TXT",&e,&pos)==0);
    fat(3,4);fat(4,3);CHECK(dir_update_entry(&fs,&pos,3,700)==0);
    CHECK(fs_file_open(&fs,"/CYCLE.TXT",&f)==0);
    CHECK(fs_file_truncate(&f)==FS_ERR_FORMAT && f.length==700);
    CHECK(get32(disk[1]+12)==4 && get32(disk[1]+16)==3);
    CHECK(fs_file_close(&f)==0);

    fixture(&fs); CHECK(dir_create_entry(&fs,2,"FAILTR  TXT",&e,&pos)==0);
    CHECK(fs_file_open(&fs,"/FAILTR.TXT",&f)==0);
    CHECK(fs_file_write(&f,data,700,&n)==0);
    old=f.first_cluster;fail_at=writes+1;
    CHECK(fs_file_truncate(&f)==FS_ERR_IO && f.write_failed && f.length==700);
    CHECK(get32(disk[1]+old*4)!=0);
    CHECK(fs_file_close(&f)==0);
    fixture(&fs);
    CHECK(dir_create_entry(&fs,2,"DUMMY   IMG",&e,&pos)==0);
    fat(3,6);
    fat(6,0x0fffffff);
    memcpy(disk[4],data,512);
    memcpy(disk[7],data+512,188);
    CHECK(dir_update_entry(&fs,&pos,3,700)==0);
    DWORD start, length;
    int baseline = writes;
    dev.sectors = 10;
    CHECK(fs_stage_tail(&fs,"/DUMMY.IMG",1,&start,&length)==FS_ERR_RANGE);
    dev.sectors = 20;
    for (int i=11;i<20;i++) disk[i][0]=0xa5;
    fat(9,0x0fffffff);
    CHECK(fs_stage_tail(&fs,"/DUMMY.IMG",1,&start,&length)==FS_ERR_NOFREE);
    fat(9,0);
    fat(6,3);
    CHECK(fs_stage_tail(&fs,"/DUMMY.IMG",1,&start,&length)==FS_ERR_FORMAT);
    fat(6,0x0fffffff);
    CHECK(fs_stage_tail(&fs,"/DUMMY.IMG",0,&start,&length)==0);
    CHECK(writes==baseline && start==9 && length==700);
    fail_at=writes+5; /* first data write after reserving two mirrored entries */
    CHECK(fs_stage_tail(&fs,"/DUMMY.IMG",1,&start,&length)==FS_ERR_IO);
    CHECK(fs_lookup(&fs,"/DUMMY.IMG",&e)==0 && e.cluster==3);
    CHECK(get32(disk[1]+32)==0 && get32(disk[2]+36)==0);
    CHECK(fs_stage_tail(&fs,"/DUMMY.IMG",1,&start,&length)==0);
    CHECK(fs_file_open(&fs,"/DUMMY.IMG",&f)==0 && f.first_cluster==8);
    CHECK(fs_file_read(&f,out,sizeof(out),&n)==0 && n==700);
    for (DWORD i=0;i<n;i++) CHECK(out[i]==data[i]);
    CHECK(fs_file_close(&f)==0);
    for (int i=1;i<=2;i++) {
        CHECK(get32(disk[i]+12)==0 && get32(disk[i]+24)==0);
        CHECK(get32(disk[i]+32)==9 && get32(disk[i]+36)==0x0fffffff);
    }
    baseline=writes;
    CHECK(fs_stage_tail(&fs,"/DUMMY.IMG",1,&start,&length)==0 && writes==baseline);
    for (int i=11;i<20;i++) CHECK(disk[i][0]==0xa5);
    dev.sectors = 11;
    CHECK(fs_stage_tail(&fs,"/DUMMY.IMG",0,&start,&length)==0 && start==9);
    printf("PASS: volume tail planning, fragmented copy, rollback and repeat move\n");
    printf("PASS: file write, truncate/rewrite, cyclic chain and I/O failure cleanup\n");
    return 0;
}
