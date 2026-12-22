/* =========================================================================
 * test_frame.c — Unit tests for 4-byte length framing in common/common.c
 *
 * Tests: every prefix needs more bytes, empty/oversized lengths rejected
 *        from header alone, big-endian byte order, and glued frames in a stream.
 * Output: pass/fail check counts printed by TEST_REPORT("frame").
 * ========================================================================= */

#include <string.h>

#include "check.h"
#include "common.h"

/* Write a big-endian payload length into the 4-byte frame header. */
static void make(uint8_t *out, uint32_t plen)
{
    frame_put_len(out, plen);
}

/* Every strict prefix of a frame waits for more bytes; the full frame is OK. */
static void test_prefixes(void)
{
    uint8_t f[FRAME_HDR + 5];
    make(f, 5);
    memcpy(f + FRAME_HDR, "HELLO", 5);

    /* every strict prefix needs more bytes, the full frame is OK */
    for (size_t n = 0; n < sizeof f; n++) {
        const uint8_t *p = NULL;
        size_t pl = 0;
        CHECK_INT(frame_peek(f, n, &p, &pl), FRAME_NEED_MORE);
    }
    const uint8_t *p = NULL;
    size_t pl = 0;
    CHECK_INT(frame_peek(f, sizeof f, &p, &pl), FRAME_OK);
    CHECK_INT(pl, 5);
    CHECK(p == f + FRAME_HDR);
    CHECK(memcmp(p, "HELLO", 5) == 0);
}

/* Length 0 is empty; > MAX_FRAME is rejected right after 4 header bytes. */
static void test_limits(void)
{
    uint8_t h[FRAME_HDR];
    const uint8_t *p;
    size_t pl;

    make(h, 0);
    CHECK_INT(frame_peek(h, 4, &p, &pl), FRAME_ERR_EMPTY);

    make(h, MAX_FRAME + 1);                 /* reported from the header alone */
    CHECK_INT(frame_peek(h, 4, &p, &pl), FRAME_ERR_TOO_BIG);

    make(h, 0xFFFFFFFFu);
    CHECK_INT(frame_peek(h, 4, &p, &pl), FRAME_ERR_TOO_BIG);

    make(h, 0x80000000u);
    CHECK_INT(frame_peek(h, 4, &p, &pl), FRAME_ERR_TOO_BIG);

    /* exactly the maximum is fine */
    static uint8_t big[FRAME_HDR + MAX_FRAME];
    make(big, MAX_FRAME);
    CHECK_INT(frame_peek(big, sizeof big - 1, &p, &pl), FRAME_NEED_MORE);
    CHECK_INT(frame_peek(big, sizeof big, &p, &pl), FRAME_OK);
    CHECK_INT(pl, MAX_FRAME);
}

/* Length bytes must be big-endian (most significant byte first). */
static void test_byte_order(void)
{
    uint8_t h[FRAME_HDR];
    frame_put_len(h, 0x00010203u);
    CHECK_INT(h[0], 0x00);
    CHECK_INT(h[1], 0x01);
    CHECK_INT(h[2], 0x02);
    CHECK_INT(h[3], 0x03);
}

/* Three frames glued together are read one by one; then wait for more. */
static void test_stream(void)
{
    /* three frames glued together, consumed one by one */
    uint8_t s[64];
    size_t n = 0;
    const char *msgs[] = { "A", "BCDE", "FGHIJKL" };
    for (int i = 0; i < 3; i++) {
        size_t l = strlen(msgs[i]);
        make(s + n, (uint32_t)l);
        memcpy(s + n + FRAME_HDR, msgs[i], l);
        n += FRAME_HDR + l;
    }
    size_t pos = 0;
    for (int i = 0; i < 3; i++) {
        const uint8_t *p;
        size_t pl;
        CHECK_INT(frame_peek(s + pos, n - pos, &p, &pl), FRAME_OK);
        CHECK_INT(pl, strlen(msgs[i]));
        CHECK(memcmp(p, msgs[i], pl) == 0);
        pos += FRAME_HDR + pl;
    }
    CHECK_INT(pos, n);
    const uint8_t *p;
    size_t pl;
    CHECK_INT(frame_peek(s + pos, n - pos, &p, &pl), FRAME_NEED_MORE);
}

/* Entry point: run all framing tests and print the report. */
int main(void)
{
    test_prefixes();
    test_limits();
    test_byte_order();
    test_stream();
    TEST_REPORT("frame");
}
