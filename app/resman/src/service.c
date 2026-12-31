#include "../include/resman.h"
#include "../include/pit.h"
#include "mem.h"
#include "string.h"

/* Only the dedicated Connection profile reserves the Ethernet device. */
typedef struct {
    PCSTR name, path;
    DWORD requires, timeout;
} SERVICE_DEF;
static const SERVICE_DEF plan[] = {
#ifdef RM_NETWORK
    {"NETWORK","/NETWORK.EXE",0,8000},
#elif defined(RM_SERVICE_TEST)
#include "../../../tests/service_plan.inc"
#endif
    {0}
};
enum { COUNT = sizeof(plan)/sizeof(plan[0])-1 };
_Static_assert(COUNT<=32,"service dependency mask");
static RM_SERVICE services[COUNT+1];
static DWORD manager, count, sequence;
static int initialized;

/* The first error remains visible even after a timed-out task exits. */
static void change(RM_SERVICE *s, DWORD state, DWORD stage, int code) {
    s->state=state;
    s->stage=stage;
    s->code=code;
    s->changed=++sequence;
    if (state==SVC_READY) s->ready=s->changed;
}

/* Called with IRQs masked. One forward pass propagates a lost prerequisite
 * through the ordered table, including dependents already serving requests. */
static int available(DWORD i) {
    for (DWORD j=0;j<i;j++)
        if ((plan[i].requires & (1u<<j)) && services[j].state!=SVC_READY)
            return 0;
    return 1;
}

static void refresh(void) {
    for (DWORD i=0;i<count;i++) {
        RM_SERVICE *s=&services[i];
        if (s->state>SVC_READY) continue;
        for (DWORD j=0;j<i;j++) {
            if ((plan[i].requires & (1u<<j)) && services[j].state>SVC_READY) {
                change(s,s->state==SVC_PENDING ? SVC_SKIPPED : SVC_LOST,
                       SVC_DEPENDENCY,RM_ERR_NOT_READY);
                break;
            }
        }
        if (s->state==SVC_STARTING &&
            (int)(timer_ticks-s->started)>= (int)plan[i].timeout)
            change(s,SVC_FAILED,SVC_TIMEOUT,RM_ERR_TIMEOUT);
    }
}

int resman_service_get(DWORD i, RM_SERVICE *out) {
    if (!out || i>=count) return RM_ERR_ARGUMENT;
    DWORD flags=mem_irq_save();
    refresh();
    *out=services[i];
    mem_irq_restore(flags);
    return RM_OK;
}

int resman_service_ready(void) {
    DWORD flags=mem_irq_save();
    int rc=RM_ERR_NOT_READY;
    refresh();
    for (DWORD i=0;i<count;i++) {
        RM_SERVICE *s=&services[i];
        if (s->state!=SVC_STARTING || s->task_id!=current_task->id) continue;
        change(s,SVC_READY,SVC_NONE,0);
        task_wake_locked(manager,TASK_WAIT_SERVICE);
        rc=RM_OK;
        break;
    }
    mem_irq_restore(flags);
    return rc;
}

/* Exit and kill both run under the scheduler lock, before ID reuse. */
void service_gone(DWORD id, int code) {
    if (!id) return;
    for (DWORD i=0;i<count;i++) {
        RM_SERVICE *s=&services[i];
        if (s->task_id!=id) continue;
        refresh();
        if (s->state==SVC_READY || s->state==SVC_STARTING)
            change(s,SVC_FAILED,s->state==SVC_READY ? SVC_EXIT : SVC_EARLY_EXIT,code);
        s->task_id=0;
        refresh();
        task_wake_locked(manager,TASK_WAIT_SERVICE);
        break;
    }
}

static void launch(DWORD i) {
    PRM_IMAGE image=0;
    PCSTR phase;
    int rc=resman_load_path(plan[i].path,&image,&phase);
    DWORD flags=mem_irq_save();
    RM_SERVICE *s=&services[i];
    refresh(); /* A dependency may have exited during disk I/O. */
    if (s->state==SVC_PENDING && available(i)) {
        DWORD stage=SVC_LOAD;
        if (!rc && (image->flags & LWP_FLAG_TEXT)) rc=RM_ERR_FORMAT;
        if (!rc) {
            stage=SVC_CREATE;
            rc=resman_task_create(image,0,&s->task_id);
        }
        if (rc) change(s,SVC_FAILED,stage,rc);
        else {
            image=0;
            memcpy(task[s->task_id].name,s->name,sizeof(s->name));
            s->started=timer_ticks;
            change(s,SVC_STARTING,SVC_NONE,0);
        }
    }
    mem_irq_restore(flags);
    if (image) resman_image_unload(image);
}

static int supervise(PCLW_ENV env) {
    (void)env;
#ifdef RM_SERVICE_TEST
    /* Exercise repeated initialization from the scheduled instance. */
    if (service_boot()!=RM_OK || manager!=current_task->id) return RM_ERR_NOT_READY;
#endif
    for (;;) {
        DWORD flags=mem_irq_save();
        refresh();
        DWORD i=0, delay=0x7fffffffu, now=timer_ticks;
        for (;i<count;i++) {
            RM_SERVICE *s=&services[i];
            if (s->state==SVC_PENDING && available(i)) break;
            if (s->state==SVC_STARTING) {
                DWORD left=plan[i].timeout-(now-s->started);
                if (left<delay) delay=left;
            }
        }
        if (i==count) {
            current_task->wake_tick=now+delay;
            task_block_locked(TASK_WAIT_SERVICE);
        }
        mem_irq_restore(flags);
        if (i<count) launch(i);
    }
    return RM_OK;
}

int service_boot(void) {
    if (initialized) return RM_OK;
    DWORD n=COUNT;
    for (DWORD i=0;i<n;i++) {
        const SERVICE_DEF *d=&plan[i];
        if (!d->name || !*d->name || strlen(d->name)>=sizeof(services[i].name) ||
            !d->path || *d->path!='/' || !d->timeout || d->timeout>0x7fffffffu ||
            (d->requires>>i)) return RM_ERR_ARGUMENT;
        for (DWORD k=0;d->name[k];k++)
            services[i].name[k]=to_upper(d->name[k]);
        for (DWORD j=0;j<i;j++)
            if (!strcmp(services[j].name,services[i].name)) return RM_ERR_ARGUMENT;
    }
    if (n) {
        int rc=service_worker_start(supervise,&manager);
        if (rc) return rc;
    }
    count=n;
    initialized=1;
    return RM_OK;
}
