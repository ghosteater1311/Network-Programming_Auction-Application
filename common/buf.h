/* buf.h - growable byte buffer with a hard size cap.
 *
 * Shared by the server and the client core, so it must not depend on sockets
 * or epoll. The valid bytes are data[off .. off+len). recv() can write
 * straight into the free tail (buf_tail + buf_commit), and consumers drop
 * bytes from the front with buf_consume, which only moves `off`.
 */
#ifndef BUF_H
#define BUF_H

#include <stddef.h>
#include <stdint.h>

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

#endif /* BUF_H */
