#include "resman.h"
#include "task.h"
PVOID *rm_base;
#define CHECK(c) do { if (!(c)) return -__LINE__; } while (0)

int lwp_main(PCLW_ENV env) {
    rm_base=env->rm;
    PTASK self=*(PTASK *)rm_base[LW_RM_SLOT_TASK_CURRENT];
    RM_SERVICE s;
    DWORD i=0;
    for (;;i++) {
        CHECK(!rm_service_get(i,&s));
        if (s.task_id==self->id) break;
    }
    if (i==5) return 17;
    if (i==7) {
        rm_sleep(300);
        CHECK(rm_service_ready()==RM_ERR_NOT_READY);
        return 42;
    }
    if (i==11) {
        rm_sleep(10000);
        return 99;
    }
    if (i==0) rm_sleep(500);
    if (i==1) CHECK(!rm_service_get(0,&s) && s.state==SVC_READY);
    CHECK(!rm_service_ready());
    CHECK(rm_service_ready()==RM_ERR_NOT_READY);
    if (i==9) {
        do {
            rm_sleep(10);
            CHECK(!rm_service_get(10,&s));
        } while (s.state!=SVC_READY);
        return 23;
    }
    if (i==10) {
        do {
            rm_sleep(10);
            CHECK(!rm_service_get(i,&s));
        } while (s.state==SVC_READY);
        CHECK(s.state==SVC_LOST && s.stage==SVC_DEPENDENCY);
        CHECK(!rm_service_get(9,&s) && s.state==SVC_FAILED && s.code==23);
        return 42;
    }
    for (;;) rm_sleep(60000);
    return 0;
}
