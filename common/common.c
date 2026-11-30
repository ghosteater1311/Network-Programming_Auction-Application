#include <arpa/inet.h>
#include <errno.h>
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
    if(len > MAX_FRAME || out_cap < 4 + len) return -1;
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
    if(len > MAX_FRAME || len > out_cap) return FRAME_ERROR;
    size_t used = 4 + len;
    if(fb->len < used) return FRAME_NEED_MORE;

    if(len) memcpy(out, fb->buf + 4, len);
    *out_len = len;
    memmove(fb->buf, fb->buf + used, fb->len - used);
    fb->len -= used;
    return FRAME_OK;
}

// Message Payload
size_t escape_value(const char *in, char *out, size_t out_cap)
{

}

size_t unescape_value(const char *in, char *out, size_t out_cap)
{

}

int msg_encode(const msg_t *m, char *out, size_t out_cap)
{

}

int msg_decode(const char *payload, size_t len, msg_t *m)
{

}

int msg_set(msg_t *m, const char *key, const char *val)
{

}

const char *msg_get(const msg_t *m, const char *key)
{
    
}