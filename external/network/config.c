#include "default_volume.h"
#include "lwip/ip4_addr.h"

static int address(PCSTR s, ip4_addr_t *out) {
    char canonical[16];
    return ip4addr_aton(s, out) && ip4addr_ntoa_r(out, canonical, sizeof(canonical)) &&
           !strcmp(s, canonical);
}
static int host(const ip4_addr_t *ip, const ip4_addr_t *mask) {
    DWORD bits = ip->addr & ~mask->addr;
    return bits && bits != ~mask->addr && ip4_addr1(ip) > 0 && ip4_addr1(ip) < 224 &&
           !ip4_addr_isloopback(ip);
}

/* Deliberately require an explicit profile. An image copied without its
 * configuration must not silently expose an anonymous upload endpoint. */
int read_config(ip4_addr_t *ip, ip4_addr_t *mask, ip4_addr_t *gw, int *ftp) {
    FS_VOLUME volume;
    FS_FILE file = {0};
    int rc = lw_mount_default(&volume);
    if (rc)
        return rc;
    rc = fs_file_open(&volume, "/NET.CFG", &file);
    if (rc)
        return rc;
    char buf[96], *field[4];
    DWORD size;
    rc = fs_file_read(&file, buf, sizeof(buf), &size);
    fs_file_close(&file);
    if (rc)
        return rc;
    if (size >= sizeof(buf))
        return FS_ERR_FORMAT;
    buf[size] = 0;
    int n = 0, space = 1;
    for (DWORD i = 0; i < size; i++) {
        if (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\r' || buf[i] == '\n') {
            buf[i] = 0;
            space = 1;
        } else {
            if (!buf[i])
                return FS_ERR_FORMAT;
            if (space) {
                if (n == 4)
                    return FS_ERR_FORMAT;
                field[n++] = buf + i;
                space = 0;
            }
        }
    }
    if (n != 4 || !address(field[0], ip) || !address(field[1], mask) || !address(field[2], gw) ||
        !mask->addr || !ip4_addr_netmask_valid(mask->addr) || !host(ip, mask) ||
        (gw->addr && (!host(gw, mask) || ip4_addr_cmp(ip, gw) || !ip4_addr_netcmp(ip, gw, mask))))
        return FS_ERR_FORMAT;
#ifdef LW_SSH
    if (!strcmp(field[3], "SSH") || !strcmp(field[3], "FTP+SSH")) {
        *ftp = field[3][0] == 'S' ? 2 : 3;
        return 0;
    }
#endif
    *ftp = !strcmp(field[3], "FTP");
    return *ftp || !strcmp(field[3], "ECHO") ? 0 : FS_ERR_FORMAT;
}
