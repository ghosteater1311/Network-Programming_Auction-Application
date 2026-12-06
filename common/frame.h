/* frame.h - length-prefixed framing (PROJECT_PLAN §4.1).
 *
 *   +----------------------+------------------------------+
 *   | length (4 bytes, BE) | payload (length bytes, UTF-8)|
 *   +----------------------+------------------------------+
 *
 * TCP is a byte stream with no message boundaries, so every message is
 * preceded by its length. Extraction is stateless: look at the receive
 * buffer and say "one full frame", "need more bytes" or "protocol error".
 */
#ifndef FRAME_H
#define FRAME_H

#include <stddef.h>
#include <stdint.h>

#define FRAME_HDR          4
#define FRAME_MAX_PAYLOAD  65536   /* 64 KiB */

typedef enum {
    FRAME_OK          =  0,   /* a full frame is available */
    FRAME_NEED_MORE   =  1,   /* not enough bytes yet */
    FRAME_ERR_TOO_BIG = -1,   /* length > FRAME_MAX_PAYLOAD */
    FRAME_ERR_EMPTY   = -2    /* length == 0: no room for even the header line */
} frame_rc;

/* Inspect d[0..n). On FRAME_OK, *payload points at the payload inside d and
 * *plen is its length; the frame occupies FRAME_HDR + *plen bytes. An
 * oversized or empty length is reported as soon as the 4 header bytes are
 * there, without waiting for the payload. Never modifies or allocates. */
frame_rc frame_peek(const uint8_t *d, size_t n, const uint8_t **payload, size_t *plen);

/* Write the 4-byte big-endian length into hdr. Used by the message writer,
 * which reserves the header first and fills it in once the payload is done. */
void frame_put_len(uint8_t *hdr, uint32_t plen);

#endif /* FRAME_H */
