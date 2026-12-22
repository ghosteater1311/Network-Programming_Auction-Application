/* =========================================================================
 * common.c — Shared TCP framing, buffers, and message parser/writer
 *
 * Role:   Implements the message protocol shared by both the C client and
 *         the C server so both sides pack, check, and read bytes identically.
 * Input:  Raw bytes from TCP sockets, or structured messages from code.
 * Output: Complete TCP frames (4-byte length + UTF-8 text), parsed messages,
 *         or error codes when data is incomplete or invalid.
 *
 * Main sections:
 *   1. TCP framing (send_all, encode, fixed-size receive buffer)
 *   2. Text checks and escaping (UTF-8, valid names, \n and \\)
 *   3. Message field helpers (get / set on an owned message)
 *   4. Growable byte buffer (used for socket queues and frame writer)
 *   5. In-place message parser (fast reader for commands, replies, events)
 *   6. Frame writer (builds header + body directly into a buffer)
 * ========================================================================= */

#include <stdarg.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include "common.h"

/* ---- 1. TCP framing --------------------------------------------------- */

/* Send every byte over a TCP socket.
 * Logic:  Loops send() to handle partial writes and retries if interrupted.
 * Input:  socket descriptor, data pointer, number of bytes to send.
 * Output: 0 when all bytes are sent, -1 on error or closed peer. */
int send_all(int fd, const void *buf, size_t len)
{
    const uint8_t *p = buf;
    size_t sent = 0;
    while(sent < len)
    {
        ssize_t n = send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if(n < 0)
        {
            if (errno == EINTR) continue;
            return -1;
        }
        if(n == 0)
        {
            errno = EPIPE;
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

/* Pack one text payload into a frame: 4-byte length followed by the payload.
 * Input:  payload bytes, payload length, destination buffer and capacity.
 * Output: total bytes written (4 + length), or -1 if empty/too big/no space. */
ssize_t frame_encode(const char *payload, size_t len, uint8_t *out, size_t out_cap)
{
    if (!len || len > MAX_FRAME || out_cap < FRAME_HDR + len) return -1;
    frame_put_len(out, (uint32_t)len);
    memcpy(out + FRAME_HDR, payload, len);
    return (ssize_t)(FRAME_HDR + len);
}

/* Reset a fixed-size receive buffer to empty (used by the C client). */
void frame_buf_init(frame_buf_t *fb)
{
    fb->len = 0;
}

/* Append newly received socket bytes to the fixed-size receive buffer.
 * Input:  buffer, new bytes, byte count.
 * Output: 0 on success, -1 if there is not enough space left. */
int frame_buf_append(frame_buf_t *fb, const void *data, size_t n)
{
    if(n > sizeof(fb->buf) - fb->len) return -1;
    if(n) memcpy(fb->buf + fb->len, data, n);
    fb->len += n;
    return 0;
}

/* Read the 4-byte big-endian payload length from the start of a frame. */
static uint32_t frame_length(const uint8_t *d)
{
    return ((uint32_t)d[0] << 24) | ((uint32_t)d[1] << 16) |
           ((uint32_t)d[2] << 8)  | (uint32_t)d[3];
}

/* Take one complete frame out of the fixed-size receive buffer.
 * Logic:  Checks the 4-byte header and waits if the full body is not here yet.
 *         When complete, copies the payload out and shifts leftover bytes left.
 * Input:  receive buffer and destination output buffer.
 * Output: FRAME_OK (with length), FRAME_NEED_MORE, or FRAME_ERROR. */
frame_status_t frame_buf_pop(frame_buf_t *fb, char *out, size_t out_cap, size_t *out_len)
{
    const uint8_t *payload;
    size_t len;
    if (fb->len >= FRAME_HDR && frame_length(fb->buf) > out_cap) return FRAME_ERROR;
    frame_status_t rc = frame_peek(fb->buf, fb->len, &payload, &len);
    if (rc == FRAME_NEED_MORE) return rc;
    if (rc != FRAME_OK) return FRAME_ERROR;

    size_t used = FRAME_HDR + len;
    memcpy(out, payload, len);
    *out_len = len;
    memmove(fb->buf, fb->buf + used, fb->len - used);
    fb->len -= used;
    return FRAME_OK;
}

/* ---- 2. Text checks and escaping -------------------------------------- */

/* Validate that bytes are proper UTF-8 and contain no zero bytes.
 * Input:  byte pointer and length.
 * Output: 1 if valid UTF-8, 0 if invalid. */
static int utf8(const unsigned char *p, size_t n)
{
    while(n) 
    {
        unsigned c = *p++;
        --n;
        if(!c) return 0;
        if(c < 128) continue;
        if(c < 0xc2 || c > 0xf4) return 0;
        unsigned tail = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        if(tail > n || (c == 0xe0 && *p < 0xa0) || (c == 0xed && *p >= 0xa0) || (c == 0xf0 && *p < 0x90) || (c == 0xf4 && *p >= 0x90)) return 0;
        n -= tail;
        while(tail--) if((*p++ & 0xc0) != 0x80) return 0;
    }
    return 1;
}

/* Field keys: lowercase letters, digits, or underscore only. */
static int valid_key(const char *s)
{
    size_t n = strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789_");
    return n && n < MAX_KEY && !s[n];
}

/* Command and event names: uppercase letters, digits, or underscore only. */
static int valid_name(const char *s)
{
    size_t n = strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
    return n && n < MAX_NAME && !s[n];
}

/* Replace real newlines with \n and backslashes with \\ so each field stays on one line.
 * Input:  plain text and output buffer.
 * Output: written length, or SIZE_MAX if the output buffer is too small. */
size_t escape_value(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    while(*in) 
    {
        char c = *in++;
        if(c == '\n' || c == '\\') 
        {
            if(n >= cap) return SIZE_MAX;
            out[n++] = '\\';
            if(c == '\n') c = 'n';
        }
        if(n >= cap) return SIZE_MAX;
        out[n++] = c;
    }
    if(n >= cap) return SIZE_MAX;
    out[n] = 0;
    return n;
}

/* Turn \n back into a real newline and \\ back into a single backslash.
 * Input:  escaped text and output buffer.
 * Output: written length, or SIZE_MAX on unknown escape code or full buffer. */
size_t unescape_value(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    while(*in) 
    {
        char c = *in++;
        if(c == '\\') 
        {
            c = *in++;
            if(c == 'n') c = '\n';
            else if(c != '\\') return SIZE_MAX;
        }
        if(n >= cap) return SIZE_MAX;
        out[n++] = c;
    }
    if(n >= cap) return SIZE_MAX;
    out[n] = 0;
    return n;
}

/* ---- 3. Message field helpers ----------------------------------------- */

/* Find a field value by key inside an owned message. Returns NULL if missing. */
const char *msg_get(const msg_t *m, const char *key)
{
    for(int i = 0; i < m->nfields; ++i)
        if(!strcmp(m->fields[i].key, key)) return m->fields[i].val;
    return NULL;
}

/* Add or update a field inside an owned message.
 * Checks key format, value length (< 512 bytes), valid UTF-8, and max 32 fields.
 * Output: 0 on success, -1 if invalid or full. */
int msg_set(msg_t *m, const char *key, const char *val)
{
    if(m->nfields < 0 || m->nfields > MAX_FIELDS) return -1;
    size_t bytes = strlen(val);
    if(!valid_key(key) || bytes >= MAX_VALUE || !utf8((const unsigned char *)val, bytes)) return -1;
    int i = 0;
    while(i < m->nfields && strcmp(m->fields[i].key, key)) ++i;
    if(i == MAX_FIELDS) return -1;
    if(i == m->nfields) 
    {
        strcpy(m->fields[i].key, key);
        ++m->nfields;
    }
    strcpy(m->fields[i].val, val);
    return 0;
}

/* ---- 4. Growable byte buffer (used for socket queues and writer) ------ */

#define BUF_MIN_CAP 1024

/* Initialize a growable buffer. Set max = 0 for no hard size limit. */
void buf_init(buf_t *b, size_t max)
{
    b->data = NULL;
    b->len = b->off = b->cap = 0;
    b->max = max;
}

/* Free memory owned by a growable buffer and reset it to empty. */
void buf_free(buf_t *b)
{
    free(b->data);
    b->data = NULL;
    b->len = b->off = b->cap = 0;
}

/* Drop all stored bytes without freeing allocated memory. */
void buf_clear(buf_t *b)
{
    b->len = 0;
    b->off = 0;
}

/* Make sure `extra` more bytes fit after the valid data. */
static int reserve(buf_t *b, size_t extra)
{
    if (extra > SIZE_MAX - b->len)
        return -1;
    if (extra <= b->cap - b->off - b->len)
        return 0;

    if (b->off > 0) {                       /* move the data to the front first */
        memmove(b->data, b->data + b->off, b->len);
        b->off = 0;
        if (b->len + extra <= b->cap)
            return 0;
    }

    size_t want = b->len + extra;
    size_t ncap = b->cap ? b->cap : BUF_MIN_CAP;
    while (ncap < want) {
        if (ncap > SIZE_MAX / 2)
            return -1;
        ncap *= 2;
    }
    uint8_t *nd = realloc(b->data, ncap);
    if (!nd)
        return -1;
    b->data = nd;
    b->cap = ncap;
    return 0;
}

/* Append bytes to a growable buffer.
 * Refuses if the buffer has a max limit and adding n bytes would pass it.
 * Output: 0 on success, -1 if full or out of memory (buffer is not changed). */
int buf_append(buf_t *b, const void *p, size_t n)
{
    if (n == 0)
        return 0;
    if (b->max && n > b->max - b->len)
        return -1;
    if (reserve(b, n) < 0)
        return -1;
    memcpy(b->data + b->off + b->len, p, n);
    b->len += n;
    return 0;
}

/* Drop n bytes from the front of a growable buffer (moves start pointer only).
 * Shifts memory left when more than half of the allocated space is wasted. */
void buf_consume(buf_t *b, size_t n)
{
    if (n > b->len)
        n = b->len;
    b->off += n;
    b->len -= n;
    if (b->len == 0) {
        b->off = 0;
    } else if (b->off > b->cap / 2) {       /* more than half of the memory is dead space */
        memmove(b->data, b->data + b->off, b->len);
        b->off = 0;
    }
}

/* Reserve free space at the end of a buffer so the caller can write into it.
 * Input:  buffer, wanted bytes, and a pointer that receives the real amount available.
 * Output: pointer to the free space (or NULL if nothing is available). */
uint8_t *buf_tail(buf_t *b, size_t want, size_t *got)
{
    if (b->max && want > b->max - b->len)
        want = b->max - b->len;
    if (want == 0 || reserve(b, want) < 0) {
        *got = 0;
        return NULL;
    }
    *got = want;
    return b->data + b->off + b->len;
}

/* Mark n bytes written via buf_tail() as valid data. */
void buf_commit(buf_t *b, size_t n)
{
    b->len += n;
}

/* Check raw bytes for one complete frame without changing the buffer.
 * Rejects empty (0) or oversized (> 65536) lengths right after reading 4 bytes.
 * Input:  byte pointer and available length.
 * Output: FRAME_OK (with payload pointer/length), FRAME_NEED_MORE, or error code. */
frame_status_t frame_peek(const uint8_t *d, size_t n, const uint8_t **payload, size_t *plen)
{
    if (n < FRAME_HDR)
        return FRAME_NEED_MORE;

    uint32_t len = frame_length(d);

    if (len == 0)
        return FRAME_ERR_EMPTY;
    if (len > MAX_FRAME)
        return FRAME_ERR_TOO_BIG;
    if (n - FRAME_HDR < len)
        return FRAME_NEED_MORE;

    *payload = d + FRAME_HDR;
    *plen = len;
    return FRAME_OK;
}

/* Write a 4-byte big-endian payload length into the frame header. */
void frame_put_len(uint8_t *hdr, uint32_t plen)
{
    hdr[0] = (uint8_t)(plen >> 24);
    hdr[1] = (uint8_t)(plen >> 16);
    hdr[2] = (uint8_t)(plen >> 8);
    hdr[3] = (uint8_t)plen;
}

/* Convert a parser error code into a short readable message. */
const char *proto_strerror(int rc)
{
    switch (rc) {
    case PROTO_OK:         return "ok";
    case PROTO_E_HEADER:   return "bad header line";
    case PROTO_E_FIELD:    return "bad field line";
    case PROTO_E_ESCAPE:   return "bad escape sequence";
    case PROTO_E_TOO_MANY: return "too many fields";
    case PROTO_E_UTF8:     return "invalid UTF-8";
    case PROTO_E_NUL:      return "NUL byte in payload";
    default:               return "unknown error";
    }
}

/* ---- 5. In-place message parser --------------------------------------- */

/* Parse an unsigned decimal number (digits only, no sign). 0 ok, -1 invalid. */
static int parse_u32(const char *s, uint32_t *out)   /* digits only, no sign */
{
    size_t n = strlen(s);
    if (n == 0 || n > 10)
        return -1;
    uint64_t v = 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return -1;
        v = v * 10 + (uint64_t)(*s - '0');
    }
    if (v > UINT32_MAX)
        return -1;
    *out = (uint32_t)v;
    return 0;
}

/* Parse "CMD seq" / "RES seq code" / "EVT name". hdr is a private copy. */
static int parse_header(msg_view_t *m, char *hdr)
{
    char *tok[4];
    int nt = 0;

    for (char *p = hdr;;) {
        if (nt == 4)
            return -1;
        tok[nt++] = p;
        char *sp = strchr(p, ' ');
        if (!sp)
            break;
        *sp = '\0';
        p = sp + 1;
    }
    for (int i = 0; i < nt; i++)
        if (tok[i][0] == '\0')          /* empty token: leading, trailing or double space */
            return -1;

    if (strcmp(tok[0], "RES") == 0) {
        uint32_t code;
        m->kind = MSG_RES;
        if (nt != 3 || parse_u32(tok[1], &m->seq) < 0)
            return -1;
        m->has_seq = 1;
        if (strlen(tok[2]) != 3 || parse_u32(tok[2], &code) < 0 || code < 100 || code > 599)
            return -1;
        m->code = (int)code;
        return 0;
    }

    if (strcmp(tok[0], "EVT") == 0) {
        m->kind = MSG_EVT;
        if (nt != 2 || !valid_name(tok[1]))
            return -1;
        strcpy(m->name, tok[1]);
        return 0;
    }

    m->kind = MSG_CMD;
    if (nt != 2 || parse_u32(tok[1], &m->seq) < 0)
        return -1;
    m->has_seq = 1;                      /* seq is good even if the name is not */
    if (!valid_name(tok[0]))
        return -1;
    strcpy(m->name, tok[0]);
    return 0;
}

/* Parse a payload using the default 32-field stack table inside the view. */
int proto_parse(msg_view_t *m, uint8_t *payload, size_t plen)
{
    return proto_parse_fields(m, payload, plen, m->local, MAX_FIELDS);
}

/* Parse a writable payload in place using a caller-supplied field table.
 * Logic:
 *   1. Check size and reject any zero byte inside the payload.
 *   2. Parse the first line (header: CMD seq / RES seq code / EVT name).
 *   3. Validate the whole payload as UTF-8.
 *   4. Split remaining lines on "=", reject empty/duplicate/bad fields, and
 *      unescape each value in place.
 * Input:  writable payload buffer (with 1 extra byte for trailing zero), length,
 *         and field table with its capacity.
 * Output: PROTO_OK (0) or a negative PROTO_E_* error code. */
int proto_parse_fields(msg_view_t *m, uint8_t *payload, size_t plen,
                       field_view_t *fields, size_t capacity)
{
    memset(m, 0, sizeof *m);
    m->f = fields;
    if (plen == 0 || plen > MAX_FRAME)
        return PROTO_E_HEADER;

    char *p = (char *)payload;
    if (memchr(p, '\0', plen))
        return PROTO_E_NUL;
    p[plen] = '\0';
    char *end = p + plen;

    char *eol = memchr(p, '\n', plen);
    size_t hlen = eol ? (size_t)(eol - p) : plen;
    if (hlen == 0 || hlen > PROTO_MAX_HEADER)
        return PROTO_E_HEADER;

    char hdr[PROTO_MAX_HEADER + 1];
    memcpy(hdr, p, hlen);
    hdr[hlen] = '\0';
    if (parse_header(m, hdr) < 0)
        return PROTO_E_HEADER;

    if (!utf8(payload, plen)) return PROTO_E_UTF8;
    char *cur = eol ? eol + 1 : end;    /* one trailing LF after the last line is tolerated */
    while (cur < end) {
        char *le = memchr(cur, '\n', (size_t)(end - cur));
        char *lend = le ? le : end;
        if (lend == cur)
            return PROTO_E_FIELD;       /* empty line */
        if ((size_t)m->nf >= capacity)
            return PROTO_E_TOO_MANY;

        char *eq = memchr(cur, '=', (size_t)(lend - cur));
        if (!eq)
            return PROTO_E_FIELD;
        *eq = '\0';
        if (!valid_key(cur) || msg_view_get(m, cur))
            return PROTO_E_FIELD;
        *lend = '\0';
        char *v = eq + 1;
        if (unescape_value(v, v, (size_t)(lend - v) + 1) == SIZE_MAX)
            return PROTO_E_ESCAPE;

        m->f[m->nf].k = cur;
        m->f[m->nf].v = v;
        m->nf++;
        cur = le ? le + 1 : end;
    }
    return PROTO_OK;
}

/* Find a field value by key inside a parsed (borrowed) message view.
 * Returns NULL if the key is not present. */
const char *msg_view_get(const msg_view_t *m, const char *key)
{
    for (int i = 0; i < m->nf; i++)
        if (strcmp(m->f[i].k, key) == 0)
            return m->f[i].v;
    return NULL;
}

/* Read a field as a whole-number value.
 * Input:  message view, key, output pointer.
 * Output: 0 on success, -1 if the key is missing, empty, or not a valid number. */
int msg_view_get_i64(const msg_view_t *m, const char *key, int64_t *out)
{
    const char *s = msg_view_get(m, key);
    if (!s || *s == '\0')
        return -1;
    char *e;
    errno = 0;
    long long v = strtoll(s, &e, 10);
    if (errno != 0 || *e != '\0')
        return -1;
    *out = (int64_t)v;
    return 0;
}

/* ---- 6. Frame writer (builds header + escaped body in one buffer) ----- */

/* Reserve 4 bytes at the start of a new frame. Patched later by wr_end(). */
static wr_t wr_begin(buf_t *out)
{
    static const uint8_t zero[FRAME_HDR] = {0};
    wr_t w = { out, out->len, 0 };
    if (buf_append(out, zero, FRAME_HDR) < 0)
        w.err = 1;
    return w;
}

/* Append raw text bytes to the writer's frame buffer.
 * If the buffer fails (memory or size limit), marks the whole writer as failed. */
static void wr_text(wr_t *w, const char *s, size_t n)
{
    if (!w->err && buf_append(w->b, s, n) < 0)
        w->err = 1;
}

/* Start a reply frame: "RES seq code" (code must be 100..599). */
wr_t wr_res(buf_t *out, uint32_t seq, int code)
{
    wr_t w = wr_begin(out);
    if (code < 100 || code > 599) {
        w.err = 1;
        return w;
    }
    char h[PROTO_MAX_HEADER];
    int n = snprintf(h, sizeof h, "RES %u %d", (unsigned)seq, code);
    wr_text(&w, h, (size_t)n);
    return w;
}

/* Start an event frame: "EVT name" (no request number; pushed anytime). */
wr_t wr_evt(buf_t *out, const char *name)
{
    wr_t w = wr_begin(out);
    if (!valid_name(name)) {
        w.err = 1;
        return w;
    }
    wr_text(&w, "EVT ", 4);
    wr_text(&w, name, strlen(name));
    return w;
}

/* Start a command frame: "CMD seq" (rejects names RES and EVT). */
wr_t wr_cmd(buf_t *out, const char *cmd, uint32_t seq)
{
    wr_t w = wr_begin(out);
    if (!valid_name(cmd) || strcmp(cmd, "RES") == 0 || strcmp(cmd, "EVT") == 0) {
        w.err = 1;
        return w;
    }
    char h[PROTO_MAX_HEADER];
    int n = snprintf(h, sizeof h, "%s %u", cmd, (unsigned)seq);
    wr_text(&w, h, (size_t)n);
    return w;
}

/* Append one "key=value" line of any length, escaping newline and backslash.
 * Checks key format and valid UTF-8. Empty values are allowed ("key=").
 * Output: updates the writer error flag on failure. */
void wr_kv_n(wr_t *w, const char *key, const char *val, size_t vlen)
{
    if (w->err)
        return;
    size_t klen = strlen(key);
    if (!valid_key(key) || !utf8((const unsigned char *)val, vlen)) {
        w->err = 1;
        return;
    }

    wr_text(w, "\n", 1);
    wr_text(w, key, klen);
    wr_text(w, "=", 1);

    char chunk[512];
    size_t used = 0;
    for (size_t i = 0; i < vlen && !w->err; i++) {
        char c = val[i];
        if (used + 2 > sizeof chunk) {
            wr_text(w, chunk, used);
            used = 0;
        }
        if (c == '\n') {
            chunk[used++] = '\\';
            chunk[used++] = 'n';
        } else if (c == '\\') {
            chunk[used++] = '\\';
            chunk[used++] = '\\';
        } else {
            chunk[used++] = c;
        }
    }
    wr_text(w, chunk, used);
}

/* Append one "key=value" line formatted with printf-style arguments.
 * Value text after formatting is limited to 1023 characters. */
void wr_kv(wr_t *w, const char *key, const char *fmt, ...)
{
    if (w->err)
        return;
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sizeof tmp) {
        w->err = 1;
        return;
    }
    wr_kv_n(w, key, tmp, (size_t)n);
}

/* Finish a frame by writing the real 4-byte payload length at the reserved start.
 * If anything failed or the payload is empty/over 65536 bytes, rolls back all bytes.
 * Output: 0 on success, -1 on failure. */
int wr_end(wr_t *w)
{
    buf_t *b = w->b;
    if (!w->err && b->len >= w->start + FRAME_HDR) {
        size_t plen = b->len - w->start - FRAME_HDR;
        if (plen > 0 && plen <= MAX_FRAME) {
            frame_put_len(buf_data(b) + w->start, (uint32_t)plen);
            return 0;
        }
    }
    if (b->len > w->start)              /* roll back everything this writer added */
        b->len = w->start;
    w->err = 1;
    return -1;
}

/* Write an owned message struct into a buffer as one complete TCP frame.
 * Rejects duplicate keys, invalid names, or invalid sequences. 0 ok, -1 error. */
int msg_write_frame(buf_t *out, const msg_t *m)
{
    if (m->nfields < 0 || m->nfields > MAX_FIELDS ||
        (m->kind != MSG_EVT && m->seq <= 0) ||
        (m->kind != MSG_RES && !memchr(m->name, 0, sizeof m->name)))
        return -1;

    wr_t w;
    switch (m->kind) {
    case MSG_CMD: w = wr_cmd(out, m->name, (uint32_t)m->seq); break;
    case MSG_RES: w = wr_res(out, (uint32_t)m->seq, m->code); break;
    case MSG_EVT: w = wr_evt(out, m->name); break;
    default: return -1;
    }
    for (int i = 0; i < m->nfields && !w.err; ++i) {
        const field_t *f = &m->fields[i];
        if (!memchr(f->key, 0, sizeof f->key) || !memchr(f->val, 0, sizeof f->val)) {
            w.err = 1;
            break;
        }
        size_t len = strlen(f->val);
        for (int j = 0; j < i; ++j)
            if (!strcmp(m->fields[j].key, f->key)) w.err = 1;
        wr_kv_n(&w, f->key, f->val, len);
    }
    return wr_end(&w);
}

/* Encode a message struct into a plain text payload (without the 4-byte header).
 * Output: payload length, or -1 if invalid or output buffer is too small. */
int msg_encode(const msg_t *m, char *out, size_t cap)
{
    buf_t frame;
    buf_init(&frame, FRAME_HDR + MAX_FRAME);
    int rc = msg_write_frame(&frame, m);
    if (rc == 0) {
        size_t len = frame.len - FRAME_HDR;
        if (len < cap) {
            memcpy(out, buf_data(&frame) + FRAME_HDR, len);
            out[len] = 0;
            rc = (int)len;
        } else {
            rc = -1;
        }
    }
    buf_free(&frame);
    return rc;
}

/* Decode a plain text payload (without the 4-byte header) into an owned message.
 * Output: 0 on success, -1 if malformed or any field exceeds limits. */
int msg_decode(const char *payload, size_t len, msg_t *m)
{
    uint8_t scratch[MAX_FRAME + 1];
    if (!len || len > MAX_FRAME) return -1;
    memcpy(scratch, payload, len);
    msg_view_t view;
    if (proto_parse(&view, scratch, len) != PROTO_OK ||
        (view.has_seq && (!view.seq || view.seq > INT_MAX))) return -1;

    memset(m, 0, sizeof *m);
    m->kind = view.kind;
    m->seq = (int)view.seq;
    m->code = view.code;
    strcpy(m->name, view.name);
    for (int i = 0; i < view.nf; ++i) {
        const char *key = view.f[i].k;
        if (msg_set(m, key, view.f[i].v)) return -1;
    }
    return 0;
}
