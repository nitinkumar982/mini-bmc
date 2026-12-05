#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "minibmc/ipmi.h"
#include "minibmc/log.h"

struct ipmi_server {
    pthread_t thread;
    atomic_bool stop;
    int listen_fd;
    bmc_state_t *st;
    char path[sizeof(((struct sockaddr_un *)0)->sun_path)];
};

static int read_full(int fd, void *buf, size_t n) {
    uint8_t *p = buf;
    while (n) {
        ssize_t r = recv(fd, p, n, 0);
        if (r > 0) {
            p += r;
            n -= (size_t)r;
        } else if (r < 0 && errno == EINTR) {
            continue;
        } else {
            return -1; /* EOF, timeout or error */
        }
    }
    return 0;
}

static int write_full(int fd, const void *buf, size_t n) {
    const uint8_t *p = buf;
    while (n) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w > 0) {
            p += w;
            n -= (size_t)w;
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else {
            return -1;
        }
    }
    return 0;
}

static void serve_client(struct ipmi_server *s, int fd) {
    struct timeval tv = {.tv_sec = 2};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    for (;;) {
        ipmi_msg_t req, rsp;
        uint8_t hdr[3];
        if (read_full(fd, hdr, 3)) return;
        memset(&req, 0, sizeof(req));
        req.netfn = hdr[0];
        req.cmd = hdr[1];
        req.len = hdr[2];
        if (req.len && read_full(fd, req.data, req.len)) return;

        ipmi_handle(s->st, &req, &rsp);

        uint8_t out[4 + IPMI_MAX_DATA];
        out[0] = rsp.netfn;
        out[1] = rsp.cmd;
        out[2] = rsp.cc;
        out[3] = rsp.len;
        memcpy(&out[4], rsp.data, rsp.len);
        if (write_full(fd, out, 4u + rsp.len)) return;
    }
}

static void *server_main(void *arg) {
    struct ipmi_server *s = arg;
    while (!atomic_load(&s->stop)) {
        struct pollfd pfd = {.fd = s->listen_fd, .events = POLLIN};
        int pr = poll(&pfd, 1, 200);
        if (pr <= 0) continue;
        int fd = accept(s->listen_fd, NULL, NULL);
        if (fd < 0) continue;
        serve_client(s, fd);
        close(fd);
    }
    return NULL;
}

ipmi_server_t *ipmi_server_start(bmc_state_t *st, const char *sock_path) {
    struct ipmi_server *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    if (strlen(sock_path) >= sizeof(s->path)) {
        BMC_LOG("IPMI socket path too long");
        free(s);
        return NULL;
    }
    strcpy(s->path, sock_path);
    s->st = st;
    atomic_init(&s->stop, false);

    s->listen_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s->listen_fd < 0) {
        free(s);
        return NULL;
    }
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    strcpy(addr.sun_path, s->path);
    unlink(s->path); /* remove a stale socket from a previous run */
    if (bind(s->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(s->listen_fd, 8) < 0) {
        BMC_LOG("IPMI socket %s: %s", s->path, strerror(errno));
        close(s->listen_fd);
        free(s);
        return NULL;
    }
    chmod(s->path, 0660);
    if (pthread_create(&s->thread, NULL, server_main, s) != 0) {
        close(s->listen_fd);
        unlink(s->path);
        free(s);
        return NULL;
    }
    BMC_LOG("IPMI server listening on %s", s->path);
    return s;
}

void ipmi_server_stop(ipmi_server_t *s) {
    if (!s) return;
    atomic_store(&s->stop, true);
    pthread_join(s->thread, NULL);
    close(s->listen_fd);
    unlink(s->path);
    free(s);
}
