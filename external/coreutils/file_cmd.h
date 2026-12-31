#include "default_volume.h"
#ifndef LW_FILE_CMD_H
#define LW_FILE_CMD_H
#include "abi.h"
#include "crt.h"
#include "fs.h"
#include "path.h"
#include "stdio.h"

static inline int file_command(PFS_VOLUME fs, int argc, char **argv, int operands,
                               PSTR first, PSTR second) {
    if (argc!=operands+1 || !argv[1][0] || (operands==2 && !argv[2][0])) {
        printf("Usage: %s PATH%s\n",argv[0],operands==2 ? " DEST" : "");
        return FS_ERR_ARGUMENT;
    }
    int rc=lw_path_resolve(lw_env_cwd(lw_env),argv[1],first,256);
    if (!rc && operands==2)rc=lw_path_resolve(lw_env_cwd(lw_env),argv[2],second,256);
    return rc ? rc : lw_mount_default(fs);
}
#endif
