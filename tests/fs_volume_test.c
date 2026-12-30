/* Exercise real FAT32 geometry on an isolated host image. */
#include "fs.h"
#include "mem.h"
#include "string.h"

extern int open(const char *, int, ...);
extern long pread(int, void *, unsigned long, long);
extern long pwrite(int, const void *, unsigned long, long);
extern long lseek(int, long, int);
extern int close(int);
extern int fsync(int);
extern int printf(const char *, ...);
static int fd;
static BYTE seen[65536], data[70000], output[70000];
static int rd(PBLKDEV dev,QWORD lba,DWORD count,PVOID buf) {
    (void)dev;
    return pread(fd,buf,count*512,(long)(lba*512))==count*512 ? 0 : -1;
}
static int wr(PBLKDEV dev,QWORD lba,DWORD count,PCVOID buf) {
    (void)dev;
    return pwrite(fd,buf,count*512,(long)(lba*512))==count*512 ? 0 : -1;
}
static int flush(PBLKDEV dev) { (void)dev;return fsync(fd); }
#define CHECK(cond) do {if (!(cond)) {printf("FAIL %d: %s\n",__LINE__,#cond);return 1;}} while (0)
int main(int argc,char **argv) {
    CHECK(argc==2 || argc==3);
    fd=open(argv[1],2);
    CHECK(fd>=0);
    BLKDEV dev={.sector_size=512,.sectors=lseek(fd,0,2)/512,.read=rd,.write=wr,.flush=flush};
    FS_VOLUME fs;
    CHECK(!fs_mount(&fs,&dev));
    DWORD size=fs.sectors_per_cluster*512;
    printf("FAT32 cluster size %u\n",size);
    FS_REPLACE tx={0};
    CHECK(!fs_touch(&fs,"/TEST/EMPTY"));
    for (int i=0;i<16*fs.sectors_per_cluster+2;i++) {
        char path[]="/TEST/0000.DAT";
        for (int j=0;j<4;j++)path[9-j]='0'+(i>>(j*3)&7);
        CHECK(!fs_touch(&fs,path));
    }
    CHECK(!fs_replace_begin(&fs,"/TEST/NEW.BIN",&tx));
    DWORD n;
    for (DWORD i=0;i<sizeof(data);i++)data[i]=(BYTE)(i%251);
    CHECK(!fs_file_write(&tx.file,data,sizeof(data),&n) && n==sizeof(data));
    CHECK(!fs_replace_finish(&tx,0));
    CHECK(!fs_mount(&fs,&dev));
    FS_FILE f={0};
    SFT_T e;
    CHECK(!fs_file_open(&fs,"/TEST/NEW.BIN",&f));
    CHECK(!fs_file_seek(&f,size-17,FS_SEEK_SET));
    CHECK(!fs_file_read(&f,output,70,&n) && n==70);
    for (DWORD i=0;i<n;i++)CHECK(output[i]==data[size-17+i]);
    CHECK(!fs_file_seek(&f,0,FS_SEEK_SET));
    CHECK(!fs_file_read(&f,output,sizeof(output),&n) && n==sizeof(output));
    for (DWORD i=0;i<n;i++)CHECK(output[i]==data[i]);
    CHECK(!fs_file_close(&f));
    CHECK(!fs_mkdir(&fs,"/Long directory"));
    CHECK(!fs_rename(&fs,"/TEST/NEW.BIN","/Long directory/更新文件 and a long name.bin"));
    CHECK(!fs_lookup(&fs,"/LONG DIRECTORY/更新文件 AND A LONG NAME.BIN",&e) && e.length==sizeof(data));
    CHECK(fs_rmdir(&fs,"/Long directory")==FS_ERR_EXISTS);
    CHECK(!fs_set_timestamp(&fs,"/Long directory/更新文件 and a long name.bin",0x5821,0x4200));
    CHECK(!fs_rename(&fs,"/Long directory/更新文件 and a long name.bin","/TEST/SECOND.BIN"));
    CHECK(!fs_rmdir(&fs,"/Long directory"));
    CHECK(!fs_replace_begin(&fs,"/TEST/a second long name.txt",&tx));
    CHECK(!fs_file_write(&tx.file,data,100,&n));
    CHECK(!fs_replace_finish(&tx,0));
    CHECK(!fs_lookup(&fs,"/TEST/a second long name.txt",&e) && e.length==100);
    CHECK(!fs_remove(&fs,"/TEST/a second long name.txt"));
    FS_REPORT report;
    CHECK(!fs_check(&fs,seen,sizeof(seen),&report));
    CHECK(!report.invalid_chains && !report.orphan_clusters && !report.wrong_lengths &&
          !report.shared_clusters && !report.fat_mismatches && !report.boot_errors && !report.info_errors);
    if (argc==3) {
        CHECK(!fs_rename(&fs,"/TEST/SECOND.BIN","/TEST/Long file name for testing.bin"));
        CHECK(!fs_sync(&fs));
        CHECK(!close(fd));
        return 0;
    }
    CHECK(!fs_remove(&fs,"/TEST"));
    CHECK(!fs_check(&fs,seen,sizeof(seen),&report) && !report.files && !report.orphan_clusters);
    CHECK(!close(fd));
    return 0;
}
