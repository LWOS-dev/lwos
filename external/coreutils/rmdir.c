#include "file_cmd.h"

int main(int argc,char **argv) {
    char path[256];
    FS_VOLUME fs;
    int rc=file_command(&fs,argc,argv,1,path,0);
    return rc ? rc : fs_rmdir(&fs,path);
}
