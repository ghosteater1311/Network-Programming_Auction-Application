/* core.h - public interface of the server core (member A).
 *
 * Everything the feature modules (member B: accounts, rooms, items, bidding,
 * auction timers, database) need from the core is declared here. Modules never
 * touch sockets or epoll; they get a client_t, a parsed request, and reply /
 * event helpers.
 *
 * Threading: the core is single-threaded. Handlers and timer callbacks run on
 * the event-loop thread, so they must not block (no sleep, no long queries
 * without care): the whole server waits for them. A handler slower than
 * SLOW_HANDLER_MS is logged as a warning.
 */
#ifndef CORE_H
#define CORE_H

#include <stddef.h>
#include <stdint.h>

#include "common.h"

/* ---- limits and defaults ------------------------------------------------ */
#define MAX_CLIENTS      1024
#define MAX_EVENTS       128                /* epoll events handled per loop turn */
#define READ_CHUNK       (16 * 1024)        /* one recv() per readable event */
#define OUT_HIGH_WATER   (1024 * 1024)      /* unsent bytes after which a client is "too slow" */
#define LISTEN_BACKLOG   128
#define MAX_USERNAME     32
#define SLOW_HANDLER_MS  50

#define HEARTBEAT_INTERVAL_MS         15000   /* what clients should use for PING */
#define DEFAULT_HEARTBEAT_TIMEOUT_MS  45000   /* logged-in client silent for this long -> closed */
#define DEFAULT_LOGIN_DEADLINE_MS     30000   /* connection must log in within this long */
#define DEFAULT_SWEEP_MS               5000   /* how often the two rules above are checked */

/* ---- time --------------------------------------------------------------- */
int64_t now_mono_ms(void);     /* monotonic; use for timers and timeouts */
int64_t now_mono_us(void);
int64_t now_epoch_ms(void);    /* wall clock, milliseconds since 1970; only for values sent to clients */

/* ---- logging ------------------------------------------------------------
 * One line per call:  2026-12-01T08:31:05.123Z INFO  event key=value key=value
 * Rules: always pass at least one key=value; never log passwords, tokens or
 * hashes; run any text that came from a client through log_clean() first
 * (control characters are replaced anyway, but spaces would still break the
 * key=value structure). */
typedef enum { LOG_DEBUG, LOG_INFO, LOG_WARN, LOG_ERROR } log_level;

int  log_open(const char *path, log_level min_level);   /* path NULL -> stderr; 0 ok, -1 error */
void log_reopen(void);                                  /* for log rotation (SIGHUP) */
void log_close(void);
void log_write(log_level lvl, const char *event, const char *fmt, ...)
        __attribute__((format(printf, 3, 4)));
/* Copy src to dst as one safe token: printable ASCII only, everything else
 * (including space) becomes '_' or '?', cut at dst_size-1. */
void log_clean(char *dst, size_t dst_size, const char *src);

#define LOG_D(ev, ...) log_write(LOG_DEBUG, (ev), __VA_ARGS__)
#define LOG_I(ev, ...) log_write(LOG_INFO,  (ev), __VA_ARGS__)
#define LOG_W(ev, ...) log_write(LOG_WARN,  (ev), __VA_ARGS__)
#define LOG_E(ev, ...) log_write(LOG_ERROR, (ev), __VA_ARGS__)

/* ---- timers -------------------------------------------------------------
 * Min-heap timers driven by the event loop. Callbacks run on the loop thread
 * with the timer already removed (one-shot) or re-armed (periodic), so a
 * callback may add or cancel timers, including its own.
 * A timer id is never reused while the timer is alive: cancelling an id that
 * already fired (or was cancelled) is harmless and returns -1. */
typedef uint64_t timer_id;                      /* 0 = invalid */
typedef void (*timer_cb)(void *arg);

timer_id timer_add(int64_t delay_ms, timer_cb cb, void *arg);          /* one-shot */
timer_id timer_add_every(int64_t interval_ms, timer_cb cb, void *arg); /* interval_ms > 0 */
int      timer_cancel(timer_id id);                                    /* 0 cancelled, -1 unknown */
int64_t  timer_next_timeout_ms(void);   /* ms until the next timer, 0 if due, -1 if none */
int      timer_run_due(void);           /* runs due timers (bounded per call), returns how many */
void     timer_shutdown(void);          /* drop everything */
void     timer_set_clock(int64_t (*clock_ms)(void));   /* tests only; NULL restores the default */

/* ---- clients and sessions ---------------------------------------------- */
typedef struct client {
    /* Readable by modules. Change them only through the functions below. */
    uint64_t id;                       /* unique per connection, never reused */
    int64_t  user_id;                  /* 0 while not logged in */
    char     username[MAX_USERNAME + 1];
    int64_t  room_id;                  /* 0 = not in a room; set with client_set_room() */

    /* Core-private. */
    int      fd;
    int      closing;                  /* closed; freed at the end of the loop turn */
    int      epollout_armed;
    int      dirty;                    /* queued for flushing */
    char     peer[64];                 /* "ip:port" */
    char     token[33];                /* session token, 32 hex chars, "" if none */
    int64_t  connected_ms, last_activity_ms, unauth_since_ms;
    buf_t    in, out;
    uint32_t cur_seq;                  /* request being handled */
    int      replied, last_code, pending_code;
    struct client *prev, *next, *dirty_next, *grave_next;
} client_t;

typedef enum {
    CLOSE_PEER,             /* the peer closed the connection */
    CLOSE_ERROR,            /* socket error */
    CLOSE_PROTOCOL,         /* bad frame or unparsable message */
    CLOSE_HEARTBEAT,        /* logged in but silent for too long */
    CLOSE_LOGIN_DEADLINE,   /* did not log in in time */
    CLOSE_SLOW,             /* output buffer over OUT_HIGH_WATER */
    CLOSE_SHUTDOWN,         /* server stopping */
    CLOSE_REQUESTED         /* a handler asked for it */
} close_reason;

typedef enum {
    END_LOGOUT,             /* client sent LOGOUT; connection stays open */
    END_DISCONNECT,         /* connection lost (peer, error, protocol, slow) */
    END_TIMEOUT,            /* heartbeat timeout */
    END_SHUTDOWN            /* server stopping */
} session_end_reason;

const char *close_reason_str(close_reason r);
const char *session_end_str(session_end_reason r);

void client_close(client_t *c, close_reason why);       /* idempotent; safe from handlers and hooks */
void client_set_room(client_t *c, int64_t room_id);     /* 0 = leave */
client_t *client_by_id(uint64_t id);                    /* NULL if gone */
client_t *client_by_user(int64_t user_id);              /* logged-in client of that account, or NULL */
int  client_count(void);
void clients_foreach(void (*fn)(client_t *c, void *arg), void *arg);   /* open clients only */
static inline int client_logged_in(const client_t *c) { return c->user_id != 0; }

/* One session per account. The second login of an account is refused, the
 * first one stays. The session lives until session_end(), which the core also
 * calls when the connection closes. */
enum { SESS_E_INVALID = 1, SESS_E_ALREADY = 2, SESS_E_DUPLICATE = 3, SESS_E_INTERNAL = 4 };
/* 0 on success, else -1 and *err = SESS_E_* (err may be NULL):
 *   SESS_E_ALREADY   this connection already has a session
 *   SESS_E_DUPLICATE this account is logged in on another connection (answer 409) */
int  session_create(client_t *c, int64_t user_id, const char *username, int *err);
/* Calls modules_hooks.on_session_end first (user_id and room_id still valid),
 * then clears user, token and room. No-op if there is no session. */
void session_end(client_t *c, session_end_reason why);

/* ---- hooks the modules provide ----------------------------------------- */
typedef struct {
    void (*on_session_end)(client_t *c, session_end_reason why);  /* leave room, release locks, ... */
    void (*on_client_close)(client_t *c);                         /* any connection, logged in or not */
    void (*on_shutdown)(void);                                    /* once, before the process exits */
} core_hooks_t;
/* Any member may be NULL. */

/* ---- dispatcher: registering commands ----------------------------------- */
typedef void (*cmd_fn)(client_t *c, const msg_view_t *req);
enum {
    CMD_NEEDS_LOGIN = 1,    /* otherwise the core answers 401 login_required */
    CMD_NEEDS_ROOM  = 2     /* otherwise the core answers 409 not_in_room */
};
/* Names are [A-Z0-9_]{1,31}. Duplicate or invalid registrations are programming
 * errors and stop the server at startup. The core registers PING itself. */
void dispatch_register(const char *cmd, unsigned flags, cmd_fn fn);

/* ---- replying ------------------------------------------------------------
 * Every handler must answer exactly once with one of these (otherwise the core
 * logs an error and answers 500). The request pointer is only valid during the
 * handler: copy what you need.
 *
 *   reply_ok(c, req);
 *   reply_err(c, req, 404, "no_such_item");
 *
 *   wr_t w = reply_begin(c, req, 200);
 *   wr_kv(&w, "item_id", "%lld", (long long)id);
 *   reply_end(c, &w);
 *
 * Only one reply can be open at a time: do not call reply_begin again before
 * reply_end. If the reply cannot be built (e.g. over 64 KiB) the client gets
 * 500 instead. */
void reply_ok(client_t *c, const msg_view_t *req);
void reply_err(client_t *c, const msg_view_t *req, int code, const char *msg);
wr_t reply_begin(client_t *c, const msg_view_t *req, int code);
int  reply_end(client_t *c, wr_t *w);          /* 0 queued, -1 client gone or failed */

/* ---- events (server -> client, unsolicited) -----------------------------
 * Build the event once in your own buffer, then send it to whoever needs it:
 *
 *   buf_t ev; buf_init(&ev, 0);
 *   wr_t w = wr_evt(&ev, "NEW_BID");
 *   wr_kv(&w, "price", "%lld", (long long)price);
 *   if (wr_end(&w) == 0) evt_send_room(room_id, &ev, 0);
 *   buf_free(&ev);
 *
 * Delivery is queued; a client whose output queue overflows is disconnected. */
int evt_send(client_t *c, const buf_t *ev);                        /* 0 queued, -1 not */
int evt_send_user(int64_t user_id, const buf_t *ev);               /* -1 if that user is offline */
int evt_send_room(int64_t room_id, const buf_t *ev, uint64_t except_client_id);  /* returns clients reached */
int evt_send_all(const buf_t *ev, uint64_t except_client_id);                    /* all logged-in clients */

/* ---- running ------------------------------------------------------------ */
typedef struct {
    int         port;
    const char *log_path;              /* NULL -> stderr */
    log_level   log_min;
    const char *db_path;               /* passed to modules_init() */
    int         heartbeat_timeout_ms;  /* 0 -> default (these three are mainly for tests) */
    int         login_deadline_ms;
    int         sweep_ms;
} core_config_t;

int core_run(const core_config_t *cfg);   /* returns the process exit code */

/* ---- implemented by the feature modules (member B; see server/stub for a stand-in) */
int  modules_init(const char *db_path);   /* open the database, load state; 0 ok */
void modules_register(void);              /* call dispatch_register() for every command */
extern const core_hooks_t modules_hooks;

#endif /* CORE_H */
