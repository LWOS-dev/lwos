#include "abi.h"
#include "app.h"
#include "task.h"

PVOID *lw_abi_base, *rm_base;
#define CHECK(condition) do { if (!(condition)) return -__LINE__; } while (0)

static int responder(void) {
    RM_MESSAGE request;
    CHECK(rm_ipc_recv(&request, 1000) == RM_OK);
    CHECK(request.type == 1 && request.cookie == 77 && request.value == 123);
    request.type = 2;
    CHECK(rm_ipc_send(request.sender, &request) == RM_OK);
    return 17;
}

int lwp_main(PCLW_ENV env) {
    lw_abi_base = env->abi;
    rm_base = env->rm;
    PTASK self = *(PTASK *)rm_base[LW_RM_SLOT_TASK_CURRENT];
    if (self->id != 1) return responder();

    DWORD local, child, peer;
    RM_MESSAGE msg = {0};
    CHECK(rm_ipc_endpoint(self->id, &local) == RM_OK);
    CHECK(rm_ipc_recv(&msg, 0) == RM_ERR_TIMEOUT);
    DWORD start = rm_uptime_ms();
    CHECK(rm_ipc_recv(&msg, 10) == RM_ERR_TIMEOUT);
    CHECK(rm_uptime_ms() - start >= 10);
    for (DWORD i = 0; i < RM_IPC_CAPACITY; i++) {
        msg.value = i;
        CHECK(rm_ipc_send(local, &msg) == RM_OK);
    }
    CHECK(rm_ipc_send(local, &msg) == RM_ERR_QUEUE_FULL);
    for (DWORD i = 0; i < RM_IPC_CAPACITY; i++) {
        CHECK(rm_ipc_recv(&msg, 0) == RM_OK);
        CHECK(msg.sender == local && msg.value == i);
    }

    volatile TASK *tasks = rm_base[LW_RM_SLOT_TASK_TABLE];
    CHECK(lw_app_launch(lw_blk_get(0), "/GHOST.EXE", 0, &child) == RM_OK);
    CHECK(rm_ipc_endpoint(child, &peer) == RM_OK);
    while (tasks[child].state == TASK_READY) rm_sleep(1);
    CHECK(tasks[child].state == TASK_WAITING);
    msg = (RM_MESSAGE){.sender=peer, .type=1, .cookie=77, .value=123};
    CHECK(rm_ipc_send(peer, &msg) == RM_OK);
    msg.value = 0;
    CHECK(rm_ipc_recv(&msg, 1000) == RM_OK);
    CHECK(msg.sender == peer && msg.type == 2 && msg.cookie == 77 && msg.value == 123);
    while (tasks[child].state != TASK_DEAD) rm_sleep(1);
    CHECK(rm_ipc_send(peer, &msg) == RM_ERR_NOT_READY);
    int code;
    CHECK(rm_task_reap(child, &code) == RM_OK && code == 17);
    DWORD replacement, fresh;
    CHECK(lw_app_launch(lw_blk_get(0), "/GHOST.EXE", 0, &replacement) == RM_OK);
    CHECK(child == replacement);
    CHECK(rm_ipc_endpoint(child, &fresh) == RM_OK && fresh != peer);
    CHECK(rm_ipc_send(peer, &msg) == RM_ERR_NOT_READY);
    while (tasks[child].state == TASK_READY) rm_sleep(1);
    CHECK(tasks[child].state == TASK_WAITING);
    CHECK(rm_task_kill(child) == RM_OK);
    CHECK(rm_ipc_send(fresh, &msg) == RM_ERR_NOT_READY);
    CHECK(rm_task_reap(child, &code) == RM_OK && code == RM_TASK_EXIT_KILLED);
    return 42;
}
