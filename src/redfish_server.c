#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "minibmc/log.h"
#include "minibmc/redfish.h"

struct redfish_server {
    pthread_t thread;
    atomic_bool stop;
    atomic_int active; /* in-flight connection threads */
    int listen_fd;
    bmc_state_t *st;
};

struct conn {
    struct redfish_server *srv;
    int fd;
};

static const char *reason(int status) {
    switch (status) {
    case 200: return "OK";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 400: return "Bad Request";
    default: return "Error";
    }
}

static void send_all(int fd, const char *p, size_t n) {
    while (n) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w > 0) {
            p += w;
            n -= (size_t)w;
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else {
            return;
        }
    }
}

static void *conn_main(void *arg) {
    struct conn *c = arg;
    struct timeval tv = {.tv_sec = 2};
    setsockopt(c->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    char req[4096];
    size_t got = 0;
    while (got < sizeof(req) - 1) { /* read until end of headers */
        ssize_t r = recv(c->fd, req + got, sizeof(req) - 1 - got, 0);
        if (r <= 0) break;
        got += (size_t)r;
        req[got] = '\0';
        if (strstr(req, "\r\n\r\n")) break;
    }
    req[got] = '\0';

    char method[8], path[256], body[16384];
    int status;
    size_t len;
    if (got == 0 || sscanf(req, "%7s %255s", method, path) != 2) {
        status = 400;
        len = (size_t)snprintf(body, sizeof(body),
                               "{\"error\":{\"code\":\"Base.1.0.MalformedJSON\",\"message\":\"Bad request\"}}");
    } else {
        len = redfish_route(c->srv->st, method, path, body, sizeof(body), &status);
    }

    char hdr[256];
    int hl = snprintf(hdr, sizeof(hdr),
                      "HTTP/1.1 %d %s\r\nContent-Type: application/json; charset=utf-8\r\n"
                      "OData-Version: 4.0\r\nContent-Length: %zu\r\n%sConnection: close\r\n\r\n",
                      status, reason(status), len, status == 405 ? "Allow: GET\r\n" : "");
    send_all(c->fd, hdr, (size_t)hl);
    send_all(c->fd, body, len);

    close(c->fd);
    atomic_fetch_sub(&c->srv->active, 1);
    free(c);
    return NULL;
}

static void *accept_main(void *arg) {
    struct redfish_server *s = arg;
    while (!atomic_load(&s->stop)) {
        struct pollfd pfd = {.fd = s->listen_fd, .events = POLLIN};
        if (poll(&pfd, 1, 200) <= 0) continue;
        int fd = accept(s->listen_fd, NULL, NULL);
        if (fd < 0) continue;
        struct conn *c = malloc(sizeof(*c));
        if (!c) {
            close(fd);
            continue;
        }
        c->srv = s;
        c->fd = fd;
        atomic_fetch_add(&s->active, 1);
        pthread_t t;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&t, &attr, conn_main, c) != 0) {
            atomic_fetch_sub(&s->active, 1);
            close(fd);
            free(c);
        }
        pthread_attr_destroy(&attr);
    }
    return NULL;
}

redfish_server_t *redfish_server_start(bmc_state_t *st, const char *bind_addr, uint16_t port) {
    struct redfish_server *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->st = st;
    atomic_init(&s->stop, false);
    atomic_init(&s->active, 0);

    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (inet_pton(AF_INET, bind_addr, &addr.sin_addr) != 1) {
        BMC_LOG("invalid bind address: %s", bind_addr);
        free(s);
        return NULL;
    }
    s->listen_fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s->listen_fd < 0) {
        free(s);
        return NULL;
    }
    int one = 1;
    setsockopt(s->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (bind(s->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(s->listen_fd, 16) < 0) {
        BMC_LOG("Redfish bind %s:%u: %s", bind_addr, port, strerror(errno));
        close(s->listen_fd);
        free(s);
        return NULL;
    }
    if (pthread_create(&s->thread, NULL, accept_main, s) != 0) {
        close(s->listen_fd);
        free(s);
        return NULL;
    }
    BMC_LOG("Redfish API listening on http://%s:%u/redfish/v1/", bind_addr, port);
    return s;
}

void redfish_server_stop(redfish_server_t *s) {
    if (!s) return;
    atomic_store(&s->stop, true);
    pthread_join(s->thread, NULL);
    close(s->listen_fd);
    while (atomic_load(&s->active) > 0) usleep(10000); /* let in-flight requests finish */
    free(s);
}
