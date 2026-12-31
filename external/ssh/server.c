#include <wolfssh/ssh.h>
#include <wolfssh/error.h>
#include <string.h>
#include "bridge.h"

static WOLFSSH_CTX *server;
static WOLFSSH *session;
static unsigned char admin_key[51];
static unsigned attempts;

static int auth_types(WOLFSSH *s, void *ctx) { return WOLFSSH_USERAUTH_PUBLICKEY; }
static int auth(byte type, WS_UserAuthData *a, void *ctx) {
    if (++attempts <= 6 && type == WOLFSSH_USERAUTH_PUBLICKEY && a->usernameSz == 5 &&
        !memcmp(a->username, "admin", 5) && a->sf.publicKey.publicKeySz == sizeof(admin_key) &&
        !memcmp(a->sf.publicKey.publicKey, admin_key, sizeof(admin_key)))
        return WOLFSSH_USERAUTH_SUCCESS;
    return WOLFSSH_USERAUTH_FAILURE;
}
static int receive(WOLFSSH *s, void *p, word32 n, void *ctx) {
    int r = wire_read(p, n);
    return r > 0 ? r : r < 0 ? WS_CBIO_ERR_CONN_CLOSE : WS_CBIO_ERR_WANT_READ;
}
static int send_bytes(WOLFSSH *s, void *p, word32 n, void *ctx) {
    int r = wire_write(p, n);
    return r > 0 ? r : r < 0 ? WS_CBIO_ERR_CONN_RST : WS_CBIO_ERR_WANT_WRITE;
}
static int resize(WOLFSSH *s, word32 x, word32 y, word32 w, word32 h, void *ctx) {
    terminal_size(x, y);
    return 0;
}
int ssh_setup(unsigned char *host, unsigned len, unsigned char *admin) {
    if (wolfSSH_Init() != WS_SUCCESS)
        return -1;
    server = wolfSSH_CTX_new(WOLFSSH_ENDPOINT_SERVER, NULL);
    if (!server)
        return -1;
    wolfSSH_SetIORecv(server, receive);
    wolfSSH_SetIOSend(server, send_bytes);
    wolfSSH_SetUserAuth(server, auth);
    wolfSSH_SetUserAuthTypes(server, auth_types);
    memcpy(admin_key, admin, sizeof(admin_key));
    return wolfSSH_CTX_UsePrivateKey_buffer(server, host, len, WOLFSSH_FORMAT_ASN1);
}
static int retry(int r) {
    if (r == WS_FATAL_ERROR)
        r = wolfSSH_get_error(session);
    return (r == WS_WANT_READ || r == WS_WANT_WRITE || r == WS_REKEYING) && wire_wait();
}
static int finish_rekey(void);
int channel_read(unsigned char *p) {
    int r;
    do {
        if (finish_rekey())
            return 0;
        r = wolfSSH_stream_read(session, p, 1);
    } while (r < 0 && retry(r));
    return r == 1;
}
/* The stream API pauses during key exchange. Drive it via the worker. */
static int finish_rekey(void) {
    while (wolfSSH_RekeyPending(session)) {
        int r = wolfSSH_worker(session, NULL);
        if (r != WS_SUCCESS && r != WS_CHAN_RXD && !retry(r))
            return -1;
    }
    return 0;
}
int channel_write(const void *p, unsigned n) {
    const byte *b = p;
    while (n) {
        if (finish_rekey())
            return -1;
        int r = wolfSSH_stream_send(session, (byte *)b, n);
        if (r > 0) {
            b += r;
            n -= r;
        } else if (!retry(r))
            return -1;
    }
    return 0;
}
void ssh_session(void) {
    attempts = 0;
    session = wolfSSH_new(server);
    if (!session)
        return;
    wolfSSH_SetTerminalResizeCb(session, resize);
    int r;
    do {
        r = wolfSSH_accept(session);
    } while (r != WS_SUCCESS && retry(r));
    if (r == WS_SUCCESS) {
        int kind = wolfSSH_GetSessionType(session), status = 126;
        if (kind == WOLFSSH_SESSION_SHELL)
            status = remote_shell();
        else if (kind == WOLFSSH_SESSION_EXEC && wolfSSH_GetSessionCommandSz(session) == 12 &&
                 !memcmp(wolfSSH_GetSessionCommand(session), "lwos-version", 12))
            status = channel_write("LWOS D1\n", 8);
        if (!finish_rekey())
            wolfSSH_stream_exit(session, status);
    }
    wolfSSH_free(session);
    session = NULL;
}
char *strncat(char *dst, const char *src, size_t n) {
    char *p = dst + strlen(dst);
    while (n-- && *src)
        *p++ = *src++;
    *p = 0;
    return dst;
}
