#include <string.h>

#include "buf.h"
#include "check.h"
#include "frame.h"
#include "proto.h"

/* proto_parse needs payload[plen] writable, so tests parse a private copy. */
static int parse_str(msg_t *m, const char *s, uint8_t *scratch)
{
    size_t n = strlen(s);
    memcpy(scratch, s, n);
    return proto_parse(m, scratch, n);
}

static void test_request(void)
{
    uint8_t s[256];
    msg_t m;
    CHECK_INT(parse_str(&m, "BID 17\nitem_id=42\namount=1510000", s), 0);
    CHECK_INT(m.kind, MSG_REQ);
    CHECK_STR(m.name, "BID");
    CHECK_INT(m.seq, 17);
    CHECK_INT(m.has_seq, 1);
    CHECK_INT(m.nf, 2);
    CHECK_STR(msg_get(&m, "item_id"), "42");
    CHECK(msg_get(&m, "nope") == NULL);
    int64_t v;
    CHECK_INT(msg_get_i64(&m, "amount", &v), 0);
    CHECK_INT(v, 1510000);

    CHECK_INT(parse_str(&m, "PING 0", s), 0);       /* no fields at all */
    CHECK_INT(m.nf, 0);
    CHECK_INT(parse_str(&m, "PING 4294967295", s), 0);
    CHECK_INT(m.seq, 4294967295u);
    CHECK_INT(parse_str(&m, "PING 1\n", s), 0);     /* one trailing LF is tolerated */
}

static void test_response_event(void)
{
    uint8_t s[256];
    msg_t m;
    CHECK_INT(parse_str(&m, "RES 17 200\nmsg=ok", s), 0);
    CHECK_INT(m.kind, MSG_RES);
    CHECK_INT(m.seq, 17);
    CHECK_INT(m.code, 200);
    CHECK_STR(msg_get(&m, "msg"), "ok");

    CHECK_INT(parse_str(&m, "EVT NEW_BID\nprice=5\nwho=a", s), 0);
    CHECK_INT(m.kind, MSG_EVT);
    CHECK_STR(m.name, "NEW_BID");
    CHECK_INT(m.nf, 2);
}

static void test_escapes(void)
{
    uint8_t s[256];
    msg_t m;
    CHECK_INT(parse_str(&m, "SAY 1\ntext=a\\nb\\\\c\\n", s), 0);
    CHECK_STR(msg_get(&m, "text"), "a\nb\\c\n");
    CHECK_INT(parse_str(&m, "SAY 1\ntext=", s), 0);      /* empty value is fine */
    CHECK_STR(msg_get(&m, "text"), "");
    CHECK_INT(parse_str(&m, "SAY 1\ntext=a=b=c", s), 0); /* '=' inside a value */
    CHECK_STR(msg_get(&m, "text"), "a=b=c");
    CHECK_INT(parse_str(&m, "SAY 1\ntext=\\x", s), PROTO_E_ESCAPE);
    CHECK_INT(parse_str(&m, "SAY 1\ntext=abc\\", s), PROTO_E_ESCAPE);
    CHECK_INT(parse_str(&m, "SAY 1\ntext=\\\\\\", s), PROTO_E_ESCAPE);
    CHECK_INT(parse_str(&m, "SAY 1\na=\\n\nb=\\\\", s), 0);   /* escapes do not leak across lines */
    CHECK_STR(msg_get(&m, "a"), "\n");
    CHECK_STR(msg_get(&m, "b"), "\\");
}

static void test_errors(void)
{
    static const struct { const char *in; int rc; } bad[] = {
        { "",                    PROTO_E_HEADER },
        { "\n",                  PROTO_E_HEADER },
        { "BID",                 PROTO_E_HEADER },       /* no seq */
        { "BID x",               PROTO_E_HEADER },
        { "BID -1",              PROTO_E_HEADER },
        { "BID 4294967296",      PROTO_E_HEADER },       /* seq > u32 */
        { "BID  1",              PROTO_E_HEADER },       /* double space */
        { "BID 1 ",              PROTO_E_HEADER },       /* trailing space */
        { " BID 1",              PROTO_E_HEADER },
        { "bid 1",               PROTO_E_HEADER },       /* lower case */
        { "BID 1 2",             PROTO_E_HEADER },
        { "RES 1",               PROTO_E_HEADER },
        { "RES 1 99",            PROTO_E_HEADER },       /* code out of range */
        { "RES 1 600",           PROTO_E_HEADER },
        { "RES 1 2000",          PROTO_E_HEADER },
        { "RES 1 20a",           PROTO_E_HEADER },
        { "EVT",                 PROTO_E_HEADER },
        { "EVT a b",             PROTO_E_HEADER },
        { "EVT lower",           PROTO_E_HEADER },
        { "BID 1\n\nx=1",        PROTO_E_FIELD  },       /* empty line */
        { "BID 1\nx=1\n\n",      PROTO_E_FIELD  },
        { "BID 1\nnoequals",     PROTO_E_FIELD  },
        { "BID 1\n=v",           PROTO_E_FIELD  },       /* empty key */
        { "BID 1\nBad=v",        PROTO_E_FIELD  },       /* upper case key */
        { "BID 1\nk y=v",        PROTO_E_FIELD  },
        { "BID 1\nk-y=v",        PROTO_E_FIELD  },
    };
    uint8_t s[256];
    msg_t m;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int rc = parse_str(&m, bad[i].in, s);
        if (rc != bad[i].rc)
            fprintf(stderr, "  case %zu: \"%s\" -> %d (%s), want %d\n", i, bad[i].in,
                    rc, proto_strerror(rc), bad[i].rc);
        CHECK_INT(rc, bad[i].rc);
    }

    /* NUL inside the payload */
    memcpy(s, "BID 1\nk=a\0b", 12);
    CHECK_INT(proto_parse(&m, s, 12), PROTO_E_NUL);

    /* a malformed request still tells the caller its seq (so it can answer 400) */
    CHECK_INT(parse_str(&m, "bad_name 33", s), PROTO_E_HEADER);
    CHECK_INT(m.kind, MSG_REQ);
    CHECK_INT(m.has_seq, 1);
    CHECK_INT(m.seq, 33);
    CHECK_INT(parse_str(&m, "BID 5\nbroken", s), PROTO_E_FIELD);
    CHECK_INT(m.has_seq, 1);
    CHECK_INT(m.seq, 5);
    CHECK_INT(parse_str(&m, "garbage", s), PROTO_E_HEADER);
    CHECK_INT(m.has_seq, 0);
}

static void test_limits(void)
{
    static uint8_t s[4096];
    msg_t m;
    char line[64];
    size_t n;

    /* 32 fields OK, 33 too many */
    for (int fields = 31; fields <= 34; fields++) {
        n = (size_t)sprintf((char *)s, "X 1");
        for (int i = 0; i < fields; i++)
            n += (size_t)sprintf((char *)s + n, "\nk%d=v", i);
        int rc = proto_parse(&m, s, n);
        CHECK_INT(rc, fields <= MSG_MAX_FIELDS ? 0 : PROTO_E_TOO_MANY);
    }

    /* key length: 31 OK, 32 not */
    for (int klen = 30; klen <= 33; klen++) {
        memset(line, 'k', (size_t)klen);
        line[klen] = '\0';
        n = (size_t)sprintf((char *)s, "X 1\n%s=v", line);
        CHECK_INT(proto_parse(&m, s, n), klen < MSG_MAX_KEY ? 0 : PROTO_E_FIELD);
    }

    /* command name: 31 OK, 32 not */
    for (int nlen = 31; nlen <= 32; nlen++) {
        memset(line, 'A', (size_t)nlen);
        line[nlen] = '\0';
        n = (size_t)sprintf((char *)s, "%s 1", line);
        CHECK_INT(proto_parse(&m, s, n), nlen < MSG_MAX_NAME ? 0 : PROTO_E_HEADER);
    }

    /* header longer than the limit */
    memset(s, 'A', 100);
    memcpy(s + 100, " 1", 2);
    CHECK_INT(proto_parse(&m, s, 102), PROTO_E_HEADER);
}

static void test_pointers_remain_valid(void)
{
    uint8_t s[128];
    msg_t m;
    CHECK_INT(parse_str(&m, "LOGIN 2\nusername=alice\npassword=pw\\nx\nflag=1", s), 0);
    CHECK_STR(msg_get(&m, "username"), "alice");
    CHECK_STR(msg_get(&m, "password"), "pw\nx");
    CHECK_STR(msg_get(&m, "flag"), "1");
    int64_t v;
    CHECK_INT(msg_get_i64(&m, "username", &v), -1);     /* not a number */
}

static void test_i64(void)
{
    uint8_t s[128];
    msg_t m;
    int64_t v = 7;
    CHECK_INT(parse_str(&m, "X 1\na=-12\nb=9223372036854775807\nc=9223372036854775808\n"
                            "d=12x\ne=\nf= 5\ng=0", s), 0);
    CHECK_INT(msg_get_i64(&m, "a", &v), 0);  CHECK_INT(v, -12);
    CHECK_INT(msg_get_i64(&m, "b", &v), 0);  CHECK_INT(v, INT64_MAX);
    CHECK_INT(msg_get_i64(&m, "c", &v), -1);            /* overflow */
    CHECK_INT(msg_get_i64(&m, "d", &v), -1);
    CHECK_INT(msg_get_i64(&m, "e", &v), -1);            /* empty */
    CHECK_INT(msg_get_i64(&m, "g", &v), 0);  CHECK_INT(v, 0);
    CHECK_INT(msg_get_i64(&m, "zz", &v), -1);           /* absent */
}

/* ---- writer ------------------------------------------------------------ */

/* Take the first frame out of `b`, parse it into *m (using `scratch`). */
static int read_back(buf_t *b, msg_t *m, uint8_t *scratch)
{
    const uint8_t *p;
    size_t pl;
    if (frame_peek(buf_data(b), b->len, &p, &pl) != FRAME_OK)
        return -100;
    memcpy(scratch, p, pl);
    int rc = proto_parse(m, scratch, pl);
    buf_consume(b, FRAME_HDR + pl);
    return rc;
}

static void test_writer_basic(void)
{
    buf_t out;
    buf_init(&out, 0);
    wr_t w = wr_res(&out, 17, 200);
    wr_kv(&w, "msg", "%s", "Bid accepted");
    wr_kv(&w, "price", "%lld", 1510000LL);
    CHECK_INT(wr_end(&w), 0);

    /* exact wire bytes */
    const char *want = "RES 17 200\nmsg=Bid accepted\nprice=1510000";
    CHECK_INT(out.len, FRAME_HDR + strlen(want));
    CHECK(memcmp(buf_data(&out) + FRAME_HDR, want, strlen(want)) == 0);
    CHECK_INT(buf_data(&out)[3], strlen(want));

    uint8_t s[256];
    msg_t m;
    CHECK_INT(read_back(&out, &m, s), 0);
    CHECK_INT(m.kind, MSG_RES);
    CHECK_INT(m.code, 200);
    CHECK_STR(msg_get(&m, "price"), "1510000");
    CHECK_INT(out.len, 0);

    w = wr_evt(&out, "NEW_BID");
    wr_kv(&w, "who", "%s", "bob");
    CHECK_INT(wr_end(&w), 0);
    CHECK_INT(read_back(&out, &m, s), 0);
    CHECK_INT(m.kind, MSG_EVT);
    CHECK_STR(m.name, "NEW_BID");

    w = wr_cmd(&out, "PING", 9);
    CHECK_INT(wr_end(&w), 0);                       /* header only, no fields */
    CHECK_INT(read_back(&out, &m, s), 0);
    CHECK_INT(m.kind, MSG_REQ);
    CHECK_INT(m.seq, 9);
    buf_free(&out);
}

static void test_writer_rejects(void)
{
    buf_t out;
    buf_init(&out, 0);
    buf_append(&out, "KEEP", 4);                    /* earlier data must survive rollbacks */

    wr_t w = wr_res(&out, 1, 99);                   CHECK_INT(wr_end(&w), -1);
    w = wr_res(&out, 1, 600);                       CHECK_INT(wr_end(&w), -1);
    w = wr_evt(&out, "lower");                      CHECK_INT(wr_end(&w), -1);
    w = wr_evt(&out, "");                           CHECK_INT(wr_end(&w), -1);
    w = wr_cmd(&out, "RES", 1);                     CHECK_INT(wr_end(&w), -1);
    w = wr_cmd(&out, "has space", 1);               CHECK_INT(wr_end(&w), -1);
    w = wr_res(&out, 1, 200);
    wr_kv(&w, "Bad-Key", "%d", 1);                  CHECK_INT(wr_end(&w), -1);
    w = wr_res(&out, 1, 200);
    wr_kv_n(&w, "k", "a\0b", 3);                    CHECK_INT(wr_end(&w), -1);   /* NUL */

    char big[1100];
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    w = wr_res(&out, 1, 200);
    wr_kv(&w, "k", "%s", big);                      CHECK_INT(wr_end(&w), -1);   /* > 1023 via wr_kv */

    CHECK_INT(out.len, 4);
    CHECK(memcmp(buf_data(&out), "KEEP", 4) == 0);
    buf_free(&out);
}

static void test_writer_size_limit(void)
{
    static char val[FRAME_MAX_PAYLOAD];
    memset(val, 'v', sizeof val);
    buf_t out;
    buf_init(&out, 0);
    buf_append(&out, "KEEP", 4);

    /* too big: rolled back completely */
    wr_t w = wr_res(&out, 1, 200);
    wr_kv_n(&w, "k", val, sizeof val);
    CHECK_INT(wr_end(&w), -1);
    CHECK_INT(out.len, 4);

    /* exactly at the limit: "RES 1 200\nk=" is 12 bytes */
    size_t room = FRAME_MAX_PAYLOAD - strlen("RES 1 200\nk=");
    w = wr_res(&out, 1, 200);
    wr_kv_n(&w, "k", val, room);
    CHECK_INT(wr_end(&w), 0);
    CHECK_INT(out.len, 4 + FRAME_HDR + FRAME_MAX_PAYLOAD);
    w = wr_res(&out, 1, 200);
    wr_kv_n(&w, "k", val, room + 1);
    CHECK_INT(wr_end(&w), -1);
    CHECK_INT(out.len, 4 + FRAME_HDR + FRAME_MAX_PAYLOAD);

    buf_consume(&out, 4);
    static uint8_t s[FRAME_MAX_PAYLOAD + 1];
    msg_t m;
    CHECK_INT(read_back(&out, &m, s), 0);
    CHECK_INT(strlen(msg_get(&m, "k")), room);
    buf_free(&out);

    /* destination buffer with a hard cap: write fails cleanly, nothing is left behind */
    buf_init(&out, 100);
    w = wr_res(&out, 1, 200);
    wr_kv_n(&w, "k", val, 200);
    CHECK_INT(wr_end(&w), -1);
    CHECK_INT(out.len, 0);
    buf_free(&out);
}

static void random_value(char *v, size_t *n)
{
    static const char alpha[] = "ab =\\\nxyz\t0123\xc3\xa1\xe1\xbb\x87";   /* includes UTF-8 */
    size_t len = rnd() % 200;
    for (size_t i = 0; i < len; i++)
        v[i] = alpha[rnd() % (sizeof alpha - 1)];
    *n = len;
}

static void test_roundtrip(void)
{
    buf_t out;
    buf_init(&out, 0);
    for (int iter = 0; iter < 3000; iter++) {
        char vals[6][256];
        size_t lens[6];
        int nf = (int)(rnd() % 7);
        wr_t w = wr_res(&out, rnd(), 200 + (int)(rnd() % 300));
        for (int i = 0; i < nf; i++) {
            char key[16];
            sprintf(key, "key_%d", i);
            random_value(vals[i], &lens[i]);
            wr_kv_n(&w, key, vals[i], lens[i]);
        }
        CHECK_INT(wr_end(&w), 0);

        /* feed the bytes to the parser one frame at a time */
        uint8_t s[FRAME_MAX_PAYLOAD + 1];
        msg_t m;
        CHECK_INT(read_back(&out, &m, s), 0);
        CHECK_INT(m.nf, nf);
        for (int i = 0; i < nf; i++) {
            char key[16];
            sprintf(key, "key_%d", i);
            const char *got = msg_get(&m, key);
            CHECK(got != NULL);
            if (got) {
                CHECK_INT(strlen(got), lens[i]);
                CHECK(memcmp(got, vals[i], lens[i]) == 0);
            }
        }
        CHECK_INT(out.len, 0);
    }
    buf_free(&out);
}

/* Random bytes and mutated valid messages must never crash (run under ASan/UBSan). */
static void test_fuzz(void)
{
    static uint8_t s[FRAME_MAX_PAYLOAD + 1];
    msg_t m;
    int ok = 0, bad = 0;

    for (int iter = 0; iter < 200000; iter++) {
        size_t n = 1 + rnd() % 120;
        for (size_t i = 0; i < n; i++)
            s[i] = (uint8_t)rnd();
        if (proto_parse(&m, s, n) == 0) ok++; else bad++;
    }

    static const char *seeds[] = {
        "BID 17\nitem_id=42\namount=1510000",
        "RES 3 200\nmsg=a\\nb\\\\c",
        "EVT NEW_BID\nprice=5\nwho=bob",
        "LOGIN 1\nusername=alice\npassword=secret",
    };
    for (int iter = 0; iter < 200000; iter++) {
        const char *seed = seeds[rnd() % 4];
        size_t n = strlen(seed);
        memcpy(s, seed, n);
        int muts = 1 + (int)(rnd() % 3);
        for (int k = 0; k < muts; k++) {
            static const uint8_t pick[] = { '\n', '=', '\\', ' ', 0, 'A', 'z', '9', '\r' };
            size_t pos = rnd() % n;
            s[pos] = (rnd() & 1) ? pick[rnd() % sizeof pick] : (uint8_t)rnd();
        }
        size_t len = (rnd() % 8 == 0) ? 1 + rnd() % n : n;      /* sometimes truncate */
        if (proto_parse(&m, s, len) == 0) ok++; else bad++;
        for (int i = 0; i < m.nf; i++)                          /* pointers must be inside the buffer */
            CHECK(m.f[i].k >= (char *)s && m.f[i].v <= (char *)s + len);
    }
    CHECK(ok > 0 && bad > 0);
    printf("  fuzz: %d accepted, %d rejected, no crash\n", ok, bad);
}

int main(void)
{
    test_request();
    test_response_event();
    test_escapes();
    test_errors();
    test_limits();
    test_pointers_remain_valid();
    test_i64();
    test_writer_basic();
    test_writer_rejects();
    test_writer_size_limit();
    test_roundtrip();
    test_fuzz();
    TEST_REPORT("proto");
}
