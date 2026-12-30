#include "file_cmd.h"

int main(int argc,char **argv) {
    char source[256],dest[256];
    FS_VOLUME fs;
    int rc=file_command(&fs,argc,argv,2,source,dest);
    return rc ? rc : fs_rename(&fs,source,dest);
}
