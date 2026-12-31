#include "crt.h"
#include "stdio.h"
#include "string.h"

int main(int argc,char **argv) {
    static PCSTR states[]={"PENDING","STARTING","READY","FAILED","SKIPPED","LOST"};
    static PCSTR stages[]={"-","LOAD","CREATE","TIMEOUT","EARLY-EXIT","EXIT","DEPENDENCY"};
    if (argc>2 || (argc==2 && strcmp(argv[1],"list"))) {
        printf("Usage: service [list]\n");
        return RM_ERR_ARGUMENT;
    }
    if (!rm_base || !rm_version || rm_version()<5 || !rm_service_get) return RM_ERR_ABI;
    RM_SERVICE s;
    printf("NAME STATE TASK STAGE CODE\n");
    DWORD i=0;
    while (!rm_service_get(i++,&s))
        printf("%s %s %u %s %d\n",s.name,states[s.state],s.task_id,stages[s.stage],s.code);
    if (i==1) printf("No configured services\n");
    return 0;
}
