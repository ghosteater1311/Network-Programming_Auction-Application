/* net.c - sockets and the epoll loop.
 *
 * One thread, level-triggered epoll, non-blocking sockets. Per client there is
 * an input buffer (bytes of a frame still being received) and an output buffer
 * (bytes not yet accepted by the kernel). EPOLLOUT is only armed while the
 * output buffer is not empty.
 *
 * Closing a client is split in two: client_close() closes the socket, runs the
 * hooks and marks the struct "closing"; the memory is freed by reap_closed()
 * at the end of the loop turn, so code that still holds the pointer while
 * handling the current batch of events never touches freed memory.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include "frame.h"
#include "internal.h"

#define IN_MAX   (FRAME_HDR + FRAME_MAX_PAYLOAD + READ_CHUNK)   /* a partial frame plus one chunk */
#define OUT_MAX  (OUT_HIGH_WATER + FRAME_HDR + FRAME_MAX_PAYLOAD) /* a whole frame always fits below the mark */
#define ACCEPT_BATCH 64

const core_hooks_t *g_hooks;

static int g_ep = -1, g_lfd = -1, g_sfd = -1, g_spare = -1;
static int g_running;
static char tag_listen, tag_signal;          /* only their addresses matter */

static client_t *g_head;                     /* all allocated clients, open and closing */
static int       g_nopen;
static uint64_t  g_next_id = 1;
static client_t *g_grave;                    /* closed, waiting to be freed */
static client_t *g_dirty;                    /* have output to flush */

static uint8_t g_scratch[FRAME_MAX_PAYLOAD + 1];   /* parse copy: proto_parse writes payload[plen] */

const char *close_reason_str(close_reason r)
{
    switch (r) {
    case CLOSE_PEER:           return "peer_closed";
    case CLOSE_ERROR:          return "socket_error";
    case CLOSE_PROTOCOL:       return "protocol_error";
    case CLOSE_HEARTBEAT:      return "heartbeat_timeout";
    case CLOSE_LOGIN_DEADLINE: return "login_deadline";
    case CLOSE_SLOW:           return "slow_consumer";
    case CLOSE_SHUTDOWN:       return "shutdown";
    case CLOSE_REQUESTED:      return "requested";
    }
    return "unknown";
}

/* ---- client registry ---------------------------------------------------- */

client_t *client_by_id(uint64_t id)
{
    for (client_t *c = g_head; c; c = c->next)
        if (c->id == id && !c->closing)
            return c;
    return NULL;
}

client_t *client_by_user(int64_t user_id)
{
    if (user_id == 0)
        return NULL;
    for (client_t *c = g_head; c; c = c->next)
        if (c->user_id == user_id && !c->closing)
            return c;
    return NULL;
}

int client_count(void) { return g_nopen; }

void clients_foreach(void (*fn)(client_t *c, void *arg), void *arg)
{
    for (client_t *c = g_head; c; c = c->next)     /* closing clients stay linked until reaped, so */
        if (!c->closing)                           /* closing one from inside fn is safe */
            fn(c, arg);
}

void client_set_room(client_t *c, int64_t room_id)
{
    c->room_id = room_id < 0 ? 0 : room_id;
}

/* ---- output ------------------------------------------------------------- */

static void mark_dirty(client_t *c)
{
    if (c->dirty)
        return;
    c->dirty = 1;
    c->dirty_next = g_dirty;
    g_dirty = c;
}

int client_queue(client_t *c, const void *data, size_t n)
{
    if (c->closing)
        return -1;
    if (n == 0)
        return 0;
    if (buf_append(&c->out, data, n) < 0) {
        LOG_W("out_overflow", "cid=%llu peer=%s queued=%zu", (unsigned long long)c->id, c->peer, c->out.len);
        client_close(c, CLOSE_SLOW);
        return -1;
    }
    mark_dirty(c);
    if (c->out.len > OUT_HIGH_WATER) {
        client_close(c, CLOSE_SLOW);
        return -1;
    }
    return 0;
}

static void set_epollout(client_t *c, int on)
{
    if (c->epollout_armed == on)
        return;
    struct epoll_event ev = { .events = EPOLLIN | (on ? EPOLLOUT : 0u), .data.ptr = c };
    if (epoll_ctl(g_ep, EPOLL_CTL_MOD, c->fd, &ev) < 0) {
        LOG_E("epoll_mod_failed", "cid=%llu errno=%d", (unsigned long long)c->id, errno);
        client_close(c, CLOSE_ERROR);
        return;
    }
    c->epollout_armed = on;
}

/* Push as much as the kernel takes. Returns 0, or -1 if the client got closed. */
static int flush_client(client_t *c)
{
    while (c->out.len > 0) {
        ssize_t n = send(c->fd, buf_data(&c->out), c->out.len, MSG_NOSIGNAL);
        if (n > 0) {
            buf_consume(&c->out, (size_t)n);
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            break;
        client_close(c, n < 0 && (errno == EPIPE || errno == ECONNRESET) ? CLOSE_PEER : CLOSE_ERROR);
        return -1;
    }
    set_epollout(c, c->out.len > 0);
    return c->closing ? -1 : 0;
}

static void flush_dirty(void)
{
    client_t *c = g_dirty;
    g_dirty = NULL;
    while (c) {
        client_t *next = c->dirty_next;
        c->dirty = 0;
        c->dirty_next = NULL;
        if (!c->closing)
            flush_client(c);
        c = next;
    }
}

/* ---- closing ------------------------------------------------------------ */

/* One non-blocking attempt to send what is queued, used right before closing a
 * healthy connection. Whatever the kernel does not take is dropped. */
static void drain_best_effort(client_t *c)
{
    while (c->out.len > 0) {
        ssize_t n = send(c->fd, buf_data(&c->out), c->out.len, MSG_NOSIGNAL);
        if (n > 0)
            buf_consume(&c->out, (size_t)n);
        else if (n < 0 && errno == EINTR)
            continue;
        else
            break;
    }
}

void client_close(client_t *c, close_reason why)
{
    if (c->closing)
        return;
    c->closing = 1;          /* first: hooks below may try to close or send to this client again */
    g_nopen--;

    char user[MAX_USERNAME + 1];
    log_clean(user, sizeof user, c->user_id ? c->username : "-");
    LOG_I("disconnect", "cid=%llu peer=%s user=%s reason=%s dur_ms=%lld clients=%d",
          (unsigned long long)c->id, c->peer, user, close_reason_str(why),
          (long long)(now_mono_ms() - c->connected_ms), g_nopen);

    if (c->user_id) {
        session_end_reason er = why == CLOSE_HEARTBEAT ? END_TIMEOUT
                              : why == CLOSE_SHUTDOWN  ? END_SHUTDOWN : END_DISCONNECT;
        session_end(c, er);
    }
    if (g_hooks && g_hooks->on_client_close)
        g_hooks->on_client_close(c);

    if (c->fd >= 0) {
        if (why == CLOSE_REQUESTED || why == CLOSE_PROTOCOL)
            drain_best_effort(c);    /* replies queued before the close should still get out */
        close(c->fd);        /* also removes it from the epoll set */
        c->fd = -1;
    }
    c->grave_next = g_grave;
    g_grave = c;
}

static void reap_closed(void)
{
    while (g_grave) {
        client_t *c = g_grave;
        g_grave = c->grave_next;
        if (c->prev) c->prev->next = c->next; else g_head = c->next;
        if (c->next) c->next->prev = c->prev;
        buf_free(&c->in);
        buf_free(&c->out);
        free(c);
    }
}

/* ---- input -------------------------------------------------------------- */

static void process_frames(client_t *c)
{
    while (!c->closing) {
        const uint8_t *p;
        size_t pl;
        frame_rc rc = frame_peek(buf_data(&c->in), c->in.len, &p, &pl);
        if (rc == FRAME_NEED_MORE)
            return;
        if (rc != FRAME_OK) {
            LOG_W("protocol_error", "cid=%llu peer=%s reason=%s", (unsigned long long)c->id, c->peer,
                  rc == FRAME_ERR_EMPTY ? "empty_frame" : "frame_too_big");
            client_close(c, CLOSE_PROTOCOL);
            return;
        }
        memcpy(g_scratch, p, pl);
        buf_consume(&c->in, FRAME_HDR + pl);
        c->last_activity_ms = now_mono_ms();
        dispatch_frame(c, g_scratch, pl);
    }
}

static void on_readable(client_t *c)
{
    size_t room;
    uint8_t *t = buf_tail(&c->in, READ_CHUNK, &room);
    if (!t) {                                    /* cannot happen: frames are drained after every read */
        client_close(c, CLOSE_PROTOCOL);
        return;
    }
    ssize_t n = recv(c->fd, t, room, 0);
    if (n > 0) {
        buf_commit(&c->in, (size_t)n);
        process_frames(c);
    } else if (n == 0) {
        client_close(c, CLOSE_PEER);
    } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
        client_close(c, errno == ECONNRESET ? CLOSE_PEER : CLOSE_ERROR);
    }
}

/* ---- accepting ---------------------------------------------------------- */

static void describe_peer(const struct sockaddr_storage *ss, char *out, size_t cap)
{
    char ip[INET6_ADDRSTRLEN] = "?";
    unsigned port = 0;
    if (ss->ss_family == AF_INET) {
        const struct sockaddr_in *a = (const struct sockaddr_in *)ss;
        inet_ntop(AF_INET, &a->sin_addr, ip, sizeof ip);
        port = ntohs(a->sin_port);
    } else if (ss->ss_family == AF_INET6) {
        const struct sockaddr_in6 *a = (const struct sockaddr_in6 *)ss;
        inet_ntop(AF_INET6, &a->sin6_addr, ip, sizeof ip);
        port = ntohs(a->sin6_port);
    }
    snprintf(out, cap, "%s:%u", ip, port);
}

static void add_client(int fd, const struct sockaddr_storage *ss)
{
    client_t *c = calloc(1, sizeof *c);
    if (!c) {
        close(fd);
        return;
    }
    c->fd = fd;
    c->id = g_next_id++;
    buf_init(&c->in, IN_MAX);
    buf_init(&c->out, OUT_MAX);
    describe_peer(ss, c->peer, sizeof c->peer);
    c->connected_ms = c->last_activity_ms = c->unauth_since_ms = now_mono_ms();

    struct epoll_event ev = { .events = EPOLLIN, .data.ptr = c };
    if (epoll_ctl(g_ep, EPOLL_CTL_ADD, fd, &ev) < 0) {
        LOG_E("epoll_add_failed", "peer=%s errno=%d", c->peer, errno);
        close(fd);
        free(c);
        return;
    }
    c->next = g_head;
    if (g_head)
        g_head->prev = c;
    g_head = c;
    g_nopen++;
    LOG_I("connect", "cid=%llu peer=%s clients=%d", (unsigned long long)c->id, c->peer, g_nopen);
}

static void on_accept(void)
{
    for (int i = 0; i < ACCEPT_BATCH; i++) {
        struct sockaddr_storage ss;
        socklen_t sl = sizeof ss;
        int fd = accept4(g_lfd, (struct sockaddr *)&ss, &sl, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return;
            if (errno == EINTR || errno == ECONNABORTED)
                continue;
            if ((errno == EMFILE || errno == ENFILE) && g_spare >= 0) {
                /* Out of descriptors: free the spare one, accept the pending connection and
                 * drop it, so the listen queue drains instead of spinning at 100% CPU. */
                close(g_spare);
                int t = accept4(g_lfd, NULL, NULL, SOCK_CLOEXEC);
                if (t >= 0)
                    close(t);
                g_spare = open("/dev/null", O_RDONLY | O_CLOEXEC);
                LOG_W("accept_no_fds", "dropped=%d", t >= 0);
                continue;
            }
            LOG_E("accept_failed", "errno=%d", errno);
            return;
        }
        if (g_nopen >= MAX_CLIENTS) {
            LOG_W("reject_full", "clients=%d", g_nopen);
            close(fd);
            continue;
        }
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        add_client(fd, &ss);
    }
}

/* ---- setup and loop ----------------------------------------------------- */

static int listen_on(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port),
                             .sin_addr.s_addr = htonl(INADDR_ANY) };
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0 || listen(fd, LISTEN_BACKLOG) < 0) {
        int e = errno;
        close(fd);
        errno = e;
        return -1;
    }
    return fd;
}

static void on_signal(void)
{
    struct signalfd_siginfo si;
    while (read(g_sfd, &si, sizeof si) == (ssize_t)sizeof si) {
        if (si.ssi_signo == SIGHUP) {
            log_reopen();
        } else {
            LOG_I("signal", "signo=%u action=stop", si.ssi_signo);
            g_running = 0;
        }
    }
}

static void close_all(void)
{
    for (client_t *c = g_head; c; c = c->next) {
        if (c->closing)
            continue;
        flush_client(c);                         /* best effort, never blocks */
        if (!c->closing)
            client_close(c, CLOSE_SHUTDOWN);
    }
}

int core_run(const core_config_t *cfg)
{
    int rc = 1;
    struct epoll_event evs[MAX_EVENTS];

    if (log_open(cfg->log_path, cfg->log_min) < 0) {
        fprintf(stderr, "cannot open log file %s: %s\n", cfg->log_path, strerror(errno));
        return 1;
    }
    LOG_I("start", "port=%d db=%s", cfg->port, cfg->db_path ? cfg->db_path : "-");

    signal(SIGPIPE, SIG_IGN);                    /* also MSG_NOSIGNAL on every send */
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGHUP);
    sigprocmask(SIG_BLOCK, &mask, NULL);
    g_sfd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    g_ep = epoll_create1(EPOLL_CLOEXEC);
    g_lfd = listen_on(cfg->port);
    g_spare = open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (g_sfd < 0 || g_ep < 0 || g_lfd < 0) {
        LOG_E("setup_failed", "port=%d errno=%d", cfg->port, errno);
        goto out;
    }
    struct epoll_event le = { .events = EPOLLIN, .data.ptr = &tag_listen };
    struct epoll_event se = { .events = EPOLLIN, .data.ptr = &tag_signal };
    if (epoll_ctl(g_ep, EPOLL_CTL_ADD, g_lfd, &le) < 0 || epoll_ctl(g_ep, EPOLL_CTL_ADD, g_sfd, &se) < 0) {
        LOG_E("setup_failed", "step=epoll_add errno=%d", errno);
        goto out;
    }

    g_hooks = &modules_hooks;
    dispatch_init();                             /* registers PING */
    if (modules_init(cfg->db_path) != 0) {
        LOG_E("modules_init_failed", "db=%s", cfg->db_path ? cfg->db_path : "-");
        goto out;
    }
    modules_register();
    session_start_sweeper(cfg);

    LOG_I("listening", "port=%d max_clients=%d", cfg->port, MAX_CLIENTS);
    g_running = 1;
    while (g_running) {
        int n = epoll_wait(g_ep, evs, MAX_EVENTS, (int)timer_next_timeout_ms());
        if (n < 0) {
            if (errno == EINTR)
                continue;
            LOG_E("epoll_wait_failed", "errno=%d", errno);
            break;
        }
        for (int i = 0; i < n; i++) {
            void *tag = evs[i].data.ptr;
            uint32_t e = evs[i].events;
            if (tag == &tag_listen) {
                on_accept();
            } else if (tag == &tag_signal) {
                on_signal();
            } else {
                client_t *c = tag;
                if (c->closing)
                    continue;
                if (e & EPOLLIN)
                    on_readable(c);
                if (!c->closing && (e & EPOLLOUT))
                    flush_client(c);
                if (!c->closing && (e & (EPOLLERR | EPOLLHUP)) && !(e & EPOLLIN))
                    client_close(c, CLOSE_PEER);
            }
        }
        timer_run_due();
        flush_dirty();
        reap_closed();
    }
    rc = 0;

out:
    LOG_I("stopping", "clients=%d", g_nopen);
    close_all();
    if (g_hooks && g_hooks->on_shutdown)
        g_hooks->on_shutdown();
    flush_dirty();
    reap_closed();
    dispatch_shutdown();
    timer_shutdown();
    if (g_lfd >= 0) close(g_lfd);
    if (g_sfd >= 0) close(g_sfd);
    if (g_ep >= 0) close(g_ep);
    if (g_spare >= 0) close(g_spare);
    LOG_I("stopped", "exit=%d", rc);
    log_close();
    return rc;
}
