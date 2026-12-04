#include "proto.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frame.h"

const char *proto_strerror(int rc)
{
    switch (rc) {
    case PROTO_OK:         return "ok";
    case PROTO_E_HEADER:   return "bad header line";
    case PROTO_E_FIELD:    return "bad field line";
    case PROTO_E_ESCAPE:   return "bad escape sequence";
    case PROTO_E_TOO_MANY: return "too many fields";
    case PROTO_E_NUL:      return "NUL byte in payload";
    default:               return "unknown error";
    }
}

/* ---- parsing ----------------------------------------------------------- */

static int valid_name(const char *s)    /* command / event name: [A-Z0-9_]{1,31} */
{
    size_t n = strlen(s);
    if (n == 0 || n >= MSG_MAX_NAME)
        return 0;
    for (; *s; s++)
        if (!((*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_'))
            return 0;
    return 1;
}

static int valid_key_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
}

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
static int parse_header(msg_t *m, char *hdr)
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

    m->kind = MSG_REQ;
    if (nt != 2 || parse_u32(tok[1], &m->seq) < 0)
        return -1;
    m->has_seq = 1;                      /* seq is good even if the name is not */
    if (!valid_name(tok[0]))
        return -1;
    strcpy(m->name, tok[0]);
    return 0;
}

/* In-place unescape of s[0..end). The result is NUL-terminated at the new end. */
static int unescape(char *s, char *end)
{
    char *r = s, *w = s;
    while (r < end) {
        if (*r == '\\') {
            if (++r >= end)
                return -1;
            if (*r == 'n')
                *w++ = '\n';
            else if (*r == '\\')
                *w++ = '\\';
            else
                return -1;
            r++;
        } else {
            *w++ = *r++;
        }
    }
    *w = '\0';
    return 0;
}

int proto_parse(msg_t *m, uint8_t *payload, size_t plen)
{
    memset(m, 0, sizeof *m);
    if (plen == 0)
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

    char *cur = eol ? eol + 1 : end;    /* one trailing LF after the last line is tolerated */
    while (cur < end) {
        char *le = memchr(cur, '\n', (size_t)(end - cur));
        char *lend = le ? le : end;
        if (lend == cur)
            return PROTO_E_FIELD;       /* empty line */
        if (m->nf >= MSG_MAX_FIELDS)
            return PROTO_E_TOO_MANY;

        char *eq = memchr(cur, '=', (size_t)(lend - cur));
        if (!eq)
            return PROTO_E_FIELD;
        size_t klen = (size_t)(eq - cur);
        if (klen == 0 || klen >= MSG_MAX_KEY)
            return PROTO_E_FIELD;
        for (size_t i = 0; i < klen; i++)
            if (!valid_key_char(cur[i]))
                return PROTO_E_FIELD;

        *eq = '\0';
        *lend = '\0';                   /* LF -> NUL, or payload[plen] for the last line */
        char *v = eq + 1;
        if (unescape(v, lend) < 0)
            return PROTO_E_ESCAPE;

        m->f[m->nf].k = cur;
        m->f[m->nf].v = v;
        m->nf++;
        cur = le ? le + 1 : end;
    }
    return PROTO_OK;
}

const char *msg_get(const msg_t *m, const char *key)
{
    for (int i = 0; i < m->nf; i++)
        if (strcmp(m->f[i].k, key) == 0)
            return m->f[i].v;
    return NULL;
}

int msg_get_i64(const msg_t *m, const char *key, int64_t *out)
{
    const char *s = msg_get(m, key);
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

/* ---- writing ----------------------------------------------------------- */

static wr_t wr_begin(buf_t *out)
{
    static const uint8_t zero[FRAME_HDR] = {0};
    wr_t w = { out, out->len, 0 };
    if (buf_append(out, zero, FRAME_HDR) < 0)
        w.err = 1;
    return w;
}

static void wr_text(wr_t *w, const char *s, size_t n)
{
    if (!w->err && buf_append(w->b, s, n) < 0)
        w->err = 1;
}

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

void wr_kv_n(wr_t *w, const char *key, const char *val, size_t vlen)
{
    if (w->err)
        return;
    size_t klen = strlen(key);
    if (klen == 0 || klen >= MSG_MAX_KEY) {
        w->err = 1;
        return;
    }
    for (size_t i = 0; i < klen; i++)
        if (!valid_key_char(key[i])) {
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
        if (c == '\0') {                /* cannot be represented */
            w->err = 1;
            return;
        }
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

int wr_end(wr_t *w)
{
    buf_t *b = w->b;
    if (!w->err && b->len >= w->start + FRAME_HDR) {
        size_t plen = b->len - w->start - FRAME_HDR;
        if (plen > 0 && plen <= FRAME_MAX_PAYLOAD) {
            frame_put_len(buf_data(b) + w->start, (uint32_t)plen);
            return 0;
        }
    }
    if (b->len > w->start)              /* roll back everything this writer added */
        b->len = w->start;
    w->err = 1;
    return -1;
}
