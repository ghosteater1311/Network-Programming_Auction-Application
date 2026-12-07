/* dispatch.c - turns a frame into a handler call, and handlers' replies and
 * events into frames in the clients' output queues.
 *
 *   parse -> 400 (REQ with a seq) or close (no usable seq)
 *   lookup -> 400 unknown_command
 *   CMD_NEEDS_LOGIN -> 401, CMD_NEEDS_ROOM -> 409
 *   handler; no reply from it -> 500
 *   one log line per request, WARN if the handler was slow.
 */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "common.h"
#include "internal.h"

#define MAX_CMDS 128

typedef struct {
    char     name[MAX_NAME];
    unsigned flags;
    cmd_fn   fn;
} cmd_entry;

static cmd_entry g_cmds[MAX_CMDS];
static int       g_ncmds;
static buf_t     g_rbuf;                 /* the one reply being built */

static void fatal_registration(const char *why, const char *cmd)
{
    LOG_E("register_failed", "cmd=%s reason=%s", cmd ? cmd : "(null)", why);
    exit(2);                             /* a programming error: refuse to start */
}

void dispatch_register(const char *cmd, unsigned flags, cmd_fn fn)
{
    if (!cmd || !fn)
        fatal_registration("null", cmd);
    size_t n = strlen(cmd);
    if (n == 0 || n >= MAX_NAME)
        fatal_registration("bad_length", cmd);
    for (size_t i = 0; i < n; i++)
        if (!((cmd[i] >= 'A' && cmd[i] <= 'Z') || (cmd[i] >= '0' && cmd[i] <= '9') || cmd[i] == '_'))
            fatal_registration("bad_name", cmd);
    if (strcmp(cmd, "RES") == 0 || strcmp(cmd, "EVT") == 0)
        fatal_registration("reserved", cmd);
    for (int i = 0; i < g_ncmds; i++)
        if (strcmp(g_cmds[i].name, cmd) == 0)
            fatal_registration("duplicate", cmd);
    if (g_ncmds == MAX_CMDS)
        fatal_registration("table_full", cmd);
    strcpy(g_cmds[g_ncmds].name, cmd);
    g_cmds[g_ncmds].flags = flags;
    g_cmds[g_ncmds].fn = fn;
    g_ncmds++;
}

/* ---- replies ------------------------------------------------------------ */

wr_t reply_begin(client_t *c, const msg_view_t *req, int code)
{
    buf_clear(&g_rbuf);                  /* built here, copied to the client at reply_end, so   */
    c->pending_code = code;              /* events sent in between cannot land inside the frame */
    return wr_res(&g_rbuf, req->seq, code);
}

int reply_end(client_t *c, wr_t *w)
{
    int code = c->pending_code;
    if (wr_end(w) < 0) {
        LOG_E("reply_failed", "cid=%llu seq=%u code=%d", (unsigned long long)c->id, c->cur_seq, code);
        buf_clear(&g_rbuf);
        wr_t e = wr_res(&g_rbuf, c->cur_seq, 500);
        wr_kv(&e, "msg", "%s", "internal_error");
        wr_end(&e);
        code = 500;
    }
    c->replied = 1;
    c->last_code = code;
    int rc = client_queue(c, buf_data(&g_rbuf), g_rbuf.len);
    buf_clear(&g_rbuf);
    return rc;
}

void reply_err(client_t *c, const msg_view_t *req, int code, const char *msg)
{
    wr_t w = reply_begin(c, req, code);
    wr_kv(&w, F_MSG, "%s", msg);
    reply_end(c, &w);
}

void reply_ok(client_t *c, const msg_view_t *req)
{
    wr_t w = reply_begin(c, req, 200);
    reply_end(c, &w);
}

/* ---- events ------------------------------------------------------------- */

int evt_send(client_t *c, const buf_t *ev)
{
    if (!ev || ev->len <= FRAME_HDR)
        return -1;
    return client_queue(c, buf_data(ev), ev->len);
}

int evt_send_user(int64_t user_id, const buf_t *ev)
{
    client_t *c = client_by_user(user_id);
    return c ? evt_send(c, ev) : -1;
}

typedef struct {
    const buf_t *ev;
    int64_t      room;                   /* < 0: every logged-in client */
    uint64_t     except;
    int          reached;
} fanout_t;

static void fanout_one(client_t *c, void *arg)
{
    fanout_t *f = arg;
    if (c->id == f->except || c->user_id == 0)
        return;
    if (f->room >= 0 && c->room_id != f->room)
        return;
    if (evt_send(c, f->ev) == 0)
        f->reached++;
}

int evt_send_room(int64_t room_id, const buf_t *ev, uint64_t except_client_id)
{
    if (room_id <= 0)
        return 0;
    fanout_t f = { ev, room_id, except_client_id, 0 };
    clients_foreach(fanout_one, &f);     /* linear in the number of clients: fine for MAX_CLIENTS = 1024 */
    return f.reached;
}

int evt_send_all(const buf_t *ev, uint64_t except_client_id)
{
    fanout_t f = { ev, -1, except_client_id, 0 };
    clients_foreach(fanout_one, &f);
    return f.reached;
}

/* ---- dispatching -------------------------------------------------------- */

static void cmd_ping(client_t *c, const msg_view_t *req)
{
    wr_t w = reply_begin(c, req, 200);
    wr_kv(&w, F_SERVER_TIME, "%lld", (long long)time(NULL));    /* epoch seconds */
    reply_end(c, &w);
}

void dispatch_init(void)
{
    buf_init(&g_rbuf, 0);
    g_ncmds = 0;
    dispatch_register(CMD_PING, 0, cmd_ping);
}

void dispatch_shutdown(void)
{
    buf_free(&g_rbuf);
}

static const cmd_entry *lookup(const char *name)
{
    for (int i = 0; i < g_ncmds; i++)
        if (strcmp(g_cmds[i].name, name) == 0)
            return &g_cmds[i];
    return NULL;
}

static void log_request(const client_t *c, const char *cmd, uint32_t seq, int code, int64_t dur_us)
{
    char u[MAX_USERNAME + 1];
    log_clean(u, sizeof u, c->user_id ? c->username : "-");
    log_level lvl = code >= 500 ? LOG_ERROR : strcmp(cmd, CMD_PING) == 0 ? LOG_DEBUG : LOG_INFO;
    log_write(lvl, "req", "cid=%llu user=%s cmd=%s seq=%u code=%d dur_us=%lld",
              (unsigned long long)c->id, u, cmd, seq, code, (long long)dur_us);
}

void dispatch_frame(client_t *c, uint8_t *payload, size_t plen)
{
    msg_view_t m;
    int rc = proto_parse(&m, payload, plen);
    int64_t t0 = now_mono_us();

    c->replied = 0;
    c->last_code = 0;
    c->cur_seq = m.has_seq ? m.seq : 0;

    if (rc != PROTO_OK || m.kind != MSG_CMD) {
        if (m.kind == MSG_CMD && m.has_seq) {            /* we know whom to answer: stay connected */
            reply_err(c, &m, 400, "bad_request");
            log_request(c, m.name[0] ? m.name : "?", m.seq, 400, now_mono_us() - t0);
        } else {
            LOG_W("protocol_error", "cid=%llu peer=%s reason=%s", (unsigned long long)c->id, c->peer,
                  rc != PROTO_OK ? proto_strerror(rc) : "client_sent_response_or_event");
            client_close(c, CLOSE_PROTOCOL);
        }
        return;
    }

    const cmd_entry *e = lookup(m.name);
    if (!e) {
        reply_err(c, &m, 400, "unknown_command");
    } else if ((e->flags & CMD_NEEDS_LOGIN) && !client_logged_in(c)) {
        reply_err(c, &m, 401, "login_required");
    } else if ((e->flags & CMD_NEEDS_ROOM) && c->room_id == 0) {
        reply_err(c, &m, 409, "not_in_room");
    } else {
        e->fn(c, &m);
        if (!c->replied && !c->closing) {                /* a handler that forgot to answer */
            LOG_E("handler_no_reply", "cid=%llu cmd=%s seq=%u", (unsigned long long)c->id, m.name, m.seq);
            reply_err(c, &m, 500, "internal_error");
        }
    }

    int64_t dur = now_mono_us() - t0;
    log_request(c, m.name, m.seq, c->last_code, dur);
    if (dur > SLOW_HANDLER_MS * 1000)
        LOG_W("slow_handler", "cid=%llu cmd=%s dur_us=%lld", (unsigned long long)c->id, m.name, (long long)dur);
}
