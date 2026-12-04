/* check.h - tiny assertion helper for the unit tests. */
#ifndef CHECK_H
#define CHECK_H

#include <stdio.h>
#include <stdlib.h>

static int g_checks, g_fails;

#define CHECK(cond) do {                                                    \
        g_checks++;                                                         \
        if (!(cond)) {                                                      \
            g_fails++;                                                      \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

#define CHECK_INT(a, b) do {                                                \
        long long a_ = (long long)(a), b_ = (long long)(b);                 \
        g_checks++;                                                         \
        if (a_ != b_) {                                                     \
            g_fails++;                                                      \
            fprintf(stderr, "  FAIL %s:%d: %s == %s  (%lld vs %lld)\n",     \
                    __FILE__, __LINE__, #a, #b, a_, b_);                    \
        }                                                                   \
    } while (0)

#define CHECK_STR(a, b) do {                                                \
        const char *a_ = (a), *b_ = (b);                                    \
        g_checks++;                                                         \
        if (!a_ || !b_ || strcmp(a_, b_) != 0) {                            \
            g_fails++;                                                      \
            fprintf(stderr, "  FAIL %s:%d: %s == %s  (\"%s\" vs \"%s\")\n", \
                    __FILE__, __LINE__, #a, #b, a_ ? a_ : "(null)",         \
                    b_ ? b_ : "(null)");                                    \
        }                                                                   \
    } while (0)

#define TEST_REPORT(name) do {                                              \
        printf("%-12s %d checks, %d failed\n", name, g_checks, g_fails);    \
        return g_fails ? 1 : 0;                                             \
    } while (0)

/* Small deterministic PRNG so failures are reproducible. */
static unsigned long long g_rng = 0x9e3779b97f4a7c15ULL;
static inline unsigned rnd(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return (unsigned)(g_rng >> 16);
}

#endif /* CHECK_H */
