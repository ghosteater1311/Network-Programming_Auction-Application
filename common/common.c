#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include "common.h"

// TCP framing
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

ssize_t frame_encode(const char *payload, size_t len, uint8_t *out, size_t out_cap)
{
    if(!len || len > MAX_FRAME || out_cap < 4 + len) return -1;
    uint32_t prefix = htonl((uint32_t)len);
    memcpy(out, &prefix, sizeof(prefix));
    if(len) memcpy(out + 4, payload, len);
    return (ssize_t)(4 + len);
}

void frame_buf_init(frame_buf_t *fb)
{
    fb->len = 0;
}

int frame_buf_append(frame_buf_t *fb, const void *data, size_t n)
{
    if(n > sizeof(fb->buf) - fb->len) return -1;
    if(n) memcpy(fb->buf + fb->len, data, n);
    fb->len += n;
    return 0;
}

frame_status_t frame_buf_pop(frame_buf_t *fb, char *out, size_t out_cap, size_t *out_len)
{
    if(fb->len < 4) return FRAME_NEED_MORE;

    uint32_t prefix;
    memcpy(&prefix, fb->buf, sizeof(prefix));
    size_t len = ntohl(prefix);
    if(!len || len > MAX_FRAME || len > out_cap) return FRAME_ERROR;
    size_t used = 4 + len;
    if(fb->len < used) return FRAME_NEED_MORE;

    if(len) memcpy(out, fb->buf + 4, len);
    *out_len = len;
    memmove(fb->buf, fb->buf + used, fb->len - used);
    fb->len -= used;
    return FRAME_OK;
}

/* Message payloads. Escape helpers return SIZE_MAX for invalid or oversized text. */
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

static int valid_key(const char *s)
{
    size_t n = strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789_");
    return n && n < MAX_KEY && !s[n];
}

static int valid_name(const char *s)
{
    size_t n = strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
    return n && n < MAX_NAME && !s[n];
}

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

const char *msg_get(const msg_t *m, const char *key)
{
    for(int i = 0; i < m->nfields; ++i)
        if(!strcmp(m->fields[i].key, key)) return m->fields[i].val;
    return NULL;
}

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

int msg_encode(const msg_t *m, char *out, size_t cap)
{
    if(m->nfields < 0 || m->nfields > MAX_FIELDS ||
        (m->kind != MSG_RES && (!memchr(m->name, 0, sizeof(m->name)) || !valid_name(m->name))) ||
        (m->kind == MSG_RES && m->code <= 0) ||
        (m->kind == MSG_CMD && (!strcmp(m->name, "RES") || !strcmp(m->name, "EVT"))) ||
        (m->kind != MSG_EVT && m->seq <= 0)) return -1;
    int n;
    if(m->kind == MSG_RES) n = snprintf(out, cap, "RES %d %d", m->seq, m->code);
    else if(m->kind == MSG_EVT) n = snprintf(out, cap, "EVT %s", m->name);
    else if(m->kind == MSG_CMD) n = snprintf(out, cap, "%s %d", m->name, m->seq);
    else return -1;
    if(n < 0 || (size_t)n >= cap) return -1;
    size_t used = (size_t)n;
    for(int i = 0; i < m->nfields; ++i) 
    {
        const field_t *f = &m->fields[i];
        if(!memchr(f->key, 0, sizeof(f->key)) || !memchr(f->val, 0, sizeof(f->val)) ||
            !valid_key(f->key) || !utf8((const unsigned char *)f->val, strlen(f->val))) return -1;
        for(int j = 0; j < i; ++j)
            if(!strcmp(m->fields[j].key, f->key)) return -1;
        n = snprintf(out + used, cap - used, "\n%s=", m->fields[i].key);
        if(n < 0 || (size_t)n >= cap - used) return -1;
        used += (size_t)n;
        size_t add = escape_value(m->fields[i].val, out + used, cap - used);
        if(add == SIZE_MAX) return -1;
        used += add;
    }
    return used <= MAX_FRAME ? (int)used : -1;
}

static int positive_int(const char *s, int *out)
{
    if(!*s || s[strspn(s, "0123456789")]) return -1;
    errno = 0;
    long v = strtol(s, NULL, 10);
    if(errno || v < 1 || v > INT_MAX) return -1;
    *out = (int)v;
    return 0;
}

/* Split once, preserving empty fields and the first '=' in a value. */
static char *take(char **rest, char delimiter)
{
    char *first = *rest;
    char *next = strchr(first, delimiter);
    if(next) *next++ = 0;
    *rest = next;
    return first;
}

int msg_decode(const char *payload, size_t len, msg_t *m)
{
    char buf[MAX_FRAME + 1];
    if(!len || len > MAX_FRAME || !utf8((const unsigned char *)payload, len)) return -1;
    memcpy(buf, payload, len);
    buf[len] = 0;
    memset(m, 0, sizeof(*m));
    char *line = buf;
    char *header = take(&line, '\n');
    char *name = take(&header, ' ');
    if(!header || !valid_name(name)) return -1;
    if(!strcmp(name, "RES")) 
    {
        m->kind = MSG_RES;
        char *seq = take(&header, ' ');
        if(!header || positive_int(seq, &m->seq) || positive_int(header, &m->code)) return -1;
    } 
    else if(!strcmp(name, "EVT")) 
    {
        m->kind = MSG_EVT;
        if(!valid_name(header)) return -1;
        strcpy(m->name, header);
    } 
    else 
    {
        m->kind = MSG_CMD;
        if(positive_int(header, &m->seq)) return -1;
        strcpy(m->name, name);
    }

    while(line && *line) 
    {
        char *value = take(&line, '\n');
        char *key = take(&value, '=');
        char decoded[MAX_VALUE];
        if(!value || unescape_value(value, decoded, sizeof(decoded)) == SIZE_MAX || msg_get(m, key) || msg_set(m, key, decoded)) return -1;
    }
    return 0;
}
