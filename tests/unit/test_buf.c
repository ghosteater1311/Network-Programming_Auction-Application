/* =========================================================================
 * test_buf.c — Unit tests for the growable byte buffer in common/common.c
 *
 * Tests: basic append/consume, max-size limits, buf_tail/buf_commit reserve
 *        behavior, and a random model test checked against a plain array.
 * Output: pass/fail check counts printed by TEST_REPORT("buf").
 * ========================================================================= */

#include <string.h>

#include "common.h"
#include "check.h"

/* Basic append, consume (including clamping), and free reset. */
static void test_basic(void)
{
    buf_t b;
    buf_init(&b, 0);
    CHECK(buf_data(&b) == NULL);
    CHECK_INT(buf_append(&b, "hello", 5), 0);
    CHECK_INT(buf_append(&b, " world", 6), 0);
    CHECK_INT(b.len, 11);
    CHECK(memcmp(buf_data(&b), "hello world", 11) == 0);
    buf_consume(&b, 6);
    CHECK_INT(b.len, 5);
    CHECK(memcmp(buf_data(&b), "world", 5) == 0);
    buf_consume(&b, 100);               /* clamped */
    CHECK_INT(b.len, 0);
    CHECK_INT(b.off, 0);
    CHECK_INT(buf_append(&b, "", 0), 0);
    buf_free(&b);
    CHECK(b.data == NULL);
}

/* Appends past the max limit fail without changing the buffer; space returns after consume. */
static void test_max(void)
{
    buf_t b;
    buf_init(&b, 10);
    CHECK_INT(buf_append(&b, "12345678", 8), 0);
    CHECK_INT(buf_append(&b, "abc", 3), -1);        /* would be 11 */
    CHECK_INT(b.len, 8);                            /* unchanged */
    CHECK(memcmp(buf_data(&b), "12345678", 8) == 0);
    CHECK_INT(buf_append(&b, "ab", 2), 0);          /* exactly 10 */
    CHECK_INT(buf_append(&b, "x", 1), -1);
    buf_consume(&b, 4);
    CHECK_INT(buf_append(&b, "wxyz", 4), 0);        /* room again after consume */
    CHECK(memcmp(buf_data(&b), "5678abwxyz", 10) == 0);
    buf_free(&b);
}

/* Reserving tail space, committing partial bytes, and hitting the max limit. */
static void test_tail(void)
{
    buf_t b;
    size_t got;
    buf_init(&b, 100);
    uint8_t *t = buf_tail(&b, 64, &got);
    CHECK(t != NULL);
    CHECK_INT(got, 64);
    memset(t, 'a', 40);
    buf_commit(&b, 40);
    CHECK_INT(b.len, 40);

    t = buf_tail(&b, 1000, &got);                   /* limited by max */
    CHECK(t != NULL);
    CHECK_INT(got, 60);
    memset(t, 'b', 60);
    buf_commit(&b, 60);
    CHECK_INT(b.len, 100);

    t = buf_tail(&b, 1, &got);                      /* full */
    CHECK(t == NULL);
    CHECK_INT(got, 0);
    buf_free(&b);
}

/* Random operations checked against a plain array. */
static void test_model(void)
{
    enum { MAXB = 5000 };
    static uint8_t ref[MAXB];
    size_t rlen = 0;
    buf_t b;
    buf_init(&b, MAXB);

    for (int iter = 0; iter < 20000; iter++) {
        unsigned op = rnd() % 3;
        if (op == 0) {
            size_t n = rnd() % 700;
            uint8_t tmp[700];
            for (size_t i = 0; i < n; i++)
                tmp[i] = (uint8_t)rnd();
            int rc = buf_append(&b, tmp, n);
            if (rlen + n > MAXB) {
                CHECK_INT(rc, -1);
            } else {
                CHECK_INT(rc, 0);
                memcpy(ref + rlen, tmp, n);
                rlen += n;
            }
        } else if (op == 1) {
            size_t n = rnd() % 900;
            buf_consume(&b, n);
            if (n > rlen)
                n = rlen;
            memmove(ref, ref + n, rlen - n);
            rlen -= n;
        } else {
            size_t want = rnd() % 600, got;
            uint8_t *t = buf_tail(&b, want, &got);
            size_t n = got ? rnd() % (got + 1) : 0;
            for (size_t i = 0; i < n; i++) {
                t[i] = (uint8_t)rnd();
                ref[rlen + i] = t[i];
            }
            if (got)
                buf_commit(&b, n);
            rlen += n;
        }
        if (b.len != rlen || (rlen && memcmp(buf_data(&b), ref, rlen) != 0)) {
            CHECK(0 && "model mismatch");
            break;
        }
    }
    buf_free(&b);
}

/* Entry point: run all buffer tests and print the report. */
int main(void)
{
    test_basic();
    test_max();
    test_tail();
    test_model();
    TEST_REPORT("buf");
}
