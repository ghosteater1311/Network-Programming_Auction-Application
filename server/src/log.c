#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "core.h"

#define LINE_MAX_LEN 1024

static int       g_fd = STDERR_FILENO;
static char     *g_path;
static log_level g_min = LOG_INFO;

static int open_append(const char *path)
{
    return open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0640);
}

int log_open(const char *path, log_level min_level)
{
    g_min = min_level;
    if (!path) {
        g_fd = STDERR_FILENO;
        return 0;
    }
    int fd = open_append(path);
    if (fd < 0)
        return -1;
    char *copy = strdup(path);
    if (!copy) {
        close(fd);
        return -1;
    }
    log_close();
    g_fd = fd;
    g_path = copy;
    return 0;
}

void log_reopen(void)
{
    if (!g_path)
        return;
    int fd = open_append(g_path);
    if (fd < 0) {
        log_write(LOG_ERROR, "log_reopen_failed", "errno=%d", errno);   /* keep the old file */
        return;
    }
    close(g_fd);
    g_fd = fd;
    log_write(LOG_INFO, "log_reopened", "path=%s", g_path);
}

void log_close(void)
{
    if (g_path) {
        close(g_fd);
        g_fd = STDERR_FILENO;
        free(g_path);
        g_path = NULL;
    }
}

void log_clean(char *dst, size_t dst_size, const char *src)
{
    if (dst_size == 0)
        return;
    size_t n = 0;
    for (; src && *src && n + 1 < dst_size; src++, n++) {
        unsigned char ch = (unsigned char)*src;
        if (ch == ' ')
            dst[n] = '_';
        else if (ch < 0x21 || ch > 0x7e)
            dst[n] = '?';
        else
            dst[n] = (char)ch;
    }
    dst[n] = '\0';
}

void log_write(log_level lvl, const char *event, const char *fmt, ...)
{
    static const char *const names[] = { "DEBUG", "INFO ", "WARN ", "ERROR" };
    if (lvl < g_min)
        return;

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    time_t secs = ts.tv_sec;
    gmtime_r(&secs, &tm);

    char line[LINE_MAX_LEN];
    int n = snprintf(line, sizeof line, "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ %s %s ",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
                     tm.tm_sec, ts.tv_nsec / 1000000, names[lvl], event);
    if (n < 0 || (size_t)n >= sizeof line - 2)
        return;

    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(line + n, sizeof line - (size_t)n - 1, fmt, ap);
    va_end(ap);
    if (m < 0)
        m = 0;
    size_t len = (size_t)n + (size_t)m;
    if (len > sizeof line - 2)
        len = sizeof line - 2;                       /* truncated: still one clean line */

    for (size_t i = 0; i < len; i++) {               /* a client must never be able to forge a line */
        unsigned char ch = (unsigned char)line[i];
        if (ch < 0x20 || ch == 0x7f)
            line[i] = '?';
    }
    line[len++] = '\n';

    ssize_t w;
    do {
        w = write(g_fd, line, len);                  /* one write per line: O_APPEND keeps lines whole */
    } while (w < 0 && errno == EINTR);
}
