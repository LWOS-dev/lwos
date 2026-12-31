/* One passive FTP control session on the isolated Connection image.
 * Only a flat /SHARE is exported. No rename/delete, active mode or overwrite. */
#include "default_volume.h"
#include "resman.h"
#include "lwip/tcp.h"
#include "lwip/sys.h"

enum { NONE, LIST, NAMES, GET, PUT };
static struct tcp_pcb *control, *data, *passive;
static FS_VOLUME volume;
static FS_FILE input;
static FS_REPLACE output;
static DWORD root, dir, index, visited, progress;
static int login, operation, used, invalid, closing, eof;
static char command[128], pending[2048];
static u16_t length;
static unsigned next_port;

static void reply(const char *line) {
    if (!control || closing)
        return;
    if (tcp_write(control, line, strlen(line), TCP_WRITE_FLAG_COPY))
        closing = 1;
    else
        tcp_output(control);
}

static void drop(struct tcp_pcb **ref, int reset) {
    struct tcp_pcb *pcb = *ref;
    *ref = 0;
    if (!pcb)
        return;
    tcp_err(pcb, 0);
    tcp_recv(pcb, 0);
    if (reset || tcp_close(pcb))
        tcp_abort(pcb);
}
static void end_passive(void) {
    if (passive) {
        tcp_close(passive);
        passive = 0;
    }
}
static void finish(int rc) {
    int op = operation;
    end_passive();
    drop(&data, rc != 0);
    if (input.opened)
        fs_file_close(&input);
    if (output.file.opened)
        rc = fs_replace_finish(&output, rc);
    operation = NONE;
    length = 0;
    if (op)
        reply(rc ? "426 Transfer cancelled\r\n" : "226 Transfer complete\r\n");
}
static void logout(void) {
    drop(&control, 0);
    finish(FS_ERR_IO);
    login = used = invalid = closing = 0;
}
static void control_error(void *arg, err_t err) {
    control = 0;
    logout();
}
static void data_error(void *arg, err_t err) {
    data = 0;
    finish(FS_ERR_IO);
}

static err_t receive_data(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
    if (!p) {
        if (operation == PUT)
            finish(0);
        else if (operation == NONE)
            drop(&data, 0);
        return ERR_OK;
    }
    int rc = operation == PUT ? 0 : FS_ERR_ARGUMENT;
    for (struct pbuf *q = p; q && !rc; q = q->next) {
        DWORD n;
        rc = fs_file_write(&output.file, q->payload, q->len, &n);
        if (!rc && n != q->len)
            rc = FS_ERR_IO;
    }
    if (!rc)
        tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    if (rc) {
        finish(rc);
        return ERR_ABRT;
    }
    progress = sys_now();
    return ERR_OK;
}
static err_t accept_data(void *arg, struct tcp_pcb *pcb, err_t err) {
    if (!pcb || err)
        return ERR_VAL;
    if (!control || !passive || pcb->local_port != passive->local_port || data ||
        !ip_addr_cmp(&pcb->remote_ip, &control->remote_ip)) {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    data = pcb;
    tcp_recv(pcb, receive_data);
    tcp_err(pcb, data_error);
    progress = sys_now();
    return ERR_OK;
}
static struct tcp_pcb *listener(u16_t port, tcp_accept_fn accept) {
    struct tcp_pcb *pcb = tcp_new();
    if (!pcb)
        return 0;
    ip_set_option(pcb, SOF_REUSEADDR);
    if (tcp_bind(pcb, IP_ADDR_ANY, port)) {
        tcp_close(pcb);
        return 0;
    }
    struct tcp_pcb *ls = tcp_listen(pcb);
    if (!ls) {
        tcp_close(pcb);
        return 0;
    }
    tcp_accept(ls, accept);
    return ls;
}
static char *number(char *s, DWORD n) {
    if (n >= 10)
        s = number(s, n / 10);
    *s++ = '0' + n % 10;
    *s = 0;
    return s;
}
static void open_port(int extended) {
    finish(FS_ERR_IO);
    unsigned port = 50000 + (next_port++ % 4);
    passive = listener(port, accept_data);
    if (!passive) {
        reply("425 No port\r\n");
        return;
    }
    char text[80];
    if (extended) {
        strcpy(text, "229 Entering Extended Passive Mode (|||");
        number(text + strlen(text), port);
        strcat(text, "|)\r\n");
    } else {
        strcpy(text, "227 Entering Passive Mode (");
        char *end = text + strlen(text);
        const BYTE *addr = (const BYTE *)&control->local_ip.addr;
        for (int i = 0; i < 4; i++) {
            end = number(end, addr[i]);
            *end++ = ',';
        }
        end = number(end, port / 256);
        *end++ = ',';
        number(end, port % 256);
        strcat(text, ")\r\n");
    }
    reply(text);
}

/* Single-component ASCII 8.3 names only, including when listing. */
static int safe_name(PCSTR name) {
    unsigned count = 0, dot = 0;
    for (; *name; name++) {
        char c = to_upper(*name);
        if (c == '.' && count && !dot) {
            dot = 1;
            count = 0;
            continue;
        }
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
        if (++count > (dot ? 3u : 8u))
            return 0;
    }
    return count != 0;
}
static void begin(int op, char *name) {
    if (!data && !passive) {
        reply("425 Open passive data connection first\r\n");
        return;
    }
    int rc = 0;
    if (op == GET || op == PUT) {
        char path[24] = "/SHARE/";
        if (!safe_name(name))
            rc = FS_ERR_ARGUMENT;
        else {
            strcat(path, name);
            if (op == GET)
                rc = fs_file_open(&volume, path, &input);
            else {
                SFT_T entry;
                if (!fs_lookup(&volume, path, &entry))
                    rc = FS_ERR_EXISTS;
                else
                    rc = fs_replace_begin(&volume, path, &output);
                if (!rc && output.target.lba)
                    rc = FS_ERR_EXISTS;
            }
        }
    } else {
        if (*name && strcmp(name, "/") && strcmp(name, "."))
            rc = FS_ERR_ARGUMENT;
        dir = root;
        index = visited = 0;
    }
    if (rc) {
        finish(rc);
        reply("550 File unavailable\r\n");
        return;
    }
    eof = 0;
    operation = op;
    reply("150 Opening data connection\r\n");
}
static void execute(void) {
    command[used] = 0;
    char *arg = command;
    while (*arg && *arg != ' ') {
        *arg = to_upper(*arg);
        arg++;
    }
    if (*arg)
        *arg++ = 0;
    if (invalid) {
        reply("500 Invalid command\r\n");
        return;
    }
    if (!strcmp(command, "QUIT")) {
        reply("221 Goodbye\r\n");
        closing = 1;
        return;
    }
    if (!strcmp(command, "ABOR")) {
        finish(FS_ERR_IO);
        reply("226 Aborted\r\n");
        return;
    }
    if (operation) {
        reply("450 Transfer busy\r\n");
        return;
    }
    if (!strcmp(command, "USER")) {
        login = !strcmp(arg, "anonymous") || !strcmp(arg, "ftp");
        reply(login ? "331 Send password\r\n" : "530 Anonymous only\r\n");
    } else if (!strcmp(command, "PASS") && login == 1) {
        login = 2;
        reply("230 Logged in\r\n");
    } else if (login != 2)
        reply("530 Login required\r\n");
    else if (!strcmp(command, "SYST"))
        reply("215 UNIX Type: L8\r\n");
    else if (!strcmp(command, "PWD"))
        reply("257 \"/\"\r\n");
    else if (!strcmp(command, "NOOP") ||
             (!strcmp(command, "TYPE") && (!strcmp(arg, "I") || !strcmp(arg, "A"))))
        reply("200 OK\r\n");
    else if (!strcmp(command, "EPSV"))
        open_port(1);
    else if (!strcmp(command, "PASV"))
        open_port(0);
    else if (!strcmp(command, "LIST"))
        begin(LIST, arg);
    else if (!strcmp(command, "NLST"))
        begin(NAMES, arg);
    else if (!strcmp(command, "RETR"))
        begin(GET, arg);
    else if (!strcmp(command, "STOR"))
        begin(PUT, arg);
    else
        reply("502 Unsupported\r\n");
}
static err_t receive_control(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
    if (!p) {
        closing = 1;
        return ERR_OK;
    }
    progress = sys_now();
    for (struct pbuf *q = p; q && !closing; q = q->next) {
        for (unsigned i = 0; i < q->len && !closing; i++) {
            BYTE c = ((PBYTE)q->payload)[i];
            if (c == '\n') {
                if (used && command[used - 1] == '\r')
                    used--;
                execute();
                used = invalid = 0;
            } else if (used >= (int)sizeof(command) - 1 || (c < 32 && c != '\r') || c > 126)
                invalid = 1;
            else
                command[used++] = c;
        }
    }
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}
static err_t accept_control(void *arg, struct tcp_pcb *pcb, err_t err) {
    if (!pcb || err)
        return ERR_VAL;
    if (control) {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    control = pcb;
    progress = sys_now();
    tcp_recv(pcb, receive_control);
    tcp_err(pcb, control_error);
    reply("220 LWOS test FTP\r\n");
    return ERR_OK;
}

static int fill(void) {
    if (operation == GET) {
        DWORD n;
        int rc = fs_file_read(&input, pending, sizeof(pending), &n);
        if (rc)
            return rc;
        length = n;
        return 0;
    }
    DWORD per = volume.sectors_per_cluster * 16;
    while (visited < volume.cluster_count) {
        if (index == per) {
            int next = next_cluster(&volume, dir, &dir);
            if (next <= 0)
                return next;
            visited++;
            index = 0;
        }
        SFT_T e;
        int rc = fat_read_fte(&volume, dir, index++, &e);
        if (rc <= 0)
            return rc;
        if (rc != FS_ENTRY_VALID || (e.attr & 0x18))
            continue;
        char name[256];
        rc = fs_display_name(&volume, root, visited * per + index - 1, &e, name);
        if (rc)
            return rc;
        if (!safe_name(name))
            continue;
        pending[0] = 0;
        if (operation == LIST) {
            strcpy(pending, "-rw-r--r-- 1 ftp ftp ");
            number(pending + strlen(pending), e.length);
            strcat(pending, " Jan 01  1980 ");
        }
        strcat(pending, name);
        strcat(pending, "\r\n");
        length = strlen(pending);
        return 0;
    }
    return FS_ERR_FORMAT;
}

/* A bounded amount of file I/O per network loop; retry on send pressure. */
void ftp_step(void) {
    if (!control)
        return;
    if (closing || sys_now() - progress > 30000) {
        logout();
        return;
    }
    if (data)
        end_passive();
    if (!data || !operation || operation == PUT)
        return;
    for (int i = 0; i < 4 && tcp_sndbuf(data) >= sizeof(pending); i++) {
        int rc = length || eof ? 0 : fill();
        if (rc) {
            finish(rc);
            return;
        }
        if (!length) {
            eof = 1;
            if (tcp_sndbuf(data) == TCP_SND_BUF) {
                finish(0);
                return;
            }
            break;
        }
        if (tcp_write(data, pending, length, TCP_WRITE_FLAG_COPY))
            break;
        length = 0;
        progress = sys_now();
    }
    tcp_output(data);
}
int ftp_start(void) {
    SFT_T dirent;
    int rc = lw_mount_default(&volume);
    if (rc)
        return rc;
    rc = fs_lookup(&volume, "/SHARE", &dirent);
    if (rc || !(dirent.attr & 0x10))
        return FS_ERR_FORMAT;
    root = dirent.cluster;
    return listener(2121, accept_control) ? RM_OK : RM_ERR_MEMORY;
}
