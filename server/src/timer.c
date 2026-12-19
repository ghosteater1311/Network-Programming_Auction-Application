#include <limits.h>
#include <stdlib.h>

#include "core.h"

#define TIMER_MAX_PER_RUN 1000      /* bound per timer_run_due() so timers cannot starve the sockets */
#define NO_SLOT UINT32_MAX

enum { SLOT_FREE = 0, SLOT_ACTIVE = 1, SLOT_CANCELLED = 2 };

typedef struct {
    int64_t  when, interval;
    timer_cb cb;
    void    *arg;
    uint64_t order;         /* tie-break so equal deadlines run in the order they were added */
    uint32_t gen;           /* bumped every time the slot is released: makes stale ids harmless */
    uint32_t next_free;
    uint8_t  state;
} slot_t;

static slot_t   *g_slots;
static uint32_t  g_nslots, g_cap;
static uint32_t  g_free_head = NO_SLOT;
static uint32_t *g_heap;                 /* slot indexes, min-heap on (when, order) */
static size_t    g_nheap;
static uint64_t  g_order;
static int64_t (*g_clock)(void) = now_mono_ms;

static int less(uint32_t a, uint32_t b)
{
    const slot_t *x = &g_slots[a], *y = &g_slots[b];
    return x->when < y->when || (x->when == y->when && x->order < y->order);
}

static void heap_push(uint32_t idx)             /* capacity is always >= number of slots */
{
    size_t i = g_nheap++;
    while (i > 0) {
        size_t p = (i - 1) / 2;
        if (!less(idx, g_heap[p]))
            break;
        g_heap[i] = g_heap[p];
        i = p;
    }
    g_heap[i] = idx;
}

static uint32_t heap_pop(void)
{
    uint32_t top = g_heap[0];
    uint32_t last = g_heap[--g_nheap];
    size_t i = 0;
    while (g_nheap > 0) {
        size_t l = 2 * i + 1, r = l + 1, m = l;
        if (l >= g_nheap)
            break;
        if (r < g_nheap && less(g_heap[r], g_heap[l]))
            m = r;
        if (!less(g_heap[m], last))
            break;
        g_heap[i] = g_heap[m];
        i = m;
    }
    if (g_nheap > 0)
        g_heap[i] = last;
    return top;
}

static int grow(void)
{
    uint32_t ncap = g_cap ? g_cap * 2 : 64;
    slot_t *ns = realloc(g_slots, ncap * sizeof *ns);
    if (!ns)
        return -1;
    g_slots = ns;
    uint32_t *nh = realloc(g_heap, ncap * sizeof *nh);
    if (!nh)
        return -1;
    g_heap = nh;
    for (uint32_t i = g_cap; i < ncap; i++) {
        g_slots[i].gen = 1;
        g_slots[i].state = SLOT_FREE;
        g_slots[i].next_free = g_free_head;
        g_free_head = i;
    }
    g_cap = ncap;
    return 0;
}

static void release(uint32_t idx)
{
    slot_t *s = &g_slots[idx];
    s->state = SLOT_FREE;
    s->cb = NULL;
    s->arg = NULL;
    if (++s->gen == 0)
        s->gen = 1;
    s->next_free = g_free_head;
    g_free_head = idx;
}

static timer_id make_id(uint32_t idx)
{
    return ((uint64_t)g_slots[idx].gen << 32) | (uint64_t)(idx + 1);
}

static timer_id add(int64_t delay, int64_t interval, timer_cb cb, void *arg)
{
    if (!cb)
        return 0;
    if (g_free_head == NO_SLOT && grow() < 0)
        return 0;
    if (delay < 0)
        delay = 0;

    uint32_t idx = g_free_head;
    slot_t *s = &g_slots[idx];
    g_free_head = s->next_free;
    s->when = g_clock() + delay;
    s->interval = interval;
    s->cb = cb;
    s->arg = arg;
    s->order = g_order++;
    s->state = SLOT_ACTIVE;
    g_nslots++;
    heap_push(idx);
    return make_id(idx);
}

timer_id timer_add(int64_t delay_ms, timer_cb cb, void *arg)
{
    return add(delay_ms, 0, cb, arg);
}

timer_id timer_add_every(int64_t interval_ms, timer_cb cb, void *arg)
{
    if (interval_ms <= 0)
        return 0;
    return add(interval_ms, interval_ms, cb, arg);
}

int timer_cancel(timer_id id)
{
    uint32_t idx = (uint32_t)(id & 0xffffffffu);
    uint32_t gen = (uint32_t)(id >> 32);
    if (idx == 0 || idx > g_cap)
        return -1;
    slot_t *s = &g_slots[idx - 1];
    if (s->gen != gen || s->state != SLOT_ACTIVE)
        return -1;
    s->state = SLOT_CANCELLED;      /* stays in the heap, dropped when it reaches the top */
    s->cb = NULL;
    s->arg = NULL;
    return 0;
}

static void drop_cancelled_top(void)
{
    while (g_nheap > 0 && g_slots[g_heap[0]].state == SLOT_CANCELLED) {
        release(heap_pop());
        g_nslots--;
    }
}

int64_t timer_next_timeout_ms(void)
{
    drop_cancelled_top();
    if (g_nheap == 0)
        return -1;
    int64_t d = g_slots[g_heap[0]].when - g_clock();
    if (d < 0)
        return 0;
    return d > INT_MAX ? INT_MAX : d;
}

int timer_run_due(void)
{
    int ran = 0;
    int64_t now = g_clock();

    while (ran < TIMER_MAX_PER_RUN) {
        drop_cancelled_top();
        if (g_nheap == 0 || g_slots[g_heap[0]].when > now)
            break;

        uint32_t idx = heap_pop();
        slot_t *s = &g_slots[idx];
        timer_cb cb = s->cb;
        void *arg = s->arg;

        if (s->interval > 0) {                   /* re-arm first: the callback may cancel it */
            s->when += s->interval;
            if (s->when <= now)                  /* far behind: skip missed ticks, no burst */
                s->when = now + s->interval;
            s->order = g_order++;
            heap_push(idx);
        } else {
            release(idx);
            g_nslots--;
        }
        cb(arg);                                 /* g_slots may be reallocated from here on */
        ran++;
    }
    return ran;
}

void timer_shutdown(void)
{
    free(g_slots);
    free(g_heap);
    g_slots = NULL;
    g_heap = NULL;
    g_nslots = g_cap = 0;
    g_nheap = 0;
    g_free_head = NO_SLOT;
}

void timer_set_clock(int64_t (*clock_ms)(void))
{
    g_clock = clock_ms ? clock_ms : now_mono_ms;
}
