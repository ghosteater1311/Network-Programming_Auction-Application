#ifndef COMMON_H
#define COMMON_H

/* =========================================================================
 * common.h — Shared message protocol rules for both client and server
 *
 * Role:   Defines limits, reply codes, command/event names, data structures,
 *         and function declarations shared by the C client and the C server.
 * Input:  Included by client/server source files (no runtime input).
 * Output: Shared definitions only. Real work lives in common/common.c.
 *
 * Data flow:
 *   TCP frame = 4-byte big-endian length + UTF-8 text payload
 *   Payload   = header line ("CMD seq", "RES seq code", or "EVT name")
 *               followed by zero or more "key=value" lines.
 * ========================================================================= */

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* ---------------------------------------------------------------- limits */
#define MAX_FRAME    65536   /* max payload bytes, bigger => protocol error */
#define FRAME_HDR    4       /* bytes in the length prefix */
#define MAX_FIELDS   32
#define MAX_KEY      32
#define MAX_VALUE    512
#define MAX_NAME     32

/* ------------------------------------------------------- response codes */
#define RES_OK            200
#define RES_BAD_REQUEST   400
#define RES_NOT_LOGGED_IN 401
#define RES_FORBIDDEN     403
#define RES_NOT_FOUND     404
#define RES_CONFLICT      409
#define RES_SERVER_ERROR  500

/* ------------------------------------------------------------- commands */
#define CMD_REGISTER  "REGISTER"
#define CMD_LOGIN     "LOGIN"
#define CMD_LOGOUT    "LOGOUT"
#define CMD_PING      "PING"
#define CMD_ROOM_LIST "ROOM_LIST"
#define CMD_ROOM_JOIN "ROOM_JOIN"
#define CMD_ROOM_LEAVE "ROOM_LEAVE"
#define CMD_BID       "BID"
#define CMD_BUY_NOW   "BUY_NOW"
#define CMD_CHANGE_PASS "CHANGE_PASS"
#define CMD_ROOM_CREATE "ROOM_CREATE"
#define CMD_ROOM_INFO   "ROOM_INFO"
#define CMD_ROOM_KICK   "ROOM_KICK"
#define CMD_ITEM_CREATE "ITEM_CREATE"
#define CMD_ITEM_DELETE "ITEM_DELETE"
#define CMD_ITEM_LIST   "ITEM_LIST"
#define CMD_ITEM_SEARCH "ITEM_SEARCH"
#define CMD_HISTORY     "HISTORY"
#define CMD_STATS       "STATS"

/* --------------------------------------------------------------- events */
#define EVT_USER_JOINED  "USER_JOINED"
#define EVT_USER_LEFT    "USER_LEFT"
#define EVT_ITEM_STARTED "ITEM_STARTED"
#define EVT_NEW_BID      "NEW_BID"
#define EVT_TIME_WARNING "TIME_WARNING"
#define EVT_ITEM_SOLD    "ITEM_SOLD"
#define EVT_ITEM_UNSOLD  "ITEM_UNSOLD"
#define EVT_QUEUE_UPDATED "QUEUE_UPDATED"
#define EVT_ROOM_CLOSED "ROOM_CLOSED"
#define EVT_KICKED        "KICKED"
#define EVT_SESSION_ENDED "SESSION_ENDED"

/* ---------------------------------------------------------- field names --
 * Common keys used inside messages. Note: some constants below are earlier
 * names kept in this header (0 references in current code). Newer code
 * also uses string keys directly, such as "is_private", "duration_sec",
 * "scheduled_start", "rooms_joined", "total_spent", and "total_earned". */
#define F_USERNAME    "username"
#define F_PASSWORD    "password"
#define F_TOKEN       "token"
#define F_SERVER_TIME "server_time"   /* epoch seconds */
#define F_ROOM_ID     "room_id"
#define F_MEMBERS     "members"       /* comma separated */
#define F_ITEM_ID     "item_id"
#define F_ITEM_NAME   "item_name"
#define F_SELLER      "seller"
#define F_AMOUNT      "amount"
#define F_PRICE       "price"
#define F_BUY_NOW     "buy_now"
#define F_ENDS_AT     "ends_at"       /* epoch seconds */
#define F_USER        "user"
#define F_WINNER      "winner"
#define F_QUEUE       "queue"
#define F_MSG         "msg"           /* reason in error replies */
#define F_NAME         "name"
#define F_VISIBILITY   "visibility"   /* "public" or "private" */
#define F_OLD_PASSWORD "old_password"
#define F_NEW_PASSWORD "new_password"
#define F_START_PRICE  "start_price"
#define F_DURATION     "duration"     /* seconds */
#define F_START_AT     "start_at"     /* epoch seconds */
#define F_SCOPE        "scope"
#define F_KEYWORD      "keyword"
#define F_FROM         "from"
#define F_TO           "to"
#define F_KIND         "kind"
#define F_COUNT        "count"
#define F_OWNER        "owner"
#define F_NUM_USERS    "num_users"
#define F_BY           "by"
#define F_REASON       "reason"
#define F_MIN          "min"
#define F_JOINED       "joined"
#define F_WON          "won"
#define F_SOLD         "sold"
#define F_SPENT        "spent"
#define F_EARNED       "earned"

/* ------------------------------------------------------------- messages */
typedef enum { MSG_CMD, MSG_RES, MSG_EVT } msg_kind_t;

typedef struct {
    char key[MAX_KEY];
    char val[MAX_VALUE];             /* stored unescaped */
} field_t;

typedef struct {
    msg_kind_t kind;
    char       name[MAX_NAME];       /* CMD or EVT name; unused for RES */
    int        seq;                  /* CMD and RES */
    int        code;                 /* RES only */
    int        nfields;
    field_t    fields[MAX_FIELDS];
} msg_t;

/* ------------------------------------------------------ framing (TCP) --
 * Frame = 4-byte big-endian length + payload (exactly length bytes).     */

/* Write all len bytes, retrying on partial send. 0 ok, -1 error. */
int send_all(int fd, const void *buf, size_t len);

/* Build a frame into out. Returns total bytes written, or -1. */
ssize_t frame_encode(const char *payload, size_t len,
                     uint8_t *out, size_t out_cap);

/* Incremental decoder: append whatever recv() gave you, then pop frames. */
typedef struct {
    uint8_t buf[MAX_FRAME + FRAME_HDR];
    size_t  len;
} frame_buf_t;

typedef enum { FRAME_OK = 0, FRAME_NEED_MORE = 1, FRAME_ERROR = -1,
               FRAME_ERR_TOO_BIG = FRAME_ERROR, FRAME_ERR_EMPTY = -2 } frame_status_t;

void           frame_buf_init(frame_buf_t *fb);
int            frame_buf_append(frame_buf_t *fb, const void *data, size_t n);
frame_status_t frame_buf_pop(frame_buf_t *fb, char *out, size_t out_cap,
                             size_t *out_len);

/* ------------------------------------------------ payload <-> msg_t --
 * Payload = header line, then one key=value per line.
 * In values: newline is written \n, backslash is written \\.             */

size_t escape_value(const char *in, char *out, size_t out_cap);
size_t unescape_value(const char *in, char *out, size_t out_cap);

int msg_encode(const msg_t *m, char *out, size_t out_cap);        /* length or -1 */
int msg_decode(const char *payload, size_t len, msg_t *m);        /* 0 ok, -1 malformed */

int         msg_set(msg_t *m, const char *key, const char *val);  /* 0 ok, -1 full */
const char *msg_get(const msg_t *m, const char *key);             /* NULL if absent */

/* Growable byte buffers for socket queues and frame writers. */
typedef struct {
    uint8_t *data;
    size_t   len;   /* number of valid bytes, starting at data + off */
    size_t   off;   /* start of the valid bytes */
    size_t   cap;   /* allocated size of data */
    size_t   max;   /* hard cap on len; 0 means unlimited */
} buf_t;

void buf_init(buf_t *b, size_t max);
void buf_free(buf_t *b);
void buf_clear(buf_t *b);                         /* drop all bytes, keep memory */

static inline uint8_t *buf_data(const buf_t *b)   /* first valid byte, NULL if none allocated */
{
    return b->data ? b->data + b->off : NULL;
}

/* Append n bytes. Returns 0, or -1 if len would exceed max or memory ran out
 * (the buffer is left unchanged). */
int buf_append(buf_t *b, const void *p, size_t n);

/* Drop n bytes from the front (clamped to len). Compacts lazily, so the
 * average cost per byte stays O(1). */
void buf_consume(buf_t *b, size_t n);

/* Reserve up to `want` free bytes after the valid data and return a pointer
 * to them. *got is the number of bytes really available (less than `want`
 * when max is close, 0 when the buffer is full or memory ran out, in which
 * case NULL is returned). Call buf_commit(n) after writing n <= *got bytes. */
uint8_t *buf_tail(buf_t *b, size_t want, size_t *got);
void     buf_commit(buf_t *b, size_t n);

/* Inspect d[0..n). On FRAME_OK, *payload points at the payload inside d and
 * *plen is its length; the frame occupies FRAME_HDR + *plen bytes. An
 * oversized or empty length is reported as soon as the 4 header bytes are
 * there, without waiting for the payload. Never modifies or allocates. */
frame_status_t frame_peek(const uint8_t *d, size_t n, const uint8_t **payload, size_t *plen);

/* Write the 4-byte big-endian length into hdr. Used by the message writer,
 * which reserves the header first and fills it in once the payload is done. */
void frame_put_len(uint8_t *hdr, uint32_t plen);

/* In-place message view. Fields borrow storage from the caller. */
#define PROTO_MAX_HEADER 64
typedef struct { const char *k, *v; } field_view_t;

typedef struct {
    msg_kind_t kind;
    char     name[MAX_NAME];   /* command (CMD) or event name (EVT); empty for RES */
    uint32_t seq;                  /* REQ and RES */
    int      has_seq;              /* set as soon as a valid seq was read, even if the
                                      rest of the message turns out to be malformed */
    int      code;                 /* RES only */
    int      nf;
    field_view_t *f;               /* field table borrows the parsed payload */
    field_view_t local[MAX_FIELDS];
} msg_view_t;

/* Error codes of proto_parse (all negative). */
enum {
    PROTO_OK          =  0,
    PROTO_E_HEADER    = -1,   /* bad or missing header line */
    PROTO_E_FIELD     = -2,   /* bad key=value line */
    PROTO_E_ESCAPE    = -3,   /* invalid escape sequence in a value */
    PROTO_E_TOO_MANY  = -4,   /* more than MAX_FIELDS fields */
    PROTO_E_NUL       = -5,   /* NUL byte inside the payload */
    PROTO_E_UTF8      = -6    /* invalid UTF-8 */
};

const char *proto_strerror(int rc);

/* Parse a payload in place: values are unescaped inside the buffer and the
 * header/keys/values are NUL-terminated by overwriting separators.
 * CONTRACT: payload[0..plen] must be writable (plen + 1 bytes), because the
 * last value gets its NUL at payload[plen]. The server therefore parses a
 * copy, not the receive buffer itself.
 * Keep both *m and the payload in place until you finish reading the view.
 * Returns 0 or a PROTO_E_* code. When it fails, m->kind and m->has_seq/seq
 * still say what could be read, so the caller can answer RES seq 400. */
int proto_parse(msg_view_t *m, uint8_t *payload, size_t plen);

/* Parse using the caller's field table. This allows clients to read large list
 * replies. The view, table and payload must stay in place while in use. */
int proto_parse_fields(msg_view_t *m, uint8_t *payload, size_t plen,
                       field_view_t *fields, size_t capacity);

const char *msg_view_get(const msg_view_t *m, const char *key);                     /* NULL if absent */
int         msg_view_get_i64(const msg_view_t *m, const char *key, int64_t *out);   /* 0 ok, -1 absent or not a number */

/* ---- writer -------------------------------------------------------------
 * The writer appends straight to the destination buffer: it reserves the
 * 4-byte frame header first, appends the payload, and patches the length in
 * wr_end(). Nothing is copied twice.
 *
 *   wr_t w = wr_res(&out, seq, 200);
 *   wr_kv(&w, "msg", "%s", "ok");
 *   wr_end(&w);                       // 0, or -1 and `out` is rolled back
 */
typedef struct {
    buf_t *b;
    size_t start;   /* position of the frame header, counted from the first valid byte */
    int    err;
} wr_t;

wr_t wr_res(buf_t *out, uint32_t seq, int code);
wr_t wr_evt(buf_t *out, const char *name);
wr_t wr_cmd(buf_t *out, const char *cmd, uint32_t seq);

/* printf-style value, at most 1023 characters after formatting. */
void wr_kv(wr_t *w, const char *key, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
/* Value of any length (escaped while appended). */
void wr_kv_n(wr_t *w, const char *key, const char *val, size_t vlen);

int  wr_end(wr_t *w);

/* Append one owned message as a complete frame. On error, out is unchanged. */
int msg_write_frame(buf_t *out, const msg_t *m);

#endif /* COMMON_H */
