#include "default_volume.h"
#include "app.h"
#include "keys.h"
#include "lwip/tcp.h"
#include "bridge.h"

int network_poll(DWORD limit);

/* wolfCrypt allocation hooks. Keep secrets out of recycled blocks. */
static unsigned allocated;
static void wipe(void *p, unsigned n) {
    volatile BYTE *b = p;
    while (n--)
        *b++ = 0;
}
void *XMALLOC(unsigned n, void *heap, int type) {
    if (!n || n > 1024 * 1024 - allocated)
        return 0;
    DWORD *p = rm_alloc(n + 16, 0, 0);
    if (!p)
        return 0;
    allocated += n;
    *p = n;
    return p + 4;
}
void XFREE(void *buf, void *heap, int type) {
    if (!buf)
        return;
    DWORD *p = (DWORD *)buf - 4;
    allocated -= *p;
    wipe(buf, *p);
    rm_free(p);
}
void *XREALLOC(void *buf, unsigned n, void *heap, int type) {
    if (!buf)
        return XMALLOC(n, heap, type);
    void *p = XMALLOC(n, heap, type);
    if (p) {
        unsigned old = ((DWORD *)buf)[-4];
        memcpy(p, buf, n < old ? n : old);
        XFREE(buf, heap, type);
    }
    return p;
}
int ssh_seed(BYTE *out, unsigned n) {
    DWORD a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    if (!(c & (1u << 30)))
        return -1;
    while (n) {
        BYTE ok;
        for (int i = 0; i < 10; i++) {
            __asm__ volatile("rdrand %0; setc %1" : "=r"(a), "=qm"(ok)::"cc");
            if (ok)
                break;
        }
        if (!ok)
            return -1;
        unsigned k = n < 4 ? n : 4;
        memcpy(out, &a, k);
        out += k;
        n -= k;
    }
    return 0;
}

static struct tcp_pcb *peer;
static BYTE input[TCP_WND];
static unsigned used;
static int eof, active;
static DWORD started, last;
static void lost(void *arg, err_t e) { peer = 0; }
static err_t incoming(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t e) {
    if (!p) {
        eof = 1;
        return ERR_OK;
    }
    if (p->tot_len > sizeof(input) - used)
        return ERR_MEM;
    used += pbuf_copy_partial(p, input + used, p->tot_len, 0);
    pbuf_free(p);
    return ERR_OK;
}
static err_t connect_peer(void *arg, struct tcp_pcb *pcb, err_t e) {
    if (active || peer) {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    peer = pcb;
    eof = used = 0;
    started = last = rm_uptime_ms();
    tcp_recv(peer, incoming);
    tcp_err(peer, lost);
    return ERR_OK;
}
int wire_read(void *p, unsigned n) {
    if (!peer)
        return -1;
    if (!used)
        return eof ? -1 : 0;
    if (n > used)
        n = used;
    memcpy(p, input, n);
    used -= n;
    memmove(input, input + n, used);
    tcp_recved(peer, n);
    return n;
}
int wire_write(const void *p, unsigned n) {
    /* Drain TCP backpressure even for multi-packet exit-status/EOF/close.
     * network_poll never enters the SSH state machine recursively. */
    DWORD since = rm_uptime_ms();
    while (peer && rm_uptime_ms() - since < 10000) {
        unsigned chunk = tcp_sndbuf(peer);
        if (chunk > n)
            chunk = n;
        if (chunk) {
            err_t e = tcp_write(peer, p, chunk, TCP_WRITE_FLAG_COPY);
            if (!e) {
                tcp_output(peer);
                return chunk;
            }
            if (e != ERR_MEM)
                return -1;
        }
        if (!wire_wait())
            break;
    }
    return -1;
}
int wire_wait(void) {
    DWORD now = rm_uptime_ms();
    if (!peer || (active == 1 ? now - started > 15000 : now - last > 300000))
        return 0;
    return network_poll(100) >= 0 && peer;
}

static DWORD pos;
static BYTE output[512];
static unsigned pending;
static int flush(void) {
    unsigned n = pending;
    pending = 0;
    return channel_write(output, n);
}
static int key(void) {
    BYTE ch;
    if (flush() || !channel_read(&ch))
        return -1;
    last = rm_uptime_ms();
    if (ch == 4)
        return -1;
    if (ch == 127)
        return VK_BKSPACE;
    if (ch == '\r')
        return VK_ENTER;
    if (ch == 27) {
        if (!channel_read(&ch) || ch != '[' || !channel_read(&ch))
            return VK_ESC;
        if (ch == 'A')
            return VK_UP;
        if (ch == 'B')
            return VK_DOWN;
        return VK_ESC;
    }
    return ch;
}
static int put(BYTE ch, BYTE attr);
static DWORD cursor(void) { return pos; }
static int move(DWORD x, DWORD y) { return RM_ERR_ARGUMENT; }
static LW_TTY_CONSOLE tty = {key, put, cursor, move, 80, 25};
void terminal_size(unsigned x, unsigned y) {
    if (x && x <= 4096 && y && y <= 4096) {
        tty.cols = x;
        tty.rows = y;
    }
}
static int put(BYTE ch, BYTE attr) {
    if (pending + 2 > sizeof(output) && flush())
        return -1;
    if (ch == '\n') {
        output[pending++] = '\r';
        pos = 0;
    } else if (ch == '\r')
        pos = 0;
    else if (ch == '\b') {
        if (pos)
            pos--;
    } else
        pos = (pos + 1) % tty.cols;
    output[pending++] = ch;
    return 0;
}
int remote_shell(void) {
    active = 2;
    pending = pos = 0;
    PRM_IMAGE image;
    DWORD slot;
    PBLKDEV device = lw_default_device(&slot);
    int rc = lw_app_load_partition(device, slot, "/RCCP.EXE", &image);
    if (rc)
        return rc;
    LW_ENV env = {.version = LW_ENV_VERSION,
                  .size = sizeof(env),
                  .abi = lw_abi_base,
                  .rm = rm_base,
                  .vi = {.size = sizeof(LW_VI), .mode = LW_VI_TTY, .tty_handle = 0, .tty = &tty}};
    int status = 0;
    rc = rm_image_run(image, &env, &status);
    rm_image_unload(image);
    flush();
    return rc ? rc : status;
}
void ssh_step(void) {
    if (!peer)
        return;
    active = 1;
    terminal_size(80, 25);
    ssh_session();
    if (peer) {
        if (used)
            tcp_recved(peer, used);
        tcp_recv(peer, NULL);
        tcp_err(peer, NULL);
        if (tcp_close(peer) != ERR_OK)
            tcp_abort(peer);
        peer = NULL;
    }
    wipe(input, sizeof(input));
    wipe(output, sizeof(output));
    active = 0;
}
static int load(PCSTR path, BYTE *buf, unsigned cap) {
    FS_VOLUME v;
    FS_FILE f = {0};
    DWORD n;
    if (lw_mount_default(&v) || fs_file_open(&v, path, &f))
        return -1;
    int rc = fs_file_read(&f, buf, cap, &n);
    fs_file_close(&f);
    return rc || n >= cap ? -1 : (int)n;
}
int ssh_start(void) {
    BYTE host[512], admin[52];
    if (ssh_seed(host, 32) || load("/SSH/ADMIN.PUB", admin, sizeof(admin)) != 51)
        return -1;
    int n = load("/SSH/HOST.KEY", host, sizeof(host));
    int rc = n <= 0 ? -1 : ssh_setup(host, n, admin);
    wipe(host, sizeof(host));
    if (rc)
        return rc;
    struct tcp_pcb *pcb = tcp_new();
    if (!pcb)
        return -1;
    if (tcp_bind(pcb, IP_ADDR_ANY, 2222)) {
        tcp_abort(pcb);
        return -1;
    }
    struct tcp_pcb *listener = tcp_listen(pcb);
    if (!listener) {
        tcp_abort(pcb);
        return -1;
    }
    tcp_accept(listener, connect_peer);
    return 0;
}
