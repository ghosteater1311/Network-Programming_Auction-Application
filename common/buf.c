#include "buf.h"

#include <stdlib.h>
#include <string.h>

#define BUF_MIN_CAP 1024

void buf_init(buf_t *b, size_t max)
{
    b->data = NULL;
    b->len = b->off = b->cap = 0;
    b->max = max;
}

void buf_free(buf_t *b)
{
    free(b->data);
    b->data = NULL;
    b->len = b->off = b->cap = 0;
}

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
    if (b->off + b->len + extra <= b->cap)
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

void buf_commit(buf_t *b, size_t n)
{
    b->len += n;
}
