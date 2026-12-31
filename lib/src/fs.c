#include "fs.h"
#include "mem.h"
#include "string.h"

/* 磁盘字段按字节读取, 不依赖指针对齐或 C 结构布局。 */
static WORD read16(PCBYTE p) {
    return (WORD)p[0] | ((WORD)p[1] << 8);
}

static DWORD read32(PCBYTE p) {
    return (DWORD)read16(p) | ((DWORD)read16(p + 2) << 16);
}
static void write16(PBYTE p, WORD v) {
    p[0] = (BYTE)v;
    p[1] = (BYTE)(v >> 8);
}
static void write32(PBYTE p, DWORD v) {
    write16(p, (WORD)v);
    write16(p + 2, (WORD)(v >> 16));
}

static int read_sector(PFS_VOLUME fs, QWORD lba) {
    if (!fs->device || !fs->device->read || lba >= fs->device->sectors)
        return FS_ERR_IO;
    return fs->device->read(fs->device, lba, 1, fs->buffer) ? FS_ERR_IO : 0;
}
static int write_sector(PFS_VOLUME fs, QWORD lba) {
    if (!fs->device || !fs->device->write || lba >= fs->device->sectors)
        return FS_ERR_IO;
    return fs->device->write(fs->device, lba, 1, fs->buffer) ? FS_ERR_IO : 0;
}

static int valid_cluster(PFS_VOLUME fs, DWORD c) {
    return c >= 2 && c - 2 < fs->cluster_count;
}

static QWORD cluster_to_lba(PFS_VOLUME fs, DWORD c) {
    return (QWORD)fs->data_lba + (QWORD)(c - 2) * fs->sectors_per_cluster;
}

/* 1: 有下一簇, 0: 链结束, <0: 错误。 */
int next_cluster(PFS_VOLUME fs, DWORD current, PDWORD next) {
    if (!valid_cluster(fs, current))
        return FS_ERR_FORMAT;
    int err = read_sector(fs, (QWORD)fs->fat_lba + current / 128);
    if (err)
        return err;
    DWORD c = read32(fs->buffer + (current % 128) * 4) & 0x0fffffffu;
    if (c >= 0x0ffffff8u)
        return 0;
    if (!valid_cluster(fs, c) || c >= 0x0ffffff0u)
        return FS_ERR_FORMAT;
    *next = c;
    return 1;
}

int fat_read_fte(PFS_VOLUME fs, DWORD dir_cluster, int index, PSFT_T p) {
    if (!fs || !fs->mounted)
        return FS_ERR_NOT_MOUNTED;
    if (index < 0 || !p)
        return FS_ERR_FORMAT;
    DWORD sector_index = (DWORD)index / 16;
    DWORD hops = sector_index / fs->sectors_per_cluster;
    if (hops >= fs->cluster_count)
        return FS_ERR_FORMAT; /* 限制损坏或循环的簇链。 */
    DWORD c = dir_cluster;
    if (!valid_cluster(fs, c))
        return FS_ERR_FORMAT;
    for (DWORD i = 0; i < hops; i++) {
        int status = next_cluster(fs, c, &c);
        if (status <= 0)
            return status;
    }
    int err = read_sector(fs, cluster_to_lba(fs, c) + sector_index % fs->sectors_per_cluster);
    if (err)
        return err;
    PCBYTE e = fs->buffer + ((DWORD)index % 16) * 32;
    memzero(p, sizeof(*p));
    if (e[0] == 0)
        return FS_ENTRY_END;
    if (e[0] == 0xe5 || (e[11] & 0x0f) == 0x0f || (e[11] & 0x08))
        return FS_ENTRY_SKIP; /* 删除项、长文件名项、卷标。 */
    memcpy(p->name, (PVOID)e, 11);
    if ((BYTE)p->name[0] == 0x05)
        p->name[0] = (CHAR)0xe5;
    p->attr = e[11];
    p->cluster = (((DWORD)read16(e + 0x14) << 16) |
                  read16(e + 0x1a)) & 0x0fffffffu;
    if ((p->attr&0x10)&&
        p->cluster==0&&
        strncmp(p->name,"..         ",11)==0) {
        p->cluster=fs->root_cluster;
    }
    p->length = read32(e + 0x1c);
    return FS_ENTRY_VALID;
}
/* 遍历目录中的全部扇区及 FAT 链, 不依赖目录簇连续。 */
int dir_find(PFS_VOLUME fs, DWORD dir_cluster, PCSTR name,
             PSFT_T out, int is_dir) {
    if (!fs || !fs->mounted)
        return FS_ERR_NOT_MOUNTED;
    if (!name || !out || !valid_cluster(fs, dir_cluster))
        return FS_ERR_FORMAT;
    DWORD current = dir_cluster;
    for (DWORD hops = 0; hops < fs->cluster_count; hops++) {
        int entries = fs->sectors_per_cluster * 16;
        for (int i = 0; i < entries; i++) {
            int status = fat_read_fte(fs, current, i, out);
            if (status == FS_ENTRY_END || status < 0)
                return status;
            if (status == FS_ENTRY_SKIP)
                continue;
            if (strncmp(out->name, name, 11) == 0 &&
                (is_dir < 0 || !!(out->attr & 0x10) == !!is_dir))
                return FS_ENTRY_VALID;
        }
        int status = next_cluster(fs, current, &current);
        if (status <= 0)
            return status;
    }
    return FS_ERR_FORMAT;
}

/* src/length 是一个路径段, out 是空格填充的 8.3 名字。 */
static int make_name83(PCSTR src, int length, PSTR out) {
    int name_length = 0, ext_length = 0, extension = 0;
    if (!length)
        return 0;
    for (int i = 0; i < 11; i++)
        out[i] = ' ';
    for (int i = 0; i < length; i++) {
        BYTE ch = (BYTE)src[i];
        if (ch == '.') {
            if (!name_length || extension)
                return 0;
            extension = 1;
            continue;
        }
        if (ch <= 0x20 || ch >= 0x7f || ch == '"' || ch == '*' ||
            ch == '+' || ch == ',' || ch == ':' || ch == ';' ||
            ch == '<' || ch == '=' || ch == '>' || ch == '?' ||
            ch == '[' || ch == '\\' || ch == ']' || ch == '|')
            return 0;
        if (extension) {
            if (ext_length == 3)
                return 0;
            out[8 + ext_length++] = to_upper(ch);
        } else {
            if (name_length == 8)
                return 0;
            out[name_length++] = to_upper(ch);
        }
    }
    out[11] = 0;
    return name_length && (!extension || ext_length);
}

/* VFAT names are UTF-16 on disk. Paths use UTF-8, with ASCII case folding. */
enum { NAME_BYTES=255, LFN_SLOTS=20 };
static const BYTE lfn_offset[13]={1,3,5,7,9,14,16,18,20,22,24,28,30};

static int encode_name(PCSTR name, unsigned length, WORD *units) {
    if (!length || length>NAME_BYTES || name[0]==' ' || name[length-1]=='.' || name[length-1]==' ')
        return FS_PATH_ERROR;
    unsigned count=0;
    for (unsigned i=0;i<length;) {
        DWORD cp=(BYTE)name[i++];
        if (cp<32 || cp==127 || strchr("\"*/:<>?\\|",cp))return FS_PATH_ERROR;
        if (cp>=128) {
            unsigned extra=cp>=0xf0 ? 3 : cp>=0xe0 ? 2 : 1;
            if (cp<0xc2 || cp>0xf4 || i+extra>length)return FS_PATH_ERROR;
            cp&=0x3f>>extra;
            for (unsigned j=0;j<extra;j++) {
                BYTE next=(BYTE)name[i++];
                if ((next&0xc0)!=0x80)return FS_PATH_ERROR;
                cp=(cp<<6)|(next&63);
            }
            if ((extra==2 && cp<0x800) || (extra==3 && cp<0x10000) ||
                (cp>=0xd800 && cp<=0xdfff) || cp>0x10ffff)return FS_PATH_ERROR;
            if (cp>=0x10000) {
                cp-=0x10000;
                units[count++]=0xd800+(cp>>10);
                cp=0xdc00+(cp&1023);
            }
        }
        units[count++]=(WORD)cp;
    }
    return count;
}

static int decode_name(const WORD *units, unsigned length, PSTR name) {
    unsigned n=0;
    for (unsigned i=0;i<length;i++) {
        DWORD cp=units[i];
        if (!cp)break;
        if (cp==0xffff || cp<32 || cp=='/' || cp=='\\')return FS_ERR_FORMAT;
        if (cp>=0xd800 && cp<0xdc00) {
            if (++i>=length || units[i]<0xdc00 || units[i]>0xdfff)return FS_ERR_FORMAT;
            cp=0x10000+((cp-0xd800)<<10)+(units[i]-0xdc00);
        } else if (cp>=0xdc00 && cp<=0xdfff)return FS_ERR_FORMAT;
        unsigned extra=cp<128 ? 0 : cp<2048 ? 1 : cp<65536 ? 2 : 3;
        if (n+1+extra>NAME_BYTES)return FS_ERR_RANGE;
        if (!extra)name[n++]=(CHAR)cp;
        else {
            name[n++]=(CHAR)((extra==1 ? 0xc0 : extra==2 ? 0xe0 : 0xf0)|(cp>>(6*extra)));
            for (unsigned j=extra;j;j--)name[n++]=(CHAR)(0x80|((cp>>(6*(j-1)))&63));
        }
    }
    name[n]=0;
    return n ? 0 : FS_ERR_FORMAT;
}

static BYTE name_checksum(PCSTR alias) {
    BYTE sum=0;
    for (unsigned i=0;i<11;i++)sum=(BYTE)((sum>>1)+(sum<<7)+(BYTE)alias[i]);
    return sum;
}

static int long_name(PFS_VOLUME fs,DWORD dir,DWORD index,PCSTR alias,PSTR name) {
    WORD units[LFN_SLOTS*13];
    BYTE checksum=name_checksum(alias);
    for (unsigned part=1;part<=LFN_SLOTS && part<=index;part++) {
        FEP_T pos;
        int rc=dir_entry_pos(fs,dir,index-part,&pos);
        if (rc<=0)return rc ? rc : FS_ERR_FORMAT;
        rc=read_sector(fs,pos.lba);
        if (rc)return rc;
        PCBYTE raw=fs->buffer+pos.pos;
        if (raw[11]!=0x0f || raw[0]==0xe5)return part==1 ? 0 : FS_ERR_FORMAT;
        if ((raw[0]&~0x40)!=part || raw[13]!=checksum || raw[12] || read16(raw+26))
            return FS_ERR_FORMAT;
        for (unsigned i=0;i<13;i++)units[(part-1)*13+i]=read16(raw+lfn_offset[i]);
        if (raw[0]&0x40) {
            rc=decode_name(units,part*13,name);
            return rc ? rc : (int)part;
        }
    }
    return index ? FS_ERR_FORMAT : 0;
}

int fs_display_name(PFS_VOLUME fs,DWORD dir,DWORD index,const SFT_T *entry,PSTR name) {
    if (!entry || !name)return FS_ERR_ARGUMENT;
    int rc=long_name(fs,dir,index,entry->name,name);
    if (rc>0)return 0;
    if (rc<0 && rc!=FS_ERR_FORMAT && rc!=FS_ERR_RANGE)return rc;
    unsigned n=0;
    for (unsigned i=0;i<8 && entry->name[i]!=' ';i++)name[n++]=entry->name[i];
    if (entry->name[8]!=' ') {
        name[n++]='.';
        for (unsigned i=8;i<11 && entry->name[i]!=' ';i++)name[n++]=entry->name[i];
    }
    name[n]=0;
    return 0;
}

static int name_equal(PCSTR a,PCSTR b,unsigned length) {
    for (unsigned i=0;i<length;i++)
        if (!a[i] || to_upper((BYTE)a[i])!=to_upper((BYTE)b[i]))return 0;
    return !a[length];
}

static int find_component(PFS_VOLUME fs,DWORD dir,PCSTR text,unsigned length,
                          PSFT_T out,PFEP_T pos,int is_dir) {
    CHAR alias[12];
    if (make_name83(text,length,alias)) {
        int rc=dir_find_entry(fs,dir,alias,out,pos,is_dir);
        if (rc!=FS_ENTRY_END)return rc;
    } else {
        WORD units[NAME_BYTES];
        if (encode_name(text,length,units)<0)return FS_PATH_ERROR;
    }
    DWORD current=dir,index=0;
    for (DWORD hops=0;hops<fs->cluster_count;hops++) {
        for (int i=0;i<16*fs->sectors_per_cluster;i++,index++) {
            SFT_T entry;
            int rc=fat_read_fte(fs,current,i,&entry);
            if (rc<=0)return rc;
            if (rc!=FS_ENTRY_VALID || (is_dir>=0 && !!(entry.attr&16)!=is_dir))continue;
            CHAR name[256];
            rc=long_name(fs,dir,index,entry.name,name);
            if (rc==FS_ERR_RANGE || rc==FS_ERR_FORMAT)continue;
            if (rc<0)return rc;
            if (rc && name_equal(name,text,length)) {
                *out=entry;
                pos->lba=cluster_to_lba(fs,current)+i/16;
                pos->pos=i%16*32;
                return FS_ENTRY_VALID;
            }
        }
        int rc=next_cluster(fs,current,&current);
        if (rc<=0)return rc;
    }
    return FS_ERR_FORMAT;
}

/* 第一版无当前工作目录, 相对和绝对路径都从卷根目录开始。 */
/* pos 可为空; 非空时同时返回最终目录项的磁盘位置。 */
static int lookup_impl(PFS_VOLUME fs, PCSTR path, PSFT_T out,
                       PFEP_T pos, int missing_error) {
    if (!fs || !fs->mounted)
        return FS_ERR_NOT_MOUNTED;
    if (!path || !out)
        return FS_PATH_ERROR;
    PCSTR p = path;
    skip_ws(&p);
    DWORD current = fs->root_cluster;
    while (*p == '/')
        p++;
    if (!*p) {
        if (pos)
            return FS_ERR_ARGUMENT; /* 根目录没有对应的父目录项。 */
        memzero(out, sizeof(*out));
        out->attr = 0x10;
        out->cluster = current;
        return 0;
    }
    for (;;) {
        PCSTR end = p;
        /* 最长短名字为 8 + 点 + 3, 提前限制长度。 */
        int length = 0;
        while (*end && *end != '/') {
            if (++length > NAME_BYTES)
                return FS_PATH_ERROR;
            end++;
        }
        PCSTR next = end;
        while (*next == '/')
            next++;
        int directory = *next || *end == '/';
        SFT_T entry;
        FEP_T entry_pos;
        int status=find_component(fs,current,p,length,&entry,&entry_pos,directory ? 1 : -1);
        if (status < 0)
            return status;
        if (status == FS_ENTRY_END)
            return missing_error;
        if (!*next) {
            *out = entry;
            if (pos)
                *pos = entry_pos;
            return 0;
        }
        current = entry.cluster;
        p = next;
    }
}
static int check_file(PFS_FILE file) {
    if (!file || !file->opened)return FS_ERR_BAD_HANDLE;
    if (file->write_failed)return FS_ERR_IO;
    if (!file->volume || !file->volume->mounted)return FS_ERR_NOT_MOUNTED;
    if (!file->volume->device || !file->volume->device->read)return FS_ERR_IO;
    if (!file->volume->sectors_per_cluster)return FS_ERR_FORMAT;
    if (file->position > file->length)return FS_ERR_RANGE;
    return 0;
}
int fs_lookup(PFS_VOLUME fs, PCSTR path, PSFT_T out) {
    return lookup_impl(fs, path, out, 0, FS_PATH_ERROR);
}
// 只是返回簇号，不构造文件指针
int resolve_path(PFS_VOLUME fs, PCSTR path, PDWORD cluster) {
    if (!cluster)
        return FS_PATH_ERROR;
    SFT_T entry;
    int status = fs_lookup(fs, path, &entry);
    if (status)
        return status;
    *cluster = entry.cluster;
    return 0;
}
/* 所有检查成功后再提交句柄，失败不改变调用方状态。 */
int fs_file_open(PFS_VOLUME fs, PCSTR path, PFS_FILE fp) {
    if (!fp)return FS_ERR_ARGUMENT;
    if (fp->opened)return FS_ERR_BAD_HANDLE;
    if (!path)return FS_ERR_ARGUMENT;
    SFT_T entry;
    int err = lookup_impl(fs, path, &entry, 0, FS_ERR_NOT_FOUND);
    if (err)return err;
    if (entry.attr & 0x10)return FS_ERR_IS_DIR;
    if ((entry.cluster && !valid_cluster(fs, entry.cluster)) ||
        (entry.length && !entry.cluster))return FS_ERR_FORMAT;
    FS_FILE opened = {0};
    opened.volume = fs;
    opened.first_cluster = entry.cluster;
    opened.length = entry.length;
    opened.attr = entry.attr;
    /* 保存目录项位置，供写入提交首簇和长度。 */
    err = lookup_impl(fs, path, &entry, &opened.entry_pos, FS_ERR_NOT_FOUND);
    if (err)return err;
    opened.opened = 1;
    *fp = opened;
    return 0;
}

/* 将簇缓存定位到指定序号；不修改文件的字节位置。 */
static int file_cluster(PFS_FILE file, DWORD target, PDWORD out) {
    PFS_VOLUME fs = file->volume;
    if (target >= fs->cluster_count)return FS_ERR_FORMAT;
    DWORD c = file->first_cluster, index = 0;
    if (file->current_cluster && file->current_cluster_index <= target) {
        c = file->current_cluster;
        index = file->current_cluster_index;
    }
    if (!valid_cluster(fs, c))return FS_ERR_FORMAT;
    while (index < target) {
        int status = next_cluster(fs, c, &c);
        if (status < 0)return status;
        if (!status)return FS_ERR_FORMAT;
        index++;
    }
    file->current_cluster = c;
    file->current_cluster_index = index;
    *out = c;
    return 0;
}

int fs_file_read(PFS_FILE file, PVOID buffer, DWORD count, PDWORD read_count) {
    if (read_count)*read_count = 0;
    int err = check_file(file);
    if (err)return err;
    if (!read_count || (count && !buffer))return FS_ERR_ARGUMENT;
    DWORD remaining = file->length - file->position;
    if (remaining > count)remaining = count;
    PBYTE dst = buffer;
    while (remaining) {
        DWORD c;
        DWORD sector=file->position/512;
        DWORD spc=file->volume->sectors_per_cluster;
        err = file_cluster(file, sector/spc, &c);
        if (err)return err;
        err = read_sector(file->volume, cluster_to_lba(file->volume, c)+sector%spc);
        if (err)return err;
        DWORD offset = file->position % 512;
        DWORD amount = 512 - offset;
        if (amount > remaining)amount = remaining;
        memcpy(dst, file->volume->buffer + offset, amount);
        dst += amount;
        file->position += amount;
        *read_count += amount;
        remaining -= amount;
    }
    return 0;
}

int fs_mount(PFS_VOLUME fs, PBLKDEV device) {
    return fs_mount_partition(fs, device, 0);
}

int fs_mount_partition(PFS_VOLUME fs, PBLKDEV device, DWORD slot) {
    if (!fs)
        return FS_ERR_FORMAT;
    memzero(fs, sizeof(*fs));
    fs->device = device;
    fs->mounted = 0;
    if (!fs->device || !fs->device->read || fs->device->sector_size != sizeof(fs->buffer))
        return FS_ERR_IO;
    int err = read_sector(fs, 0);
    if (err)
        return err;
    if (read16(fs->buffer + 0x1fe) != 0xaa55)
        return FS_ERR_FORMAT;

    if (slot > 4) return FS_ERR_ARGUMENT;
    DWORD part_lba = 0, part_sectors = 0;
    for (DWORD i = 0; i < 4; i++) {
        if (slot && slot != i+1) continue;
        PCBYTE p = fs->buffer + 0x1be + i * 16;
        if (p[4] == 0x0b || p[4] == 0x0c) {
            part_lba = read32(p + 8);
            part_sectors = read32(p + 12);
            break;
        }
    }
    return fs_mount_range(fs, device, part_lba, part_sectors);
}

int fs_mount_range(PFS_VOLUME fs, PBLKDEV device, DWORD part_lba, DWORD part_sectors) {
    if (!fs) return FS_ERR_ARGUMENT;
    memzero(fs, sizeof(*fs));
    if (!device || !device->read || device->sector_size != sizeof(fs->buffer))
        return FS_ERR_IO;
    if (!part_lba || !part_sectors || part_lba >= device->sectors ||
        part_sectors > device->sectors - part_lba ||
        (QWORD)part_lba + part_sectors > 0x100000000ull)
        return FS_ERR_FORMAT;
    fs->device = device;
    int err = read_sector(fs, part_lba);
    if (err)
        return err;
    if (read16(fs->buffer + 0x1fe) != 0xaa55 || read16(fs->buffer + 0x0b) != 512)
        return FS_ERR_FORMAT;

    BYTE spc = fs->buffer[0x0d], fats = fs->buffer[0x10];
    WORD reserved = read16(fs->buffer + 0x0e);
    DWORD fat_size = read32(fs->buffer + 0x24);
    DWORD total = read32(fs->buffer + 0x20);
    DWORD root = read32(fs->buffer + 0x2c) & 0x0fffffffu;
    WORD flags = read16(fs->buffer + 0x28);
    BYTE active_fat = (flags & 0x80) ? (flags & 0x0f) : 0;
    QWORD overhead = (QWORD)reserved + (QWORD)fats * fat_size;
    if (!spc || spc>128 || (spc & (spc-1)) || !fats || !reserved ||
        !fat_size || !total || total > part_sectors || overhead >= total ||
        active_fat >= fats || read16(fs->buffer + 0x11) || read16(fs->buffer + 0x16) ||
        read16(fs->buffer + 0x2a) || (QWORD)part_lba + total > 0x100000000ull)
        return FS_ERR_FORMAT;
    DWORD clusters = (total - (DWORD)overhead) / spc;
    if (clusters < 65525 || clusters > 0x0fffffeeu || root < 2 ||
        root - 2 >= clusters || (QWORD)fat_size * 128 < (QWORD)clusters + 2)
        return FS_ERR_FORMAT;
    fs->sectors_per_cluster = spc;
    fs->cluster_count = clusters;
    fs->root_cluster = root;
    fs->fat_lba = part_lba + reserved + active_fat * fat_size;
    fs->fat_base_lba = part_lba + reserved;
    fs->fat_sectors = fat_size;
    fs->fat_count = fats;
    fs->fat_mirrored = !(flags & 0x80);
    fs->boot_lba = part_lba;
    WORD backup = read16(fs->buffer + 0x32);
    fs->backup_lba = (backup && backup < reserved) ? part_lba + backup : 0;
    WORD info = read16(fs->buffer + 0x30);
    fs->fsinfo_lba = (info && info < reserved) ? part_lba + info : 0;
    fs->data_lba = part_lba + (DWORD)overhead;
    fs->mounted = 1;
    return 0;
}
int fs_file_seek(PFS_FILE file, long long offset, int origin) {
    int err = check_file(file);
    if (err)return err;
    long long base;
    switch (origin) {
        case FS_SEEK_SET: base = 0; break;
        case FS_SEEK_CUR: base = file->position; break;
        case FS_SEEK_END: base = file->length; break;
        default: return FS_ERR_ARGUMENT;
    }
    /* 先比较再加法，避免 LLONG_MIN/LLONG_MAX 偏移造成溢出。 */
    if (offset < -base || offset > (long long)file->length - base)
        return FS_ERR_RANGE;
    file->position = (DWORD)(base + offset);
    file->current_cluster = 0;
    file->current_cluster_index = 0;
    return 0;
}
int fs_file_tell(PFS_FILE file, PDWORD position) {
    int err = check_file(file);
    if (err)return err;
    if (!position)return FS_ERR_ARGUMENT;
    *position = file->position;
    return 0;
}
int fs_file_size(PFS_FILE file, PDWORD length) {
    int err = check_file(file);
    if (err)return err;
    if (!length)return FS_ERR_ARGUMENT;
    *length = file->length;
    return 0;
}
int fs_file_eof(PFS_FILE file) {
    int err = check_file(file);
    if (err)return err;
    return file->position == file->length;
}
int fs_file_close(PFS_FILE file) {
    if (!file)return FS_ERR_BAD_HANDLE;
    memzero(file, sizeof(*file));
    return 0;
}
int raw_read(PFS_VOLUME fs, PVOID buffer, DWORD cluster, DWORD sector_count) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!fs->sectors_per_cluster)return FS_ERR_FORMAT;
    if (sector_count && !buffer)return FS_ERR_ARGUMENT;
    PBYTE p=buffer;
    DWORD c=cluster;
    for (DWORD i=0;i<sector_count;i++) {
        if (!valid_cluster(fs,c))return FS_ERR_RANGE;
        DWORD offset=i%fs->sectors_per_cluster;
        int rc=read_sector(fs,cluster_to_lba(fs,c)+offset);
        if (rc)return rc;
        memcpy(p,fs->buffer,512);
        p+=512;
        if (i+1<sector_count && offset+1==fs->sectors_per_cluster) {
            rc=next_cluster(fs,c,&c);
            if (rc<=0)return rc ? rc : FS_ERR_FORMAT;
        }
    }
    return 0;
}
int fs_sync(PFS_VOLUME fs) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!fs->device || !fs->device->flush)return FS_ERR_IO;
    return fs->device->flush(fs->device) ? FS_ERR_IO : 0;
}

int get_fat(PFS_VOLUME fs, DWORD cluster, PDWORD value) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!fs->device || !fs->device->read)return FS_ERR_IO;
    if (!value)return FS_ERR_ARGUMENT;
    if (!valid_cluster(fs,cluster) || (cluster>>7)>=fs->fat_sectors)
        return FS_ERR_RANGE;
    QWORD lba=(QWORD)fs->fat_lba+(cluster>>7);
    DWORD offset=(cluster&0x7f)<<2;
    int err=read_sector(fs,lba);
    if (err)return err;
    *value=read32(fs->buffer+offset)&0xfffffff;
    return 0;
}
int set_fat(PFS_VOLUME fs, DWORD cluster, PCDWORD value) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!fs->device || !fs->device->write)return FS_ERR_IO;
    if (!value)return FS_ERR_ARGUMENT;
    if (!valid_cluster(fs,cluster))return FS_ERR_RANGE;
    DWORD offset=(cluster&0x7f)<<2;
    DWORD replacement = *value & 0x0fffffff;
    DWORD copies = fs->fat_mirrored ? fs->fat_count : 1;
    for (DWORD i = 0; i < copies; i++) {
        QWORD base = fs->fat_mirrored
            ? (QWORD)fs->fat_base_lba + (QWORD)i * fs->fat_sectors
            : fs->fat_lba;
        QWORD lba = base + (cluster >> 7);
        int err = read_sector(fs, lba);
        if (err)return err;
        DWORD tmp = (read32(fs->buffer + offset) & 0xf0000000) | replacement;
        write32(fs->buffer + offset, tmp);
        err = write_sector(fs, lba);
        if (err)return err;
    }
    return 0;
}
/* Scan each FAT sector once per contiguous range. A hint can be stale,
 * so always check the allocation entry and wrap once before reporting full. */
static int scan_free(PFS_VOLUME fs, DWORD start, DWORD end, PDWORD found, PDWORD total) {
    DWORD cached=0xffffffffu;
    for (DWORD c=start;c<end;c++) {
        if (c/128!=cached) {
            cached=c/128;
            int rc=read_sector(fs,(QWORD)fs->fat_lba+cached);
            if (rc)return rc;
        }
        if (read32(fs->buffer+(c%128)*4)&0x0fffffff)continue;
        if (found) {
            *found=c;
            return 0;
        }
        (*total)++;
    }
    return found ? FS_ERR_NOFREE : 0;
}

int fs_space(PFS_VOLUME fs, PDWORD free_clusters) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!free_clusters)return FS_ERR_ARGUMENT;
    DWORD count=0;
    int rc=scan_free(fs,2,fs->cluster_count+2,0,&count);
    if (!rc)*free_clusters=count;
    return rc;
}

int find_free_cluser(PFS_VOLUME fs, PDWORD cluster) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!fs->device || !fs->device->flush)return FS_ERR_IO;
    if (!cluster)return FS_ERR_ARGUMENT;
    DWORD start=valid_cluster(fs,fs->cluster_hint) ? fs->cluster_hint : 2;
    int rc=scan_free(fs,start,fs->cluster_count+2,cluster,0);
    if (rc==FS_ERR_NOFREE && start>2)rc=scan_free(fs,2,start,cluster,0);
    if (!rc)fs->cluster_hint=*cluster+1;
    return rc;
}
static int clear_cluster(PFS_VOLUME fs, DWORD cluster) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!valid_cluster(fs,cluster))return FS_ERR_RANGE;
    QWORD lba=cluster_to_lba(fs,cluster);
    memzero(fs->buffer,fs->device->sector_size);
    for (unsigned i=0;i<fs->sectors_per_cluster;i++) {
        int err=write_sector(fs,lba+i);
        if (err)return err;
    }
    return 0;
}
int free_clusters(PFS_VOLUME fs, DWORD first_cluster) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!fs->device)return FS_ERR_IO;
    DWORD c=first_cluster;
    DWORD n=0;
    const DWORD v=0; // zero
    while (1) {
        int status=next_cluster(fs,c,&n);
        if (status<0)return status;
        int err=set_fat(fs,c,&v);
        if (err)return err;
        if (status==0)return 0;
        c=n;
    }
    return 0;
}
int alloc_clusters(
    PFS_VOLUME fs,
    DWORD count,
    PDWORD first_cluster,
    PDWORD last_cluster
) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!fs->device)return FS_ERR_IO;
    if (!first_cluster || !last_cluster)return FS_ERR_ARGUMENT;
    if (first_cluster==last_cluster)return FS_ERR_ARGUMENT;
    if (count<=0)return FS_ERR_ARGUMENT;
    DWORD h=0,t=0;
    DWORD eoc=0xffffff8;
    for (DWORD i=0; i<count; i++) {
        DWORD c=0;
        int status=find_free_cluser(fs,&c);
        if (status!=0) {
            if (h) {
                int err=free_clusters(fs,h);
                if (err)return err;
            }
            return status;
        }
        int err=set_fat(fs,c,&eoc);
        if (err)return err;
        if (h==0) {
            h=c;
        } else {
            err=set_fat(fs,t,&c);
            if (err)return err;
        }
        t=c;
    }
    *first_cluster=h;
    *last_cluster=t;
    return 0;
}
int append_clusters(PFS_VOLUME fs, DWORD prev_t, DWORD next_h) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!valid_cluster(fs, prev_t) ||
        !valid_cluster(fs, next_h) ||
        prev_t == next_h)
        return FS_ERR_ARGUMENT;
    DWORD v;
    int err=get_fat(fs,prev_t,&v);
    if (err!=0)return err;
    if (v<0xffffff8)return FS_ERR_FORMAT;
    return set_fat(fs,prev_t,&next_h);
}

int dir_entry_pos(
    PFS_VOLUME fs, 
    DWORD dir_cluster,
    DWORD index, 
    PFEP_T pos
) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!pos)return FS_ERR_ARGUMENT;
    if (!valid_cluster(fs,dir_cluster))return FS_ERR_RANGE;
    DWORD sector=index/16;
    DWORD hops=sector/fs->sectors_per_cluster;
    if (hops>=fs->cluster_count)return FS_ERR_RANGE;
    DWORD c=dir_cluster;
    for (DWORD i=0; i<hops; i++) {
        int status=next_cluster(fs,c,&c);
        if (status<=0)return status;
    }
    pos->lba=cluster_to_lba(fs,c)+sector%fs->sectors_per_cluster;
    pos->pos=(index%16)*32;
    return 1;
}
int dir_find_entry(
    PFS_VOLUME fs,
    DWORD dir_cluster,
    PCSTR name83, 
    PSFT_T out,
    PFEP_T pos,
    int is_dir
) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!name83 || !out || !pos)return FS_ERR_ARGUMENT;
    if (!valid_cluster(fs,dir_cluster))return FS_ERR_FORMAT;
    if (is_dir<-1 || is_dir>1)return FS_ERR_RANGE;
    DWORD c=dir_cluster;
    for (DWORD hops = 0; hops < fs->cluster_count; hops++) {
        for (int i = 0; i < 16*fs->sectors_per_cluster; i++) {
            SFT_T entry;
            int status = fat_read_fte(fs,c,i,&entry);
            if (status<0 || status==FS_ENTRY_END)return status;
            if (status!=FS_ENTRY_VALID)continue;
            if (strncmp(entry.name,name83,11)!=0)continue;
            if (is_dir>=0 &&
                !!(entry.attr&0x10)!=is_dir)continue;
            pos->lba=cluster_to_lba(fs,c)+i/16;
            pos->pos = (WORD)(i%16 * 32);
            *out=entry;
            return FS_ENTRY_VALID;
        }
        int status=next_cluster(fs,c,&c);
        if (status<=0)return status;
    }
    return FS_ERR_FORMAT;
}
int fs_lookup_entry(
    PFS_VOLUME fs, 
    PCSTR path,
    PSFT_T entry, 
    PFEP_T pos
) {
    if (!pos)
        return FS_ERR_ARGUMENT;
    return lookup_impl(fs, path, entry, pos, FS_PATH_ERROR);
}

/* 目录修改只接受由本卷查找得到的槽位；范围检查不能证明槽位归属。 */
static int dir_write_ready(PFS_VOLUME fs) {
    if (!fs || !fs->mounted)return FS_ERR_NOT_MOUNTED;
    if (!fs->sectors_per_cluster)return FS_ERR_FORMAT;
    if (!fs->device || !fs->device->read || !fs->device->write)
        return FS_ERR_IO;
    return 0;
}

static int dir_read_slot(PFS_VOLUME fs, const FEP_T *pos) {
    int err = dir_write_ready(fs);
    if (err)return err;
    if (!pos)return FS_ERR_ARGUMENT;
    if (pos->pos > 480 || pos->pos % 32 || pos->lba < fs->data_lba ||
        pos->lba - fs->data_lba >= (QWORD)fs->cluster_count*fs->sectors_per_cluster)
        return FS_ERR_RANGE;
    return read_sector(fs, pos->lba);
}

static int dir_regular_slot(PCBYTE e) {
    if (!e[0] || e[0] == 0xe5)return FS_ERR_NOT_FOUND;
    if ((e[11] & 0x0f) == 0x0f || (e[11] & 0x08))return FS_ERR_ARGUMENT;
    if (e[11] & 0x10)return FS_ERR_IS_DIR;
    if (e[11] & 0x01)return FS_ERR_READ_ONLY;
    return 0;
}

int dir_update_entry(PFS_VOLUME fs, const FEP_T *pos,
                     DWORD first_cluster, DWORD length) {
    int err = dir_read_slot(fs, pos);
    if (err)return err;
    if ((first_cluster && !valid_cluster(fs, first_cluster)) ||
        (!first_cluster && length))return FS_ERR_ARGUMENT;
    PBYTE e = fs->buffer + pos->pos;
    err = dir_regular_slot(e);
    if (err)return err;
    write16(e + 0x14, (WORD)(first_cluster >> 16));
    write16(e + 0x1a, (WORD)first_cluster);
    write32(e + 0x1c, length);
    e[11] |= 0x20; /* ARCHIVE */
    return write_sector(fs, pos->lba);
}

int dir_delete_entry(PFS_VOLUME fs, const FEP_T *pos) {
    int err = dir_read_slot(fs, pos);
    if (err)return err;
    PBYTE e = fs->buffer + pos->pos;
    err = dir_regular_slot(e);
    if (err)return err;
    e[0] = 0xe5;
    return write_sector(fs, pos->lba);
}

/* 分配前使磁盘上的空闲计数失效，避免留下错误的已知计数。 */
static int invalidate_fsinfo(PFS_VOLUME fs) {
    int err;
    if (!fs->fsinfo_lba)return 0;
    err = read_sector(fs, fs->fsinfo_lba);
    if (err)return err;
    if (read32(fs->buffer) != 0x41615252 ||
        read32(fs->buffer + 484) != 0x61417272 ||
        read32(fs->buffer + 508) != 0xaa550000)return 0;
    if (read32(fs->buffer+488)==0xffffffffu &&
        read32(fs->buffer+492)==0xffffffffu)return 0;
    write32(fs->buffer + 488, 0xffffffffu);
    write32(fs->buffer + 492, 0xffffffffu);
    err = write_sector(fs, fs->fsinfo_lba);
    return err ? err : fs_sync(fs);
}

/* The caller owns the volume exclusively. Keep the old chain reachable until
 * the new data and FAT links have both survived a read-back. */
static int check_tail_chain(PFS_VOLUME fs, DWORD first, DWORD count, int allocated) {
    for (DWORD i = 0; i < count; i++) {
        DWORD cluster = first + i;
        DWORD copies = fs->fat_mirrored ? fs->fat_count : 1;
        for (DWORD copy = 0; copy < copies; copy++) {
            QWORD base = fs->fat_mirrored
                ? (QWORD)fs->fat_base_lba + (QWORD)copy * fs->fat_sectors
                : fs->fat_lba;
            int rc = read_sector(fs, base + cluster / 128);
            if (rc) return rc;
            DWORD value = read32(fs->buffer + (cluster % 128)*4) & 0x0fffffffu;
            if (!allocated) {
                if (value) return FS_ERR_NOFREE;
            } else if (i + 1 == count ? value < 0x0ffffff8u : value != cluster + 1) {
                return FS_ERR_FORMAT;
            }
        }
    }
    return 0;
}

static int copy_to_tail(PFS_VOLUME fs, DWORD source, DWORD first, DWORD count) {
    BYTE data[512];
    for (DWORD i = 0; i < count; i++) {
        QWORD dest = cluster_to_lba(fs, first + i);
        int rc = read_sector(fs, cluster_to_lba(fs, source));
        if (rc) return rc;
        memcpy(data, fs->buffer, sizeof(data));
        rc = write_sector(fs, dest);
        if (rc) return rc;
        rc = read_sector(fs, dest);
        if (rc) return rc;
        for (unsigned j = 0; j < sizeof(data); j++)
            if (data[j] != fs->buffer[j]) return FS_ERR_IO;
        DWORD next = 0;
        rc = next_cluster(fs, source, &next);
        if (rc < 0) return rc;
        if (rc != (i + 1 < count)) return FS_ERR_FORMAT;
        source = next;
    }
    return fs_sync(fs);
}

int fs_stage_tail(PFS_VOLUME fs, PCSTR path, int move, PDWORD start_lba, PDWORD bytes) {
    if (!fs || !fs->mounted || !fs->device) return FS_ERR_NOT_MOUNTED;
    if (!start_lba || !bytes || !path) return FS_ERR_ARGUMENT;
    if (fs->sectors_per_cluster != 1 || fs->device->sector_size != 512 ||
        (QWORD)fs->data_lba + fs->cluster_count > fs->device->sectors)
        return FS_ERR_RANGE;

    FS_FILE file = {0};
    int rc = fs_file_open(fs, path, &file);
    if (rc) return rc;
    DWORD source = file.first_cluster;
    DWORD length = file.length;
    FEP_T pos = file.entry_pos;
    BYTE attr = file.attr;
    fs_file_close(&file);
    if (attr & 1) return FS_ERR_READ_ONLY;
    if (!length) return FS_ERR_ARGUMENT;
    DWORD count = 1 + (length - 1) / 512;
    if (count > fs->cluster_count) return FS_ERR_FORMAT;
    DWORD first = 2 + fs->cluster_count - count;
    *start_lba = (DWORD)cluster_to_lba(fs, first);
    *bytes = length;
    if (source == first) return check_tail_chain(fs, first, count, 1);

    /* Bound traversal by the exact file size, rejecting cycles and partial overlap. */
    DWORD current = source;
    for (DWORD i = 0; i < count; i++) {
        if (current >= first) return FS_ERR_NOFREE;
        DWORD next = 0;
        rc = next_cluster(fs, current, &next);
        if (rc < 0) return rc;
        if (rc != (i + 1 < count)) return FS_ERR_FORMAT;
        current = next;
    }
    rc = check_tail_chain(fs, first, count, 0);
    if (rc || !move) return rc;
    if (!fs->device->write || !fs->device->flush) return FS_ERR_IO;
    rc = invalidate_fsinfo(fs);
    if (rc) return rc;

    DWORD reserved = 0;
    for (; reserved < count; reserved++) {
        DWORD value = reserved + 1 == count ? 0x0fffffffu : first + reserved + 1;
        rc = set_fat(fs, first + reserved, &value);
        if (rc) {
            reserved++; /* A mirrored FAT write may have partially succeeded. */
            goto rollback;
        }
    }
    rc = copy_to_tail(fs, source, first, count);
    if (rc) goto rollback;
    rc = check_tail_chain(fs, first, count, 1);
    if (rc) goto rollback;

    /* From here a failed directory write may already be visible on disk.
     * Retain both chains on uncertain commit rather than freeing live data. */
    SFT_T entry;
    FEP_T actual;
    rc = fs_lookup_entry(fs, path, &entry, &actual);
    if (rc) goto rollback;
    if (entry.cluster != source || entry.length != length ||
        actual.lba != pos.lba || actual.pos != pos.pos) {
        rc = FS_ERR_BAD_HANDLE;
        goto rollback;
    }
    rc = dir_update_entry(fs, &pos, first, length);
    if (rc) return rc;
    rc = fs_sync(fs);
    if (rc) return rc;
    rc = fs_lookup(fs, path, &entry);
    if (rc) return rc;
    if (entry.cluster != first || entry.length != length) return FS_ERR_IO;
    rc = free_clusters(fs, source);
    if (rc) return rc;
    return fs_sync(fs);

rollback:
    while (reserved) {
        DWORD zero = 0;
        if (set_fat(fs, first + --reserved, &zero)) rc = FS_ERR_IO;
    }
    return fs_sync(fs) ? FS_ERR_IO : rc;
}

static int extend_directory(PFS_VOLUME fs,DWORD c,PDWORD result) {
    int err;
    /* 先初始化新簇并同步，再让旧目录链引用它。 */
    err = invalidate_fsinfo(fs);
    if (err)return err;
    DWORD first, last;
    err = alloc_clusters(fs, 1, &first, &last);
    if (err)return err;
    err = clear_cluster(fs, first);
    if (!err)err = fs_sync(fs);
    if (err) {
        int cleanup = free_clusters(fs, first);
        return cleanup ? cleanup : err;
    }
    err = append_clusters(fs, c, first);
    if (err)return err; /* 连接可能部分成功，不能盲目释放。 */
    *result=first;
    return fs_sync(fs);
}

int dir_find_free(PFS_VOLUME fs, DWORD dir_cluster, PFEP_T pos) {
    int err = dir_write_ready(fs);
    if (err)return err;
    if (!pos)return FS_ERR_ARGUMENT;
    if (!valid_cluster(fs, dir_cluster))return FS_ERR_RANGE;
    DWORD c = dir_cluster;
    for (DWORD hops = 0; hops < fs->cluster_count; hops++) {
        for (unsigned sector=0;sector<fs->sectors_per_cluster;sector++) {
            QWORD lba=cluster_to_lba(fs,c)+sector;
            err=read_sector(fs,lba);
            if (err)return err;
            for (WORD offset=0;offset<512;offset+=32) {
                if (!fs->buffer[offset] || fs->buffer[offset]==0xe5) {
                    pos->lba=lba;
                    pos->pos=offset;
                    return 0;
                }
            }
        }
        DWORD next;
        int status = next_cluster(fs, c, &next);
        if (status < 0)return status;
        if (status == 1) {
            c = next;
            continue;
        }
        DWORD first;
        err=extend_directory(fs,c,&first);
        if (err)return err;
        pos->lba = cluster_to_lba(fs, first);
        pos->pos = 0;
        return 0;
    }
    return FS_ERR_FORMAT;
}

/* 将严格的磁盘短名还原再编码，用既有规则校验，拒绝小写、点号和填充错误。 */
static int valid_name83(PCSTR name) {
    CHAR text[13], normalized[12];
    int base = 8, ext = 3, n = 0;
    while (base && name[base - 1] == ' ')base--;
    while (ext && name[8 + ext - 1] == ' ')ext--;
    if (!base)return 0;
    for (int i = 0; i < base; i++)text[n++] = name[i];
    if (ext) {
        text[n++] = '.';
        for (int i = 0; i < ext; i++)text[n++] = name[8 + i];
    }
    if (!make_name83(text, n, normalized))return 0;
    for (int i = 0; i < 11; i++)
        if (name[i] != normalized[i])return 0;
    return 1;
}

static int publish_entry(PFS_VOLUME fs,FEP_T slot,PCSTR name83,BYTE attr,
                         DWORD first,DWORD length,PSFT_T entry,PFEP_T pos) {
    SFT_T created={.attr=attr,.cluster=first,.length=length};
    memcpy(created.name,name83,11);
    int err = dir_read_slot(fs, &slot);
    if (err)return err;
    if (!fs->buffer[slot.pos]) {
        if (slot.pos < 480) {
            fs->buffer[slot.pos + 32] = 0;
        } else {
            /* Preserve the end marker across sector or cluster boundaries. */
            DWORD sector=(DWORD)(slot.lba-fs->data_lba);
            QWORD lba=slot.lba+1;
            int status=1;
            if ((sector+1)%fs->sectors_per_cluster==0) {
                DWORD c=sector/fs->sectors_per_cluster+2, next;
                status=next_cluster(fs,c,&next);
                if (status<0)return status;
                if (status==1)lba=cluster_to_lba(fs,next);
            }
            if (status==1) {
                err = read_sector(fs, lba);
                if (err)return err;
                fs->buffer[0] = 0;
                err = write_sector(fs, lba);
                if (!err)err = fs_sync(fs);
                if (err)return err;
            }
            err = dir_read_slot(fs, &slot);
            if (err)return err;
        }
    }
    PBYTE e = fs->buffer + slot.pos;
    memzero(e, 32);
    memcpy(e, created.name, 11);
    e[11] = created.attr;
    write16(e + 20, (WORD)(first >> 16));
    write16(e + 26, (WORD)first);
    /* 无 RTC 时使用 FAT 日期起点 1980-01-01。 */
    write16(e + 16, 0x21);
    write16(e + 18, 0x21);
    write16(e + 24, 0x21);
    write32(e+28,length);
    err = write_sector(fs, slot.lba);
    if (err)return err;
    *entry = created;
    *pos = slot;
    return 0;
}

static int create_entry(PFS_VOLUME fs, DWORD parent_cluster, PCSTR name83,
                        BYTE attr, DWORD first, PSFT_T entry, PFEP_T pos) {
    int err = dir_write_ready(fs);
    if (err)return err;
    if (!name83 || !entry || !pos || !valid_name83(name83))
        return FS_ERR_ARGUMENT;
    /* 复制输入，避免后续读取覆盖调用方传入的卷缓冲区内容。 */
    SFT_T created;
    memzero(&created, sizeof(created));
    memcpy(created.name, name83, 11);
    created.attr = attr;
    created.cluster = first;
    SFT_T existing;
    FEP_T slot;
    int status = dir_find_entry(fs, parent_cluster, created.name,
                                &existing, &slot, -1);
    if (status < 0)return status;
    if (status == FS_ENTRY_VALID)return FS_ERR_EXISTS;
    err = dir_find_free(fs, parent_cluster, &slot);
    if (err)return err;
    return publish_entry(fs,slot,name83,attr,first,0,entry,pos);
}

/* Reserve contiguous directory slots, including across cluster boundaries. */
static int name_slots(PFS_VOLUME fs,DWORD dir,unsigned count,FEP_T *slots) {
    DWORD c=dir;
    unsigned run=0;
    int ended=0;
    for (DWORD hops=0;hops<fs->cluster_count;hops++) {
        for (unsigned s=0;s<fs->sectors_per_cluster;s++) {
            QWORD lba=cluster_to_lba(fs,c)+s;
            int rc=read_sector(fs,lba);
            if (rc)return rc;
            for (unsigned off=0;off<512;off+=32) {
                if (!fs->buffer[off])ended=1;
                if (!ended && fs->buffer[off]!=0xe5) {run=0;continue;}
                slots[run++]=(FEP_T){lba,off};
                if (run==count)return 0;
            }
        }
        DWORD next;
        int rc=next_cluster(fs,c,&next);
        if (rc<0)return rc;
        if (!rc) {
            rc=extend_directory(fs,c,&next);
            if (rc)return rc;
        }
        c=next;
    }
    return FS_ERR_FORMAT;
}

static int create_named(PFS_VOLUME fs,DWORD parent,PCSTR text,BYTE attr,
                        DWORD first,DWORD length,PSFT_T entry,PFEP_T pos) {
    CHAR alias[12];
    if (make_name83(text,strlen(text),alias)) {
        int rc=create_entry(fs,parent,alias,attr,first,entry,pos);
        if (!rc && length)rc=dir_update_entry(fs,pos,first,length);
        return rc;
    }
    WORD units[NAME_BYTES];
    int n=encode_name(text,strlen(text),units);
    if (n<0)return n;
    SFT_T existing;
    int rc=find_component(fs,parent,text,strlen(text),&existing,pos,-1);
    if (rc<0)return rc;
    if (rc==FS_ENTRY_VALID)return FS_ERR_EXISTS;
    memcpy(alias,"LW000000   ",12);
    for (unsigned serial=1;;serial++) {
        if (serial>0xffffff)return FS_ERR_NOFREE;
        for (unsigned i=0;i<6;i++)alias[7-i]="0123456789ABCDEF"[(serial>>(4*i))&15];
        rc=dir_find_entry(fs,parent,alias,&existing,pos,-1);
        if (rc<0)return rc;
        if (rc==FS_ENTRY_END)break;
    }
    unsigned count=(n+12)/13;
    FEP_T slots[LFN_SLOTS+1];
    rc=name_slots(fs,parent,count+1,slots);
    if (rc)return rc;
    BYTE checksum=name_checksum(alias);
    for (unsigned i=0;i<count;i++) {
        unsigned part=count-i;
        rc=dir_read_slot(fs,&slots[i]);
        if (rc)return rc;
        PBYTE raw=fs->buffer+slots[i].pos;
        /* If a slot is the old end marker, expose only the next empty slot. */
        if (!raw[0] && slots[i].lba==slots[i+1].lba)raw[32]=0;
        else if (!raw[0]) {
            rc=dir_read_slot(fs,&slots[i+1]);
            if (rc)return rc;
            fs->buffer[slots[i+1].pos]=0;
            rc=write_sector(fs,slots[i+1].lba);
            if (rc)return rc;
            rc=dir_read_slot(fs,&slots[i]);
            if (rc)return rc;
        }
        memzero(raw,32);
        raw[0]=part | (i ? 0 : 0x40);
        raw[11]=0x0f;
        raw[13]=checksum;
        for (unsigned k=0;k<13;k++) {
            unsigned at=(part-1)*13+k;
            WORD value=at<(unsigned)n ? units[at] : at==(unsigned)n ? 0 : 0xffff;
            write16(raw+lfn_offset[k],value);
        }
        rc=write_sector(fs,slots[i].lba);
        if (rc)return rc;
    }
    rc=fs_sync(fs);
    if (rc)return rc;
    return publish_entry(fs,slots[count],alias,attr,first,length,entry,pos);
}

int dir_create_entry(PFS_VOLUME fs, DWORD parent_cluster, PCSTR name83,
                     PSFT_T entry, PFEP_T pos) {
    return create_entry(fs, parent_cluster, name83, 0x20, 0, entry, pos);
}

/* 调用者已检查重名；目录内容初始化落盘后才发布父目录项。 */
static int create_directory(PFS_VOLUME fs, DWORD parent, PCSTR name,
                            PSFT_T out) {
    int err = invalidate_fsinfo(fs);
    if (err)return err;
    DWORD first, last;
    err = alloc_clusters(fs, 1, &first, &last);
    if (err)return err;
    err=clear_cluster(fs,first);
    if (err) {
        int cleanup=free_clusters(fs,first);
        return cleanup ? cleanup : err;
    }
    for (int i = 0; i < 2; i++) {
        PBYTE e = fs->buffer + i * 32;
        memcpy(e, i ? "..         " : ".          ", 11);
        e[11] = 0x10;
        DWORD c = i ? (parent == fs->root_cluster ? 0 : parent) : first;
        write16(e + 20, (WORD)(c >> 16));
        write16(e + 26, (WORD)c);
        write16(e + 16, 0x21);
        write16(e + 18, 0x21);
        write16(e + 24, 0x21);
    }
    err = write_sector(fs, cluster_to_lba(fs, first));
    if (!err)err = fs_sync(fs);
    if (err) {
        int cleanup = free_clusters(fs, first);
        return cleanup ? cleanup : err;
    }
    FEP_T pos;
    err = create_named(fs,parent,name,0x10,first,0,out,&pos);
    if (err) {
        /* I/O 错误可能已发布目录项；此时不能释放其簇。 */
        if (err != FS_ERR_IO) {
            int cleanup = free_clusters(fs, first);
            if (cleanup)return cleanup;
        }
        return err;
    }
    return fs_sync(fs);
}

static int ensure_path(PFS_VOLUME fs, PCSTR path, int parents_only) {
    int err = dir_write_ready(fs);
    if (err)return err;
    if (!path)return FS_ERR_ARGUMENT;
    PCSTR start = path;
    skip_ws(&start);
    while (*start == '/')start++;
    if (!*start)return FS_PATH_ERROR;

    /* 先校验整条路径，避免因后面的非法名字创建半截目录。 */
    PCSTR p = start;
    CHAR name83[256];
    for (;;) {
        int length = 0;
        while (p[length] && p[length] != '/') {
            if (++length > NAME_BYTES)return FS_PATH_ERROR;
        }
        WORD units[NAME_BYTES];
        if (encode_name(p,length,units)<0)return FS_PATH_ERROR;
        p += length;
        if (!*p)break;
        while (*p == '/')p++;
        if (!*p)return FS_PATH_ERROR; /* 必须以文件名结束。 */
    }

    DWORD parent = fs->root_cluster;
    p = start;
    for (;;) {
        int length = 0;
        while (p[length] && p[length] != '/')length++;
        memcpy(name83,p,length);name83[length]=0;
        p += length;
        while (*p == '/')p++;
        if (!*p && parents_only)return 0;
        SFT_T entry;
        FEP_T pos;
        int status=find_component(fs,parent,name83,length,&entry,&pos,-1);
        if (status < 0)return status;
        if (!*p) {
            if (status == FS_ENTRY_VALID)
                return (entry.attr & 0x10) ? FS_ERR_IS_DIR : 0;
            err=create_named(fs,parent,name83,0x20,0,0,&entry,&pos);
            return err ? err : fs_sync(fs);
        }
        if (status == FS_ENTRY_VALID) {
            if (!(entry.attr & 0x10))return FS_PATH_ERROR;
            if (!valid_cluster(fs, entry.cluster))return FS_ERR_FORMAT;
        } else {
            err = create_directory(fs, parent, name83, &entry);
            if (err)return err;
        }
        parent = entry.cluster;
    }
}

int fs_touch(PFS_VOLUME fs, PCSTR path) {
    return ensure_path(fs,path,0);
}

int fs_replace_begin_parents(PFS_VOLUME fs, PCSTR path, FS_REPLACE *tx) {
    if (!tx || tx->file.opened)return FS_ERR_ARGUMENT;
    int rc=ensure_path(fs,path,1);
    return rc ? rc : fs_replace_begin(fs,path,tx);
}

/* Validate the slots immediately preceding a short alias before unlinking it.
 * The short slot is removed first so a partial deletion never exposes the
 * chain as a second live file. */
static int unlink_name(PFS_VOLUME fs,DWORD parent,const FEP_T *pos,PCSTR alias,int apply) {
    DWORD current=parent,index=0;
    for (DWORD hops=0;hops<fs->cluster_count;hops++) {
        QWORD first=cluster_to_lba(fs,current);
        if (pos->lba>=first && pos->lba<first+fs->sectors_per_cluster) {
            index+=(DWORD)(pos->lba-first)*16+pos->pos/32;
            char name[256];
            int parts=long_name(fs,parent,index,alias,name);
            if (parts<0)return parts;
            if (!apply)return parts;
            int rc=dir_read_slot(fs,pos);
            if (rc)return rc;
            if (strncmp((PCSTR)fs->buffer+pos->pos,alias,11))return FS_ERR_BAD_HANDLE;
            fs->buffer[pos->pos]=0xe5;
            rc=write_sector(fs,pos->lba);
            if (rc)return rc;
            for (int i=1;i<=parts;i++) {
                FEP_T part;
                rc=dir_entry_pos(fs,parent,index-i,&part);
                if (rc<=0)return rc ? rc : FS_ERR_FORMAT;
                rc=dir_read_slot(fs,&part);
                if (rc)return rc;
                fs->buffer[part.pos]=0xe5;
                rc=write_sector(fs,part.lba);
                if (rc)return rc;
            }
            return fs_sync(fs);
        }
        index+=16*fs->sectors_per_cluster;
        int rc=next_cluster(fs,current,&current);
        if (rc<=0)return rc ? rc : FS_ERR_FORMAT;
    }
    return FS_ERR_FORMAT;
}

static int validate_names(PFS_VOLUME fs,DWORD parent) {
    DWORD current=parent,index=0;
    int pending=0;
    for (DWORD hops=0;hops<fs->cluster_count;hops++) {
        for (int i=0;i<16*fs->sectors_per_cluster;i++,index++) {
            SFT_T entry;
            int rc=fat_read_fte(fs,current,i,&entry);
            if (rc<0)return rc;
            if (rc==FS_ENTRY_END)return pending ? FS_ERR_ARGUMENT : 0;
            PCBYTE raw=fs->buffer+i%16*32;
            if (raw[0]!=0xe5 && raw[11]==0x0f) {pending++;continue;}
            if (pending) {
                if (rc!=FS_ENTRY_VALID)return FS_ERR_ARGUMENT;
                CHAR name[256];
                rc=long_name(fs,parent,index,entry.name,name);
                if (rc!=pending)return rc==FS_ERR_IO ? rc : FS_ERR_ARGUMENT;
                pending=0;
            }
        }
        int rc=next_cluster(fs,current,&current);
        if (rc<0)return rc;
        if (!rc)return pending ? FS_ERR_ARGUMENT : 0;
    }
    return FS_ERR_FORMAT;
}

/* 先检查完整簇链，避免损坏/循环的链导致释放过程无限运行。 */
static int remove_entry(PFS_VOLUME fs, const SFT_T *entry,
                        const FEP_T *pos, DWORD parent, DWORD *ancestors, unsigned depth) {
    if (entry->attr & 1)return FS_ERR_READ_ONLY;
    if (entry->cluster == fs->root_cluster)return FS_ERR_ARGUMENT;
    if (!entry->cluster && (entry->length || (entry->attr & 0x10)))
        return FS_ERR_FORMAT;
    DWORD c=entry->cluster;
    for (DWORD hops=0;c;hops++) {
        if (hops>=fs->cluster_count)return FS_ERR_FORMAT;
        if (c==fs->root_cluster)return FS_ERR_FORMAT;
        for (unsigned i=0;i<depth;i++)
            if (c==ancestors[i])return FS_ERR_FORMAT;
        DWORD next;
        int status=next_cluster(fs,c,&next);
        if (status<0)return status;
        c=status ? next : 0;
    }
    if (entry->attr & 0x10) {
        if (depth>=64)return FS_ERR_RANGE;
        int names=validate_names(fs,entry->cluster);
        if (names)return names;
        ancestors[depth]=entry->cluster;
        c=entry->cluster;
        int ended=0;
        for (DWORD hops=0;!ended && hops<fs->cluster_count;hops++) {
            for (int i=0;i<16*fs->sectors_per_cluster;i++) {
                SFT_T child;
                int status=fat_read_fte(fs,c,i,&child);
                if (status<0)return status;
                if (status==FS_ENTRY_END) {ended=1;break;}
                if (status!=FS_ENTRY_VALID)continue;
                if (!strncmp(child.name,".          ",11) ||
                    !strncmp(child.name,"..         ",11))continue;
                FEP_T child_pos={.lba=cluster_to_lba(fs,c)+i/16,.pos=(WORD)(i%16*32)};
                int err=remove_entry(fs,&child,&child_pos,entry->cluster,ancestors,depth+1);
                if (err)return err;
            }
            if (!ended) {
                int status=next_cluster(fs,c,&c);
                if (status<0)return status;
                if (!status)ended=1;
            }
        }
        if (!ended)return FS_ERR_FORMAT;
    }
    int err=unlink_name(fs,parent,pos,entry->name,1);
    if (!err && entry->cluster)err=invalidate_fsinfo(fs);
    if (!err && entry->cluster)err=free_clusters(fs,entry->cluster);
    if (!err)err=fs_sync(fs);
    return err;
}

/* Resolve the parent without creating missing directories. */
static int parent_name(PFS_VOLUME fs, PCSTR path, PDWORD parent, PSTR name) {
    if (!path)return FS_ERR_ARGUMENT;
    skip_ws(&path);
    const char *end=path+strlen(path);
    while (end>path && end[-1]=='/')end--;
    const char *leaf=end;
    while (leaf>path && leaf[-1]!='/')leaf--;
    WORD units[NAME_BYTES];
    if (encode_name(leaf,end-leaf,units)<0)return FS_PATH_ERROR;
    memcpy(name,leaf,end-leaf);
    name[end-leaf]=0;
    char prefix[256];
    unsigned length=leaf-path;
    if (length>=sizeof(prefix))return FS_ERR_RANGE;
    memcpy(prefix,path,length);
    prefix[length]=0;
    SFT_T dir;
    int rc=fs_lookup(fs,prefix,&dir);
    if (rc)return rc;
    if (!(dir.attr&0x10))return FS_PATH_ERROR;
    *parent=dir.cluster;
    return 0;
}

int fs_mkdir(PFS_VOLUME fs, PCSTR path) {
    int rc=dir_write_ready(fs);
    if (rc)return rc;
    DWORD parent;
    CHAR name[256];
    rc=parent_name(fs,path,&parent,name);
    if (rc)return rc;
    SFT_T entry;
    FEP_T slot;
    rc=find_component(fs,parent,name,strlen(name),&entry,&slot,-1);
    if (rc<0)return rc;
    if (rc==FS_ENTRY_VALID)return FS_ERR_EXISTS;
    return create_directory(fs,parent,name,&entry);
}

int fs_rmdir(PFS_VOLUME fs, PCSTR path) {
    SFT_T entry;
    FEP_T slot;
    int rc=lookup_impl(fs,path,&entry,&slot,FS_ERR_NOT_FOUND);
    if (rc)return rc;
    if (!(entry.attr&0x10) || entry.cluster==fs->root_cluster)return FS_ERR_ARGUMENT;
    DWORD cluster=entry.cluster;
    for (DWORD hops=0;hops<fs->cluster_count;hops++) {
        for (int i=0;i<16*fs->sectors_per_cluster;i++) {
            SFT_T child;
            rc=fat_read_fte(fs,cluster,i,&child);
            if (rc<0)return rc;
            if (rc==FS_ENTRY_END)return fs_remove(fs,path);
            if (rc==FS_ENTRY_VALID && strncmp(child.name,".          ",11) &&
                strncmp(child.name,"..         ",11))return FS_ERR_EXISTS;
        }
        rc=next_cluster(fs,cluster,&cluster);
        if (rc<0)return rc;
        if (!rc)return fs_remove(fs,path);
    }
    return FS_ERR_FORMAT;
}

int fs_set_timestamp(PFS_VOLUME fs, PCSTR path, WORD date, WORD time) {
    unsigned month=(date>>5)&15, day=date&31, year=1980+(date>>9);
    static const BYTE days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if (!month || month>12 || !day || time>>11>23 || ((time>>5)&63)>59 ||
        (time&31)>29)return FS_ERR_ARGUMENT;
    unsigned limit=days[month-1];
    if (month==2 && !(year%4) && (year%100 || !(year%400)))limit++;
    if (day>limit)return FS_ERR_ARGUMENT;
    SFT_T entry;
    FEP_T slot;
    int rc=lookup_impl(fs,path,&entry,&slot,FS_ERR_NOT_FOUND);
    if (rc)return rc;
    if (entry.attr&1)return FS_ERR_READ_ONLY;
    rc=dir_read_slot(fs,&slot);
    if (rc)return rc;
    write16(fs->buffer+slot.pos+22,time);
    write16(fs->buffer+slot.pos+24,date);
    rc=write_sector(fs,slot.lba);
    return rc ? rc : fs_sync(fs);
}

int fs_rename(PFS_VOLUME fs, PCSTR source, PCSTR target) {
    int rc=dir_write_ready(fs);
    if (rc)return rc;
    SFT_T entry, other;
    FEP_T from, to;
    rc=lookup_impl(fs,source,&entry,&from,FS_ERR_NOT_FOUND);
    if (rc)return rc;
    if (entry.attr&1)return FS_ERR_READ_ONLY;
    DWORD parent, dest;
    CHAR name[256], old[256];
    rc=parent_name(fs,source,&parent,old);
    if (!rc)rc=parent_name(fs,target,&dest,name);
    if (rc)return rc;
    if (parent==dest && name_equal(old,name,strlen(name)))return 0;
    rc=find_component(fs,dest,name,strlen(name),&other,&to,-1);
    if (rc<0)return rc;
    if (rc==FS_ENTRY_VALID)return FS_ERR_EXISTS;
    if (parent!=dest && (entry.attr&0x10))return FS_ERR_IS_DIR;
    int parts=unlink_name(fs,parent,&from,entry.name,0);
    if (parts<0)return parts;
    rc=dir_read_slot(fs,&from);
    if (rc)return rc;
    CHAR alias[12];
    if (parent==dest && !parts && make_name83(name,strlen(name),alias)) {
        memcpy(fs->buffer+from.pos,alias,11);
        rc=write_sector(fs,from.lba);
        return rc ? rc : fs_sync(fs);
    }
    /* Publish the new link first, preserving all FAT timestamps and attributes.
     * An interrupted cross-directory move can leave two links for fsck to flag. */
    BYTE raw[32];
    memcpy(raw,fs->buffer+from.pos,32);
    rc=create_named(fs,dest,name,entry.attr,entry.cluster,entry.length,&other,&to);
    if (!rc)rc=dir_read_slot(fs,&to);
    if (rc)return rc;
    memcpy(fs->buffer+to.pos+11,raw+11,21);
    rc=write_sector(fs,to.lba);
    if (!rc)rc=fs_sync(fs);
    if (!rc)rc=unlink_name(fs,parent,&from,entry.name,1);
    return rc ? rc : fs_sync(fs);
}

int fs_replace_begin(PFS_VOLUME fs, PCSTR path, FS_REPLACE *tx) {
    if (!tx || tx->file.opened || !path || !*path || path[strlen(path)-1]=='/')
        return FS_ERR_ARGUMENT;
    int rc=dir_write_ready(fs);
    if (rc)return rc;
    memzero(tx,sizeof(*tx));
    DWORD parent;
    rc=parent_name(fs,path,&parent,tx->name);
    if (rc)return rc;
    tx->parent=parent;
    rc=find_component(fs,parent,tx->name,strlen(tx->name),&tx->original,&tx->target,-1);
    if (rc<0)return rc;
    if (rc==FS_ENTRY_VALID) {
        if (tx->original.attr&0x10)return FS_ERR_IS_DIR;
        if (tx->original.attr&1)return FS_ERR_READ_ONLY;
        if (tx->original.cluster==fs->root_cluster ||
            (tx->original.cluster && !valid_cluster(fs,tx->original.cluster)) ||
            (!tx->original.cluster && tx->original.length))return FS_ERR_FORMAT;
        DWORD cluster=tx->original.cluster;
        for (DWORD hops=0;cluster;hops++) {
            if (hops>=fs->cluster_count || cluster==fs->root_cluster)return FS_ERR_FORMAT;
            int next=next_cluster(fs,cluster,&cluster);
            if (next<0)return next;
            if (!next)break;
        }
    }
    SFT_T temp;
    memcpy(tx->temporary,"LW000000TMP",11);
    for (DWORD n=0;n<65536;n++) {
        for (unsigned i=0;i<4;i++)
            tx->temporary[7-i]="0123456789ABCDEF"[(n>>(4*i))&15];
        CHAR alias[12];
        if (make_name83(tx->name,strlen(tx->name),alias) && !strncmp(tx->temporary,alias,11))continue;
        rc=dir_create_entry(fs,parent,tx->temporary,&temp,&tx->file.entry_pos);
        if (rc==FS_ERR_EXISTS)continue;
        if (rc)return rc;
        tx->file.volume=fs;
        tx->file.opened=1;
        tx->file.attr=temp.attr;
        return 0;
    }
    return FS_ERR_NOFREE;
}

int fs_replace_finish(FS_REPLACE *tx, int result) {
    if (!tx || !tx->file.opened)return FS_ERR_BAD_HANDLE;
    PFS_VOLUME fs=tx->file.volume;
    FEP_T slot=tx->file.entry_pos;
    DWORD first=tx->file.first_cluster, length=tx->file.length;
    if (!result && tx->file.write_failed)result=FS_ERR_IO;
    fs_file_close(&tx->file);
    int rc=dir_read_slot(fs,&slot);
    if (rc)return rc;
    PBYTE entry=fs->buffer+slot.pos;
    if (strncmp((PCSTR)entry,tx->temporary,11))return FS_ERR_BAD_HANDLE;
    CHAR alias[12];
    if (!result && !tx->target.lba) {
        SFT_T existing;
        FEP_T pos;
        rc=find_component(fs,tx->parent,tx->name,strlen(tx->name),&existing,&pos,-1);
        if (rc<0)result=rc;
        if (rc==FS_ENTRY_VALID)result=FS_ERR_EXISTS;
        rc=dir_read_slot(fs,&slot);
        if (rc)return rc;
        if (strncmp((PCSTR)entry,tx->temporary,11))return FS_ERR_BAD_HANDLE;
    }
    if (!result && !tx->target.lba && make_name83(tx->name,strlen(tx->name),alias)) {
        /* New file: publish its name in the same sector as the staged data. */
        memcpy(entry,alias,11);
        rc=write_sector(fs,slot.lba);
        return rc ? rc : fs_sync(fs);
    }
    /* Remove the staging reference before publishing it elsewhere. On an
     * uncertain write never free a chain that may still be referenced. */
    entry[0]=0xe5;
    rc=write_sector(fs,slot.lba);
    if (!rc)rc=fs_sync(fs);
    if (rc)return rc;
    if (result) {
        if (first)rc=free_clusters(fs,first);
        if (!rc)rc=fs_sync(fs);
        return rc ? rc : result;
    }
    if (!tx->target.lba) {
        SFT_T created;
        FEP_T pos;
        rc=create_named(fs,tx->parent,tx->name,0x20,first,length,&created,&pos);
        return rc ? rc : fs_sync(fs);
    }
    rc=dir_read_slot(fs,&tx->target);
    if (rc)return rc;
    entry=fs->buffer+tx->target.pos;
    DWORD old=((DWORD)read16(entry+20)<<16)|read16(entry+26);
    if (strncmp((PCSTR)entry,tx->original.name,11) ||
        (old&0x0fffffff)!=tx->original.cluster ||
        read32(entry+28)!=tx->original.length)return FS_ERR_BAD_HANDLE;
    rc=dir_update_entry(fs,&tx->target,first,length);
    if (!rc)rc=fs_sync(fs);
    if (!rc && tx->original.cluster)rc=invalidate_fsinfo(fs);
    if (!rc && tx->original.cluster)rc=free_clusters(fs,tx->original.cluster);
    return rc ? rc : fs_sync(fs);
}

int fs_remove(PFS_VOLUME fs, PCSTR path) {
    int err=dir_write_ready(fs);
    if (err)return err;
    if (!path || !*path)return FS_ERR_ARGUMENT;
    if (!fs->device->flush)return FS_ERR_IO;
    SFT_T entry;
    FEP_T pos;
    err=lookup_impl(fs,path,&entry,&pos,FS_ERR_NOT_FOUND);
    if (err)return err;
    DWORD parent;
    CHAR leaf[256];
    err=parent_name(fs,path,&parent,leaf);
    if (err)return err;
    err=validate_names(fs,parent);
    if (err)return err;
    DWORD ancestors[64];
    return remove_entry(fs,&entry,&pos,parent,ancestors,0);
}

/* I/O 失败后禁止继续使用旧缓存；关闭、检查卷并重新打开。 */
static int file_write_error(PFS_FILE file, int err) {
    if (err == FS_ERR_IO)file->write_failed = 1;
    return err;
}

int fs_file_truncate(PFS_FILE file) {
    int err=check_file(file);
    if (err)return err;
    PFS_VOLUME fs=file->volume;
    if (file->attr&1)return FS_ERR_READ_ONLY;
    if (!fs->device->write || !fs->device->flush)return FS_ERR_IO;
    /* Validate/bound the chain before touching metadata or freeing clusters. */
    DWORD old=file->first_cluster,current=old;
    for (DWORD hops=0;current;hops++) {
        if (hops>=fs->cluster_count)return FS_ERR_FORMAT;
        DWORD next;
        int status=next_cluster(fs,current,&next);
        if (status<0)return status;
        current=status ? next : 0;
    }
    err=dir_update_entry(fs,&file->entry_pos,0,0);
    if (!err)err=fs_sync(fs);
    if (err)return file_write_error(file,err);
    file->first_cluster=file->length=file->position=0;
    file->current_cluster=file->current_cluster_index=0;
    file->attr|=0x20;
    if (old) {
        err=invalidate_fsinfo(fs);
        if (!err)err=free_clusters(fs,old);
    }
    if (!err)err=fs_sync(fs);
    return file_write_error(file,err);
}

int fs_file_write(PFS_FILE file, PCVOID buffer, DWORD count,
                  PDWORD written_count) {
    if (written_count)*written_count = 0;
    int err = check_file(file);
    if (err)return err;
    if (!written_count || (count && !buffer))return FS_ERR_ARGUMENT;
    PFS_VOLUME fs = file->volume;
    if (file->attr & 1)return FS_ERR_READ_ONLY;
    if (!fs->device->write || !fs->device->flush)return FS_ERR_IO;
    if (count > 0xffffffffu - file->position)return FS_ERR_RANGE;
    if (!count)return 0;

    /* 不允许通过过时的句柄覆盖已被另一个操作更改的长度/首簇。 */
    err = dir_read_slot(fs, &file->entry_pos);
    if (err)return file_write_error(file, err);
    PCBYTE e = fs->buffer + file->entry_pos.pos;
    err = dir_regular_slot(e);
    if (err)return err;
    DWORD disk_first = (((DWORD)read16(e + 20) << 16) | read16(e + 26)) & 0x0fffffff;
    if (disk_first != file->first_cluster || read32(e + 28) != file->length)
        return FS_ERR_BAD_HANDLE;

    PCBYTE src = buffer;
    while (*written_count < count) {
        DWORD cluster_size=512u*fs->sectors_per_cluster;
        DWORD index=file->position/cluster_size, offset=file->position%512;
        DWORD sector=(file->position/512)%fs->sectors_per_cluster;
        DWORD c = 0, tail = 0, fresh = 0;
        DWORD used=file->length/cluster_size+(file->length%cluster_size!=0);
        if (index >= fs->cluster_count)return FS_ERR_NOFREE;
        if (!file->first_cluster) {
            if (file->length || file->position)return FS_ERR_FORMAT;
        } else if (index < used || !index) {
            err = file_cluster(file, index, &c);
            if (err)return file_write_error(file, err);
        } else {
            /* 只在文件长度之外扩展；原长度以内的短链属于损坏。 */
            err = file_cluster(file, index - 1, &tail);
            if (err)return file_write_error(file, err);
            int status = next_cluster(fs, tail, &c);
            if (status < 0)return file_write_error(file, status);
            if (!status)c = 0;
        }
        if (!c) {
            err = invalidate_fsinfo(fs);
            if (err)return file_write_error(file, err);
            DWORD last;
            err = alloc_clusters(fs, 1, &c, &last);
            if (err)return file_write_error(file, err);
            fresh = 1;
        }
        DWORD amount=cluster_size-file->position%cluster_size;
        if (amount>count-*written_count)amount=count-*written_count;
        /* Batch sectors within a cluster, retaining the data-before-metadata barrier. */
        for (DWORD copied=0;copied<amount;sector++,offset=0) {
            DWORD chunk=512-offset;
            if (chunk>amount-copied)chunk=amount-copied;
            QWORD lba=cluster_to_lba(fs,c)+sector;
            if (fresh)memzero(fs->buffer,512);
            else if (offset || chunk!=512) {
                err=read_sector(fs,lba);
                if (err)break;
            }
            memcpy(fs->buffer+offset,src+copied,chunk);
            err=write_sector(fs,lba);
            if (err)break;
            copied+=chunk;
        }
        if (!err)err = fs_sync(fs); /* 数据先于新增引用/长度落盘。 */
        if (err) {
            if (fresh) {
                int cleanup = free_clusters(fs, c); /* 尚未被文件引用。 */
                if (cleanup)err = cleanup;
            }
            return file_write_error(file, err);
        }
        if (fresh && tail) {
            err = append_clusters(fs, tail, c);
            if (!err)err = fs_sync(fs);
            if (err)return file_write_error(file, err); /* 不能盲目释放。 */
        }
        DWORD first = file->first_cluster ? file->first_cluster : c;
        DWORD position = file->position + amount;
        DWORD length = position > file->length ? position : file->length;
        /* 即使长度未变，也更新 ARCHIVE 属性。 */
        err = dir_update_entry(fs, &file->entry_pos, first, length);
        if (!err)err = fs_sync(fs);
        if (err)return file_write_error(file, err);
        file->first_cluster = first;
        file->length = length;
        file->position = position;
        file->attr |= 0x20;
        file->current_cluster = c;
        file->current_cluster_index = index;
        *written_count += amount;
        src += amount;
    }
    return 0;
}
