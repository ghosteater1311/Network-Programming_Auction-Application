/* proto.h - message parser and writer (PROJECT_PLAN §4.2).
 *
 * A payload is one header line followed by key=value lines, separated by LF:
 *
 *   BID 17            request   "<CMD> <seq>"      CMD = [A-Z0-9_]{1,31}
 *   item_id=42
 *   amount=1510000
 *
 *   RES 17 200        response  "RES <seq> <code>" code = 3 digits
 *   msg=Bid accepted
 *
 *   EVT NEW_BID       event     "EVT <name>"
 *   price=1510000
 *
 * Keys are [a-z0-9_]{1,31}. In values a newline is written as the two
 * characters  \n  and a backslash as  \\ . Nothing else is escaped; any other
 * backslash sequence is an error.
 *
 * Shared by the server and the client core, so there are no socket or epoll
 * dependencies here.
 */
#ifndef PROTO_H
#define PROTO_H

#include <stddef.h>
#include <stdint.h>

#include "buf.h"

#define MSG_MAX_FIELDS   32
#define MSG_MAX_KEY      32     /* including the terminating NUL */
#define MSG_MAX_NAME     32     /* including the terminating NUL */
#define PROTO_MAX_HEADER 64     /* header line length, without the LF */

typedef enum { MSG_REQ, MSG_RES, MSG_EVT } msg_kind;

typedef struct {
    msg_kind kind;
    char     name[MSG_MAX_NAME];   /* command (REQ) or event name (EVT); empty for RES */
    uint32_t seq;                  /* REQ and RES */
    int      has_seq;              /* set as soon as a valid seq was read, even if the
                                      rest of the message turns out to be malformed */
    int      code;                 /* RES only */
    int      nf;
    struct { const char *k, *v; } f[MSG_MAX_FIELDS];   /* point into the parsed payload */
} msg_t;

/* Error codes of proto_parse (all negative). */
enum {
    PROTO_OK          =  0,
    PROTO_E_HEADER    = -1,   /* bad or missing header line */
    PROTO_E_FIELD     = -2,   /* bad key=value line */
    PROTO_E_ESCAPE    = -3,   /* invalid escape sequence in a value */
    PROTO_E_TOO_MANY  = -4,   /* more than MSG_MAX_FIELDS fields */
    PROTO_E_NUL       = -5    /* NUL byte inside the payload */
};

const char *proto_strerror(int rc);

/* Parse a payload in place: values are unescaped inside the buffer and the
 * header/keys/values are NUL-terminated by overwriting separators.
 * CONTRACT: payload[0..plen] must be writable (plen + 1 bytes), because the
 * last value gets its NUL at payload[plen]. The server therefore parses a
 * copy, not the receive buffer itself.
 * The pointers stored in *m stay valid only as long as `payload` does.
 * Returns 0 or a PROTO_E_* code. When it fails, m->kind and m->has_seq/seq
 * still say what could be read, so the caller can answer RES seq 400. */
int proto_parse(msg_t *m, uint8_t *payload, size_t plen);

const char *msg_get(const msg_t *m, const char *key);                     /* NULL if absent */
int         msg_get_i64(const msg_t *m, const char *key, int64_t *out);   /* 0 ok, -1 absent or not a number */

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

#endif /* PROTO_H */
