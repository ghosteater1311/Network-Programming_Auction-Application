#include <string.h>

#include "check.h"
#include "core.h"

static int64_t g_now;
static int64_t fake_clock(void) { return g_now; }

static int g_log[4096];
static int g_nlog;
static void rec(void *arg) { g_log[g_nlog++] = (int)(intptr_t)arg; }

static void reset(void)
{
    timer_shutdown();
    g_now = 1000;
    g_nlog = 0;
    timer_set_clock(fake_clock);
}

static void advance(int64_t ms)
{
    g_now += ms;
    timer_run_due();
}

static void test_order_and_timeout(void)
{
    reset();
    CHECK_INT(timer_next_timeout_ms(), -1);
    timer_add(30, rec, (void *)3);
    timer_add(10, rec, (void *)1);
    timer_add(20, rec, (void *)2);
    timer_add(20, rec, (void *)22);             /* same deadline: insertion order */
    CHECK_INT(timer_next_timeout_ms(), 10);
    g_now += 4;
    CHECK_INT(timer_next_timeout_ms(), 6);
    CHECK_INT(timer_run_due(), 0);
    advance(6);
    CHECK_INT(g_nlog, 1);
    CHECK_INT(g_log[0], 1);
    advance(10);
    CHECK_INT(g_nlog, 3);
    CHECK_INT(g_log[1], 2);
    CHECK_INT(g_log[2], 22);
    CHECK_INT(timer_next_timeout_ms(), 10);
    advance(1000);                               /* late: still runs once */
    CHECK_INT(g_nlog, 4);
    CHECK_INT(timer_next_timeout_ms(), -1);
    CHECK_INT(timer_run_due(), 0);
}

static void test_zero_and_negative_delay(void)
{
    reset();
    timer_add(0, rec, (void *)1);
    timer_add(-50, rec, (void *)2);
    CHECK_INT(timer_next_timeout_ms(), 0);
    CHECK_INT(timer_run_due(), 2);
    CHECK_INT(g_log[0], 1);
    CHECK_INT(g_log[1], 2);
}

static void test_cancel(void)
{
    reset();
    timer_id a = timer_add(10, rec, (void *)1);
    timer_id b = timer_add(20, rec, (void *)2);
    CHECK(a != 0 && b != 0 && a != b);
    CHECK_INT(timer_cancel(a), 0);
    CHECK_INT(timer_cancel(a), -1);              /* twice */
    CHECK_INT(timer_next_timeout_ms(), 20);      /* cancelled entry on top is skipped */
    advance(100);
    CHECK_INT(g_nlog, 1);
    CHECK_INT(g_log[0], 2);
    CHECK_INT(timer_cancel(b), -1);              /* already fired */
    CHECK_INT(timer_cancel(0), -1);
    CHECK_INT(timer_cancel(0x123456789abcdefULL), -1);
}

static void test_stale_id_after_slot_reuse(void)
{
    reset();
    timer_id a = timer_add(5, rec, (void *)1);
    advance(10);                                 /* a fired, its slot is free again */
    timer_id b = timer_add(5, rec, (void *)2);   /* very likely reuses the slot */
    CHECK(a != b);
    CHECK_INT(timer_cancel(a), -1);              /* must not cancel b */
    advance(10);
    CHECK_INT(g_nlog, 2);
    CHECK_INT(g_log[1], 2);
}

static void test_periodic(void)
{
    reset();
    timer_id p = timer_add_every(10, rec, (void *)7);
    CHECK_INT(timer_add_every(0, rec, NULL), 0);
    CHECK_INT(timer_add_every(-5, rec, NULL), 0);
    for (int i = 0; i < 5; i++)
        advance(10);
    CHECK_INT(g_nlog, 5);
    /* far behind: one run now, no burst of 100 catch-up runs */
    g_nlog = 0;
    advance(1000);
    CHECK_INT(g_nlog, 1);
    CHECK_INT(timer_next_timeout_ms(), 10);
    CHECK_INT(timer_cancel(p), 0);
    advance(100);
    CHECK_INT(g_nlog, 1);
    CHECK_INT(timer_next_timeout_ms(), -1);
}

static timer_id g_self;
static int g_self_runs;
static void self_cancel(void *arg)
{
    (void)arg;
    if (++g_self_runs == 3)
        CHECK_INT(timer_cancel(g_self), 0);
}

static void test_self_cancel(void)
{
    reset();
    g_self_runs = 0;
    g_self = timer_add_every(10, self_cancel, NULL);
    for (int i = 0; i < 10; i++)
        advance(10);
    CHECK_INT(g_self_runs, 3);
    CHECK_INT(timer_next_timeout_ms(), -1);
}

static void add_more(void *arg)
{
    rec(arg);
    if ((intptr_t)arg == 1) {
        timer_add(5, rec, (void *)2);
        timer_add(0, rec, (void *)3);            /* due now: runs in the same call */
    }
}

static void test_callback_adds_timers(void)
{
    reset();
    for (int i = 0; i < 200; i++)                /* force the slot array to grow while running */
        timer_add(1000000, rec, (void *)99);
    timer_add(1, add_more, (void *)1);
    advance(1);
    CHECK_INT(g_nlog, 2);
    CHECK_INT(g_log[0], 1);
    CHECK_INT(g_log[1], 3);
    advance(5);
    CHECK_INT(g_nlog, 3);
    CHECK_INT(g_log[2], 2);
}

static int g_spin;
static void spin(void *arg)
{
    (void)arg;
    g_spin++;
    timer_add(0, spin, NULL);                    /* re-arms itself with no delay, forever */
}

static void test_runaway_is_bounded(void)
{
    reset();
    g_spin = 0;
    timer_add(0, spin, NULL);
    int ran = timer_run_due();
    CHECK(ran > 0 && ran <= 1000);               /* returns instead of looping forever */
    CHECK_INT(timer_next_timeout_ms(), 0);       /* still due: the loop will come back */
}

/* Random add / cancel / advance against a plain list. */
typedef struct { int64_t when; int alive; int order; timer_id id; } ref_t;

static void test_model(void)
{
    enum { N = 400 };
    static ref_t ref[N];
    reset();
    int nref = 0, order = 0;

    for (int iter = 0; iter < 30000; iter++) {
        unsigned op = rnd() % 10;
        if (op < 5 && nref < N) {
            int64_t delay = rnd() % 200;
            ref[nref].when = g_now + delay;
            ref[nref].alive = 1;
            ref[nref].order = order++;
            ref[nref].id = timer_add(delay, rec, (void *)(intptr_t)(nref + 1));
            CHECK(ref[nref].id != 0);
            nref++;
        } else if (op < 7 && nref > 0) {
            int i = (int)(rnd() % (unsigned)nref);
            int rc = timer_cancel(ref[i].id);
            CHECK_INT(rc, ref[i].alive ? 0 : -1);
            ref[i].alive = 0;
        } else {
            int64_t step = rnd() % 60;
            g_now += step;
            g_nlog = 0;
            timer_run_due();
            /* expected: alive timers with when <= now, sorted by (when, order) */
            int expect[N], ne = 0;
            for (;;) {
                int best = -1;
                for (int i = 0; i < nref; i++)
                    if (ref[i].alive && ref[i].when <= g_now &&
                        (best < 0 || ref[i].when < ref[best].when ||
                         (ref[i].when == ref[best].when && ref[i].order < ref[best].order)))
                        best = i;
                if (best < 0)
                    break;
                ref[best].alive = 0;
                expect[ne++] = best + 1;
            }
            CHECK_INT(g_nlog, ne);
            for (int i = 0; i < ne && i < g_nlog; i++)
                CHECK_INT(g_log[i], expect[i]);
        }
        if (nref == N) {                         /* start over once the table is full */
            advance(1000);
            nref = 0;
        }
    }
}

int main(void)
{
    test_order_and_timeout();
    test_zero_and_negative_delay();
    test_cancel();
    test_stale_id_after_slot_reuse();
    test_periodic();
    test_self_cancel();
    test_callback_adds_timers();
    test_runaway_is_bounded();
    test_model();
    timer_shutdown();
    TEST_REPORT("timer");
}
