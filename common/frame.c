#include "frame.h"

frame_rc frame_peek(const uint8_t *d, size_t n, const uint8_t **payload, size_t *plen)
{
    if (n < FRAME_HDR)
        return FRAME_NEED_MORE;

    uint32_t len = ((uint32_t)d[0] << 24) | ((uint32_t)d[1] << 16) |
                   ((uint32_t)d[2] << 8)  |  (uint32_t)d[3];

    if (len == 0)
        return FRAME_ERR_EMPTY;
    if (len > FRAME_MAX_PAYLOAD)
        return FRAME_ERR_TOO_BIG;
    if (n - FRAME_HDR < len)
        return FRAME_NEED_MORE;

    *payload = d + FRAME_HDR;
    *plen = len;
    return FRAME_OK;
}

void frame_put_len(uint8_t *hdr, uint32_t plen)
{
    hdr[0] = (uint8_t)(plen >> 24);
    hdr[1] = (uint8_t)(plen >> 16);
    hdr[2] = (uint8_t)(plen >> 8);
    hdr[3] = (uint8_t)plen;
}
