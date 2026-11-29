#ifndef COMMON_H
#define COMMON_H

/* Shared by client and server. Declarations only: you implement common.c. */

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* ---------------------------------------------------------------- limits */
#define MAX_FRAME    65536   /* max payload bytes, bigger => protocol error */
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
/* FINAL additions */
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
/* FINAL additions */
#define EVT_QUEUE_UPDATED "QUEUE_UPDATED"
#define EVT_KICKED        "KICKED"
#define EVT_SESSION_ENDED "SESSION_ENDED"

/* ---------------------------------------------------------- field names */
#define F_USERNAME    "username"
#define F_PASSWORD    "password"
#define F_TOKEN       "token"
#define F_SERVER_TIME "server_time"   /* epoch milliseconds */
#define F_ROOM_ID     "room_id"
#define F_MEMBERS     "members"       /* comma separated */
#define F_ITEM_ID     "item_id"
#define F_ITEM_NAME   "item_name"
#define F_SELLER      "seller"
#define F_AMOUNT      "amount"
#define F_PRICE       "price"
#define F_BUY_NOW     "buy_now"
#define F_ENDS_AT     "ends_at"       /* epoch milliseconds */
#define F_USER        "user"
#define F_WINNER      "winner"
#define F_QUEUE       "queue"
#define F_MSG         "msg"           /* reason in error replies */

/* FINAL additions */
#define F_NAME         "name"
#define F_VISIBILITY   "visibility"   /* "public" or "private" */
#define F_OLD_PASSWORD "old_password"
#define F_NEW_PASSWORD "new_password"
#define F_START_PRICE  "start_price"
#define F_DURATION     "duration"     /* seconds */
#define F_START_AT     "start_at"     /* epoch milliseconds */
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
    uint8_t buf[MAX_FRAME + 4];
    size_t  len;
} frame_buf_t;

typedef enum { FRAME_OK = 0, FRAME_NEED_MORE = 1, FRAME_ERROR = -1 } frame_status_t;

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

#endif /* COMMON_H */
