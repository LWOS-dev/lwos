#include "../include/keyboard.h"
#include "../include/task.h"
#include "abi.h"
#include "mouse.h"
#include "../include/session.h"

#define QUEUE_SIZE 128u
#define WAIT_LIMIT 100000u

static BYTE scans[QUEUE_SIZE];
static volatile DWORD head, tail;
volatile DWORD kb_irq_cnt;
volatile BYTE kb_last_sc;
volatile DWORD kb_dropped;
volatile DWORD kb_recovered;
static int keyboard_ready;
static void controller_receive(int recovery);

DWORD keyboard_owner=0;
static int input_enabled, moved;
static RM_MOUSE_POS position;
static int max_x, max_y;
static BYTE buttons, ignored_buttons;
static BYTE down[256], suppressed[256], extended;
static BYTE alt;
static int mouse_keys[QUEUE_SIZE];
static DWORD mouse_head, mouse_tail;

/* All mouse state and queue access is protected by IF=0. */
static void mouse_receive(void)
{
    MOUSE_EVENT event;
    mouse_poll();
    while (mouse_read(&event)) {
        position.x += event.dx;
        position.y -= event.dy;
        if (position.x < 0) position.x = 0;
        if (position.y < 0) position.y = 0;
        if (position.x > max_x) position.x = max_x;
        if (position.y > max_y) position.y = max_y;
        if (event.dx || event.dy) moved = 1;
        /* Monitor reads keyboard only. Track the physical pointer but never
         * queue its clicks or wake monitor for motion between GUI sessions. */
        if (!keyboard_owner) {
            buttons=event.buttons;
            moved=0;
            continue;
        }
        BYTE changed = (buttons ^ event.buttons) & ~ignored_buttons;
        ignored_buttons &= event.buttons;
        for (unsigned i=0; i<3; i++) {
            if (!(changed & (1u<<i))) continue;
            DWORD next=(mouse_head+1)&(QUEUE_SIZE-1);
            if (next==mouse_tail) mouse_tail=(mouse_tail+1)&(QUEUE_SIZE-1);
            mouse_keys[mouse_head]=(VK_LBUTTON+(int)i) |
                ((event.buttons & (1u<<i)) ? 0 : VK_KEYUP);
            mouse_head=next;
        }
        buttons=event.buttons;
        if (moved || mouse_head!=mouse_tail)
            task_wake_locked(keyboard_owner,TASK_WAIT_KEYBOARD);
    }
}

static void mouse_irq(PISR_FRAME frame)
{
    (void)frame;
    controller_receive(0);
    lw_outb(0xa0,0x20);
    lw_outb(0x20,0x20);
}

static DWORD lock(void)
{
    DWORD flags;
    asm volatile("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static void unlock(DWORD flags)
{
    asm volatile("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}

/* IRQ 和前台命令事务都在 IF=0 时入队。满时丢弃新字节并计数。 */
static void queue_byte(BYTE scan)
{
    DWORD next=(head+1)&(QUEUE_SIZE-1);
    if (next==tail) {
        kb_dropped++;
        return;
    }
    scans[head]=scan;
    head=next;
    task_wake_locked(keyboard_owner,TASK_WAIT_KEYBOARD);
}

/* Decode the shortcut before the application consumes any scan bytes. */
static void enqueue(BYTE scan) {
    if (!session_enabled()) { queue_byte(scan); return; }
    if (scan==0xe0) { extended=1; return; }
    BYTE ext=extended, code=scan&127, up=scan&128;
    extended=0;
    unsigned index=code+128u*ext;
    BYTE repeat=down[index];
    down[index]=!up;
    if (code==0x38) {
        if (up) alt &= ~(1u<<ext);
        else alt |= 1u<<ext;
    }
    if (suppressed[index]) {
        if (up) suppressed[index]=0;
        return;
    }
    if (!ext && !up && alt && code>=2 && code<=9) {
        suppressed[index]=1;
        if (!repeat) session_hotkey(code-2);
        return;
    }
    if (ext) queue_byte(0xe0);
    queue_byte(scan);
}

/* IRQs masked. Invalidate queued events and held input before first paint. */
void resman_route_input(DWORD id) {
    tail=head;
    mouse_tail=mouse_head;
    ignored_buttons=buttons;
    for (unsigned i=0;i<256;i++) suppressed[i]=down[i];
    if (lw_abi_base[LW_SLOT_KBD_HANDOFF])
        LW_CALL(LW_SLOT_KBD_HANDOFF,void (*)(void))();
    resman_tty_discard();
    keyboard_owner=id;
    moved=!!id;
    task_wake_locked(id,TASK_WAIT_KEYBOARD);
}

/* Both devices share port 0x60. Drain by the status source bit, rather
 * than assuming that the interrupt vector identifies the next queued byte.
 * Bounded work keeps a noisy controller from starving IRQ0/the scheduler.
 * All callers have IF=0; keyboard command transactions also mask IRQs,
 * so the PIT fallback cannot steal their replies.
 */
static void controller_receive(int recovery)
{
    for (unsigned i=0; i<32; i++) {
        BYTE status=lw_inb(0x64);
        if (!(status&1))break;
        if ((status&0x20) && input_enabled) {
            mouse_receive(); /* also resets partial packets on bad AUX data */
            continue;
        }
        BYTE data=lw_inb(0x60);
        if (status&0x20)continue; /* drain inactive AUX, never decode as keys */
        if (status&0xc0)continue;
        kb_last_sc=data;
        if (recovery)kb_recovered++;
        else kb_irq_cnt++;
        enqueue(data);
    }
}

void resman_keyboard_poll(void)
{
    /* PIT may be running before the keyboard's source is installed. */
    if (keyboard_ready)controller_receive(1);
}

void kb_irq(PISR_FRAME frame)
{
    (void)frame;
    controller_receive(0);
    lw_outb(0x20,0x20);
}

static int read_scan(PBYTE scan)
{
    DWORD flags=lock();
    if (!current_task || current_task->id!=keyboard_owner || !session_input(current_task->id)) {
        unlock(flags);
        return 0;
    }
    int available=head!=tail;
    if (available) {
        *scan=scans[tail];
        tail=(tail+1)&(QUEUE_SIZE-1);
    }
    unlock(flags);
    return available;
}

static void wait_scan(void)
{
    DWORD flags=lock();
    if (!(flags&0x200)||!current_task) {
        unlock(flags);
        return;
    }
    while (1) {
        int mine=current_task&&current_task->id==keyboard_owner && session_input(current_task->id);
        if (mine&&head!=tail)break;
        task_block_locked(TASK_WAIT_KEYBOARD);
    }
    unlock(flags);
}

/* 在前台短暂关闭中断，防止 IRQ 抢走命令 ACK。
 * 等回复期间的扫描码仍入队，不当作 ACK 丢弃。
 */
static int send_acknowledged(BYTE byte)
{
    for (int retry=0; retry<3; retry++) {
        DWORD tries;
        for (tries=0; tries<WAIT_LIMIT; tries++)
            if (!(lw_inb(0x64)&2))break;
        if (tries==WAIT_LIMIT)return 0;
        lw_outb(0x60,byte);
        for (tries=0; tries<WAIT_LIMIT; tries++) {
            BYTE status=lw_inb(0x64);
            if (input_enabled && (status&0x21)==0x21) mouse_receive();
            if ((status&0x21)!=1)continue;
            BYTE reply=lw_inb(0x60);
            if (status&0xc0)continue;
            if (reply==0xfa)return 1;
            if (reply==0xfe)break;
            enqueue(reply);
        }
        if (tries==WAIT_LIMIT)return 0;
    }
    return 0;
}

static void set_leds(BYTE value)
{
    DWORD flags=lock();
    if (send_acknowledged(0xed))send_acknowledged(value);
    unlock(flags);
}

int resman_keyboard_init(void) // 初始化键盘 IRQ1
{
    static const LW_KBD_SOURCE source={read_scan,wait_scan,set_leds};
    DWORD flags=lock();
    if (!lw_abi_base[LW_SLOT_IO_KBD_BIND_SOURCE] || !lw_kbd_enable()) {
        unlock(flags);
        return -1;
    }
    head=tail=0;
    kb_irq_cnt=kb_dropped=kb_recovered=0;
    kb_last_sc=0;
    if (resman_isr_set_handler(0x21,kb_irq) || lw_kbd_bind_source(&source)) {
        unlock(flags);
        return -1;
    }
    keyboard_ready=1;
    pic_irq_set(1,1);
    unlock(flags);
    return 0;
}

/* A local console may take input from monitor, never from another host. */
int resman_input_claim(DWORD id) {
    DWORD flags=lock();
    int rc=keyboard_owner && keyboard_owner!=id ? RM_ERR_NOT_READY :
        (keyboard_owner==id ? RM_OK : resman_keyboard_set_owner(id));
    unlock(flags);
    return rc;
}

int resman_keyboard_set_owner(DWORD id) {
    DWORD flags=lock();
    int rc=RM_ERR_ARGUMENT;
    if (id>=TASK_MAX)goto done;
    DWORD stt=task[id].state;
    if (stt!=TASK_READY&&stt!=TASK_RUNNING&&stt!=TASK_WAITING)goto done;
    keyboard_owner=id;
    if (id==0 || head!=tail)task_wake_locked(id,TASK_WAIT_KEYBOARD);
    rc=RM_OK;
done:
    unlock(flags);
    return rc;
}

/* Explicit host detach, task exit and kill share an idempotent release. */
void resman_input_release(DWORD id)
{
    DWORD flags = lock();
    if (keyboard_owner == id) {
        /* Only the consumer is gone. Keep IRQ12 and PS/2 state alive. */
        mouse_tail=mouse_head;
        moved=0;
        keyboard_owner = 0;
        /* Drop keys intended for the old UI. Wake monitor even without data:
         * its boot wait is for ownership, not for a key to consume. */
        tail = head;
        task_wake_locked(0, TASK_WAIT_KEYBOARD);
    }
    unlock(flags);
}

void resman_keyboard_wait_monitor(void)
{
    DWORD flags = lock();
    if ((flags & 0x200) && current_task == &task[0]) {
        while (keyboard_owner != 0)
            task_block_locked(TASK_WAIT_KEYBOARD);
    }
    unlock(flags);
}


int resman_enable_input(void)
{
    DWORD flags=lock();
    if (input_enabled) { unlock(flags); return RM_OK; }
    DWORD width=lw_get_fb_w(), height=lw_get_fb_h();
    if (!width || !height || width>0x7fffffff || height>0x7fffffff) {
        unlock(flags);
        return RM_ERR_NOT_READY;
    }
    if (resman_isr_set_handler(0x2c,mouse_irq) || mouse_init() || mouse_enable_irq()) {
        mouse_shutdown();
        unlock(flags);
        return RM_ERR_NOT_READY;
    }
    max_x=(int)width-1; max_y=(int)height-1;
    position.x=(int)width/2; position.y=(int)height/2;
    mouse_head=mouse_tail=0;
    buttons=0; moved=0;
    input_enabled=1;
    pic_irq_set(12,1);
    unlock(flags);
    return RM_OK;
}

void resman_input_wait(void)
{
    DWORD flags=lock();
    if ((flags&0x200) && current_task) {
        while (current_task->id!=keyboard_owner ||
               (head==tail && mouse_head==mouse_tail && !moved))
            task_block_locked(TASK_WAIT_KEYBOARD);
    }
    unlock(flags);
}

int resman_getmpoll(void)
{
    DWORD flags=lock();
    int key=VK_NONE;
    if (current_task && current_task->id==keyboard_owner && session_input(current_task->id)) {
        if (mouse_head!=mouse_tail) {
            key=mouse_keys[mouse_tail];
            mouse_tail=(mouse_tail+1)&(QUEUE_SIZE-1);
        } else key=(int)lw_getp();
    }
    unlock(flags);
    return key;
}

int resman_getmpos(RM_MOUSE_POS *pos)
{
    DWORD flags=lock();
    int rc=RM_ERR_NOT_READY;
    if (!pos) rc=RM_ERR_ARGUMENT;
    else if (input_enabled && current_task && current_task->id==keyboard_owner && session_input(current_task->id)) {
        *pos=position;
        moved=0;
        rc=RM_OK;
    }
    unlock(flags);
    return rc;
}
