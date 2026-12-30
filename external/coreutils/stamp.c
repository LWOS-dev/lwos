#include "file_cmd.h"
#include "string.h"

int main(int argc,char **argv) {
    if (argc!=3 || strlen(argv[2])!=14) {
        printf("Usage: stamp FILE YYYYMMDDhhmmss\n");
        return FS_ERR_ARGUMENT;
    }
    unsigned field[6]={0};
    for (unsigned i=0;i<14;i++) {
        char digit=argv[2][i];
        if (digit<'0' || digit>'9')return FS_ERR_ARGUMENT;
        unsigned index=i<4 ? 0 : i/2-1;
        field[index]=field[index]*10+digit-'0';
    }
    if (field[0]<1980 || field[0]>2107 || field[1]>12 || field[2]>31 ||
        field[3]>23 || field[4]>59 || field[5]>59)return FS_ERR_ARGUMENT;
    WORD date=(field[0]-1980)*512+field[1]*32+field[2];
    WORD time=field[3]*2048+field[4]*32+field[5]/2;
    FS_VOLUME fs;
    char path[256];
    int rc=file_command(&fs,2,argv,1,path,0);
    return rc ? rc : fs_set_timestamp(&fs,path,date,time);
}
