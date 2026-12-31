#include "../include/resman.h"
#include "../include/session_model.h"
#include "../include/pit.h"
#include "abi.h"
#include "mem.h"
#include "../../../resource/vgafont.h"

static SESSION_SET consoles={.fgconsole=-1,.wantconsole=-1};
static SESSION_INFO last;
static DWORD worker, terminal, ghost, deadline, painting, retiring;
static DWORD children[TASK_MAX], next_request;
static int frozen, switching;
static DWORD switch_limit, activation_limit, launch_generation;
static PWORD saved_cells;
extern TTY_SCREEN tty0;

int session_enabled(void) { return worker!=0 && consoles.fgconsole>=0; }
int session_graphical(DWORD id) { return id && id==ghost; }
int session_input(DWORD id) {
    return !session_enabled() || (!frozen && consoles.owner==id);
}
static void notify(void) {
    if (worker) task_wake_locked(worker,TASK_WAIT_SESSION);
}
void session_hotkey(int n) {
    session_request(&consoles,n);
    notify();
}
void session_inherit(DWORD parent,DWORD id) {
    if (ghost && (parent==ghost || children[parent])) children[id]=last.request;
}
void session_reaped(DWORD id) {
    children[id]=0;
    if (id==retiring) retiring=0;
}

static int role(void) {
    if (!current_task || !session_enabled()) return SESSION_NONE;
    return current_task->id==terminal ? SESSION_TTY :
           current_task->id==ghost ? SESSION_GHOST : SESSION_NONE;
}
static int query(DWORD request,SESSION_INFO *out) {
    if (!out) return RM_ERR_ARGUMENT;
    DWORD flags=mem_irq_save();
    int rc=RM_ERR_NOT_READY;
    if (worker && (!request || request==last.request)) {
        *out=last;
        out->foreground=consoles.fgconsole;
        out->wanted=consoles.wantconsole;
        out->owner=consoles.owner;
        out->epoch=consoles.epoch;
        rc=RM_OK;
    }
    mem_irq_restore(flags);
    return rc;
}
static int launch(DWORD slot,PDWORD request) {
    if (slot>=SESSION_COUNT || !request) return RM_ERR_ARGUMENT;
    DWORD flags=mem_irq_save();
    int rc=RM_ERR_NOT_READY;
    if (session_enabled() && !retiring) {
        if (!ghost && last.state!=SESSION_QUEUED && last.state!=SESSION_LOADING) {
            if (!++next_request) ++next_request;
            launch_generation=consoles.slot[slot].generation;
            last=(SESSION_INFO){.request=next_request,.slot=slot,.state=SESSION_QUEUED};
            notify();
        }
        if (slot==last.slot) {
            *request=last.request;
            rc=RM_OK;
        }
    }
    mem_irq_restore(flags);
    return rc;
}

static int ready(void) {
    DWORD flags=mem_irq_save();
    int rc=RM_ERR_NOT_READY;
    if (role()==SESSION_GHOST && last.state==SESSION_STARTING &&
        launch_generation==consoles.slot[last.slot].generation &&
        !session_expired(timer_ticks,deadline)) {
        last.state=SESSION_READY;
        session_set_host(&consoles,last.slot,1,ghost);
        notify();
        rc=RM_OK;
    }
    mem_irq_restore(flags);
    return rc;
}

/* A frame is a cooperative lease. Never take the display away in mid-blit. */
static DWORD begin(void) {
    DWORD flags=mem_irq_save(), result=0;
    if (!painting && !switching && role() && consoles.owner==current_task->id) {
        painting=current_task->id;
        result=consoles.epoch;
    }
    mem_irq_restore(flags);
    return result;
}
static void end(int presented) {
    DWORD flags=mem_irq_save();
    if (painting && painting==current_task->id) {
        painting=0;
        if (presented && frozen && !switching) {
            frozen=0;
            notify();
            resman_route_input(consoles.owner);
        }
        if (switching) notify();
    }
    mem_irq_restore(flags);
}
const SESSION_OPS session_ops={launch,query,ready,begin,end,role};

/* Called before a dead task can be reaped. Keep MONITOR asleep until
 * the worker selects the replacement, even when the old task was killed. */
int session_gone(DWORD id,int code) {
    if (!id || (id!=terminal && id!=ghost)) return 0;
    if (id==terminal) {
        terminal=0;
        session_set_host(&consoles,0,0,0);
    } else {
        session_set_host(&consoles,last.slot,1,0);
        if (last.state!=SESSION_FAILED) {
            last.state=last.state==SESSION_READY ? SESSION_EXITED : SESSION_FAILED;
            last.code=code;
        }
        last.task=0;
        retiring=ghost;
        ghost=0;
    }
    if (painting==id) painting=0;
    if (consoles.owner==id) frozen=1;
    notify();
    return 1;
}

static void load_ghost(void) {
    PCSTR phase;
    PRM_IMAGE image=0;
    int rc=resman_load_path("/GHOST.EXE",&image,&phase);
    DWORD flags=mem_irq_save();
    if (!rc && (!session_enabled() || (image->flags & LWP_FLAG_TEXT))) rc=RM_ERR_FORMAT;
    if (!rc) rc=resman_task_create(image,0,&ghost);
    if (!rc) {
        memcpy(task[ghost].name,"GHOST.EXE",10);
        last.task=ghost;
        last.state=SESSION_STARTING;
        deadline=timer_ticks+5000;
    } else {
        last.state=SESSION_FAILED;
        last.code=rc;
    }
    mem_irq_restore(flags);
    if (rc && image) resman_image_unload(image);
}

/* Repaint even when the terminal is blocked inside a synchronous command.
 * Use a private copy so resize or task exit cannot invalidate the pointer. */
static int repaint(void) {
    DWORD w=lw_get_fb_w(), h=lw_get_fb_h(), pitch=lw_get_fb_pitch();
    DWORD cols=w/8,rows=h/16;
    if (!cols || !rows || lw_get_fb_bpp()!=32 || !lw_get_fb() ||
        (QWORD)cols*rows>0x3fffffffu) return RM_ERR_FORMAT;
    PWORD cells=saved_cells;
    DWORD flags=mem_irq_save();
    DWORD cursor=tty0.cursor;
    int valid=tty0.cols==cols && tty0.rows==rows;
    if (valid) memcpy(cells,tty0.cells,cols*rows*2);
    mem_irq_restore(flags);
    if (valid) {
        for (DWORD y=0;y<h;y++) {
            PDWORD dst=(PDWORD)(lw_get_fb()+pitch*y);
            for (DWORD x=0;x<w;x++) {
                DWORD i=(y/16)*cols+x/8;
                int pixel=y/16<rows && x/8<cols &&
                    ((i==cursor && y%16>=14) ||
                     (g_8x16_font[(BYTE)cells[i]*16+y%16] & (128u>>(x%8))));
                dst[x]=pixel ? 0xffffff : 0;
            }
        }
    }

    return valid ? RM_OK : RM_ERR_NOT_READY;
}

static void cleanup(void) {
    int code;
    for (DWORD id=1;id<TASK_MAX;id++) {
        if (children[id]!=last.request) continue;
        resman_task_kill(id);
        resman_task_reap(id,&code);
    }
    if (retiring) resman_task_reap(retiring,&code);
}

static int run(PCLW_ENV env) {
    (void)env;
    for (;;) {
        DWORD flags=mem_irq_save();
        DWORD now=timer_ticks, wake=now+0x7fffffffu;
        if (last.state==SESSION_STARTING) {
            if (session_expired(now,deadline)) {
                last.state=SESSION_FAILED;
                last.code=RM_ERR_TIMEOUT;
                resman_task_kill(ghost);
            } else wake=deadline;
        }
        if (frozen && !switching && ghost && consoles.owner==ghost) {
            if (session_expired(now,activation_limit)) {
                last.state=SESSION_FAILED;
                last.code=RM_ERR_TIMEOUT;
                resman_task_kill(ghost);
            } else wake=activation_limit;
        }
        int n=session_target(&consoles);
        DWORD target=session_top(&consoles,n);
        if (target!=consoles.owner) {
            if (!switching) {
                switching=frozen=1;
                switch_limit=now+500;
            }
            if (!painting) {
                session_commit(&consoles,n);
                if (!consoles.epoch) consoles.epoch=1;
                switching=0;
                if (target==terminal && target) {
                    switching=1;
                    mem_irq_restore(flags);
                    int rc=repaint();
                    flags=mem_irq_save();
                    switching=0;
                    if (rc && terminal) resman_task_kill(terminal);
                    if (!terminal) { mem_irq_restore(flags); continue; }
                }
                frozen=target && target==ghost;
                if (frozen) activation_limit=timer_ticks+2000;
                resman_route_input(target);
                mem_irq_restore(flags);
                continue;
            }
            if (session_expired(now,switch_limit)) {
                consoles.wantconsole=-1;
                switching=frozen=0;
                if (n==consoles.fgconsole && target==ghost) {
                    last.state=SESSION_FAILED;
                    last.code=RM_ERR_TIMEOUT;
                    resman_task_kill(ghost);
                }
            } else wake=switch_limit;
        } else {
            consoles.wantconsole=-1;
            if (switching) switching=frozen=0;
        }
        if (retiring) {
            mem_irq_restore(flags);
            cleanup();
            continue;
        }
        if (last.state==SESSION_QUEUED) {
            last.state=SESSION_LOADING;
            mem_irq_restore(flags);
            load_ghost();
            continue;
        }
        current_task->wake_tick=wake;
        task_block_locked(TASK_WAIT_SESSION);
        mem_irq_restore(flags);
    }
    return 0;
}

int session_init(DWORD tty) {
    QWORD bytes=(QWORD)(lw_get_fb_w()/8)*(lw_get_fb_h()/16)*2;
    if (!bytes || bytes>0x7fffffffu) return RM_ERR_FORMAT;
    saved_cells=kmalloc((int)bytes);
    if (!saved_cells || saved_cells==(PWORD)-1 || saved_cells==(PWORD)-2)
        return RM_ERR_MEMORY;
    int rc=session_worker_start(run,&worker);
    if (rc) { kfree(saved_cells); return rc; }
    terminal=tty;
    session_set_host(&consoles,0,0,tty);
    session_commit(&consoles,0);
    return RM_OK;
}
