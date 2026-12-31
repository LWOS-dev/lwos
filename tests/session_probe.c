/* Installed only into the disposable P05 test copy. */
#include "app.h"
#include "default_volume.h"
PVOID *lw_abi_base,*rm_base;
#define CHECK(e) do { if (!(e)) return -__LINE__; } while (0)
int lwp_main(PCLW_ENV env) {
    rm_base=env->rm;
    lw_abi_base=env->abi;
    SESSION_INFO s;
    CHECK(!rm_session->query(0,&s));
    if (rm_session->role()==SESSION_GHOST) {
        /* Fault injection: never ready, or ready but never paint. */
        if (s.slot==2) CHECK(!rm_session->ready());
        if (s.slot==4) {
            CHECK(!rm_session->ready());
            while (!rm_session->begin()) rm_sleep(1);
            rm_session->end(1);
            CHECK(rm_session->begin());
            rm_sleep(1800); /* force the 500 ms stop-paint deadline */
            rm_session->end(1);
            rm_sleep(1500);
            return 42;
        }
        rm_sleep(12000);
        return 17;
    }
    if (env->argc) {
        DWORD slot,id;
        PBLKDEV disk=lw_default_device(&slot);
        return lw_app_launch_partition(disk,slot,"/BIN/P05.EXE",0,&id);
    }
    DWORD tty=s.owner, request, duplicate;
    int kill_tty=s.code==RM_TASK_EXIT_KILLED;
    rm_sleep(1600); /* Leave time for a draft in the caller's CCP. */
    CHECK(!rm_session->launch(0,&request));
    CHECK(!rm_session->launch(0,&duplicate) && duplicate==request);
    CHECK(rm_session->launch(2,&duplicate)==RM_ERR_NOT_READY);
    do {
        rm_sleep(10);
        CHECK(!rm_session->query(request,&s));
    } while (s.state<SESSION_READY || s.owner!=s.task);
    rm_sleep(2000);
    CHECK(!rm_task_kill(kill_tty ? tty : s.task));
    return 42;
}
