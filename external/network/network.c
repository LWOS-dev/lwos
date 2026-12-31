#include "net.h"
#include "abi.h"
#include "lwip/init.h"
#include "lwip/timeouts.h"
#include "lwip/etharp.h"
#include "lwip/udp.h"
#include "lwip/tcp.h"
#include "netif/ethernet.h"

int read_config(ip4_addr_t *, ip4_addr_t *, ip4_addr_t *, int *);
int ftp_start(void);
void ftp_step(void);
PVOID *rm_base, *lw_abi_base;
static struct netif nic;
static BYTE mac[6], rx[LW_NET_FRAME_MAX], tx[LW_NET_FRAME_MAX];
volatile DWORD received, sent, dropped, timer_wakes;

static err_t transmit(struct netif *dev, struct pbuf *p) {
    if (p->tot_len > sizeof(tx) || pbuf_copy_partial(p, tx, p->tot_len, 0) != p->tot_len)
        return ERR_BUF;
    if (rm_net_send(tx, p->tot_len)) {
        dropped++;
        return ERR_IF;
    }
    sent++;
    return ERR_OK;
}
static err_t setup(struct netif *dev) {
    dev->name[0] = 'e';
    dev->name[1] = 'n';
    dev->hwaddr_len = 6;
    memcpy(dev->hwaddr, mac, 6);
    dev->mtu = 1500;
    dev->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    dev->linkoutput = transmit;
    dev->output = etharp_output;
    return ERR_OK;
}
static void datagram(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *src,
                     u16_t port) {
    if (ip4_addr_cmp(ip_current_dest_addr(), netif_ip4_addr(&nic)) &&
        !ip4_addr_isbroadcast(src, &nic) && !ip4_addr_ismulticast(src) && port)
        udp_sendto(pcb, p, src, port);
    pbuf_free(p);
}

/* Return ERR_MEM without consuming data when the peer stops reading.
 * lwIP retains the receive chain and retries after ACKs or timer ticks. */
static err_t echo(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t error) {
    if (!p) {
        if (tcp_close(pcb) == ERR_OK)
            return ERR_OK;
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    static BYTE buf[TCP_WND];
    u16_t n = p->tot_len;
    if (n > sizeof(buf) || n > tcp_sndbuf(pcb))
        return ERR_MEM;
    pbuf_copy_partial(p, buf, n, 0);
    if (tcp_write(pcb, buf, n, TCP_WRITE_FLAG_COPY) != ERR_OK)
        return ERR_MEM;
    tcp_recved(pcb, n);
    pbuf_free(p);
    tcp_output(pcb);
    return ERR_OK;
}
static err_t idle(void *arg, struct tcp_pcb *pcb) {
    tcp_abort(pcb);
    return ERR_ABRT;
}
static err_t accept_echo(void *arg, struct tcp_pcb *pcb, err_t err) {
    if (!pcb || err)
        return ERR_VAL;
    tcp_recv(pcb, echo);
    tcp_poll(pcb, idle, 20); /* 10s with no received TCP traffic */
    return ERR_OK;
}
static int listen_echo(void) {
    struct udp_pcb *udp = udp_new();
    if (!udp || udp_bind(udp, IP_ADDR_ANY, 8080))
        return RM_ERR_MEMORY;
    udp_recv(udp, datagram, 0);
    struct tcp_pcb *tcp = tcp_new();
    if (!tcp || tcp_bind(tcp, IP_ADDR_ANY, 8080))
        return RM_ERR_MEMORY;
    tcp = tcp_listen(tcp);
    if (!tcp)
        return RM_ERR_MEMORY;
    tcp_accept(tcp, accept_echo);
    return RM_OK;
}

#ifdef LW_SSH
int ssh_start(void);
void ssh_step(void);
#endif

/* The remote console pumps this same loop while waiting for channel I/O. */
int network_poll(DWORD limit) {
    sys_check_timeouts();
    ftp_step();
    DWORD delay = sys_timeouts_sleeptime();
    if (!delay)
        return 0;
    int n = rm_net_recv(rx, sizeof(rx), delay > limit ? limit : delay);
    if (n < 0)
        return n;
    if (!n) {
        timer_wakes++;
        return 0;
    }
    received++;
    if (n < 14 || (memcmp(rx, mac, 6) && memcmp(rx, "\xff\xff\xff\xff\xff\xff", 6))) {
        dropped++;
        return 0;
    }
    struct pbuf *p = pbuf_alloc(PBUF_RAW, n, PBUF_POOL);
    if (!p) {
        dropped++;
        return 0;
    }
    if (pbuf_take(p, rx, n) || nic.input(p, &nic)) {
        pbuf_free(p);
        dropped++;
    }
    return 0;
}

int lwp_main(PCLW_ENV env) {
    rm_base = env->rm;
    lw_abi_base = env->abi;
    if (!rm_version || rm_version() < 5)
        return RM_ERR_ABI;
    ip4_addr_t ip, mask, gw;
    int ftp = 0;
    int rc = read_config(&ip, &mask, &gw, &ftp);
    if (rc)
        return rc;
    rc = rm_net_open(mac);
    if (rc)
        return rc;
    lwip_init();
    if (!netif_add(&nic, &ip, &mask, &gw, 0, setup, ethernet_input)) {
        rc = RM_ERR_NOT_READY;
        goto done;
    }
    netif_set_default(&nic);
    netif_set_link_up(&nic);
    netif_set_up(&nic);
    rc = ftp == 2 ? 0 : listen_echo();
    if (rc)
        goto done;
    if (ftp & 1)
        rc = ftp_start();
    if (rc)
        goto done;
#ifdef LW_SSH
    if ((ftp & 2) && ssh_start() && !(ftp & 1)) {
        rc = RM_ERR_NOT_READY;
        goto done;
    }
#endif
    rc = rm_service_ready();
    if (rc)
        goto done;
    for (;;) {
        rc = network_poll(60000);
        if (rc < 0)
            break;
#ifdef LW_SSH
        ssh_step();
#endif
    }
done:
    rm_net_close();
    return rc;
}
