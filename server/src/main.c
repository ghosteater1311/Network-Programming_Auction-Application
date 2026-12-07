#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core.h"

static void usage(const char *argv0)
{
    fprintf(stderr,
        "usage: %s [options]\n"
        "  --port N               listen port (default 9000)\n"
        "  --db PATH              database file (default auction.db)\n"
        "  --log PATH             log file, appended (default: stderr)\n"
        "  --log-level LEVEL      debug | info | warn | error (default info)\n"
        "testing only:\n"
        "  --heartbeat-timeout-ms N   --login-deadline-ms N   --sweep-ms N\n",
        argv0);
}

static int parse_int(const char *s, int lo, int hi, int *out)
{
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno || *end || end == s || v < lo || v > hi)
        return -1;
    *out = (int)v;
    return 0;
}

int main(int argc, char **argv)
{
    core_config_t cfg = { .port = 9000, .db_path = "auction.db", .log_min = LOG_INFO };

    int i = 1;
    while (i < argc) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(argv[0]);
            return 0;
        }
        if (!v) {
            fprintf(stderr, "missing value for %s\n", a);
            usage(argv[0]);
            return 2;
        }
        int ok = 1;
        if (strcmp(a, "--port") == 0)                       ok = parse_int(v, 1, 65535, &cfg.port) == 0;
        else if (strcmp(a, "--db") == 0)                    cfg.db_path = v;
        else if (strcmp(a, "--log") == 0)                   cfg.log_path = v;
        else if (strcmp(a, "--heartbeat-timeout-ms") == 0)  ok = parse_int(v, 1, INT_MAX, &cfg.heartbeat_timeout_ms) == 0;
        else if (strcmp(a, "--login-deadline-ms") == 0)     ok = parse_int(v, 1, INT_MAX, &cfg.login_deadline_ms) == 0;
        else if (strcmp(a, "--sweep-ms") == 0)              ok = parse_int(v, 1, INT_MAX, &cfg.sweep_ms) == 0;
        else if (strcmp(a, "--log-level") == 0) {
            if (strcmp(v, "debug") == 0)      cfg.log_min = LOG_DEBUG;
            else if (strcmp(v, "info") == 0)  cfg.log_min = LOG_INFO;
            else if (strcmp(v, "warn") == 0)  cfg.log_min = LOG_WARN;
            else if (strcmp(v, "error") == 0) cfg.log_min = LOG_ERROR;
            else ok = 0;
        } else {
            fprintf(stderr, "unknown option %s\n", a);
            usage(argv[0]);
            return 2;
        }
        if (!ok) {
            fprintf(stderr, "bad value for %s: %s\n", a, v);
            return 2;
        }
        i += 2;
    }
    return core_run(&cfg);
}
