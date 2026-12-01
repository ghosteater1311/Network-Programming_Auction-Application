#define _POSIX_C_SOURCE 200809L
#include "../common/common.h"
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <netdb.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

int cli_command(char *line, msg_t *m);

enum { HEARTBEAT_MS = 20000, PING_TIMEOUT_MS = 10000 };

typedef struct {
    int fd, seq, pending, heartbeat;
    char command[MAX_NAME];
    int64_t next_ping, ping_deadline, manual_deadline;
    int64_t server_time, sync_at, ends_at;
    frame_buf_t frames;
} Session;

static int64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int connect_server(const char *host, const char *port)
{
    struct addrinfo hints = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM,
                             .ai_flags = AI_NUMERICSERV};
    struct addrinfo *list;
    int rc = getaddrinfo(host, port, &hints, &list);
    if(rc) 
    { 
        fprintf(stderr, "Address lookup: %s\n", gai_strerror(rc)); 
        return -1; 
    }

    int fd = -1, error = ECONNREFUSED;
    for(struct addrinfo *a = list; a; a = a->ai_next) 
    {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if(fd < 0) 
        { 
            error = errno; 
            continue; 
        }

        struct timeval limit = {.tv_sec = 10};
        if(setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit)) == 0 && connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        error = errno;
        close(fd);
        fd = -1;
    }

    freeaddrinfo(list);
    if(fd < 0) 
    { 
        errno = error; 
        perror("connect"); 
    }
    return fd;
}

static int send_command(Session *s, msg_t *m)
{
    char payload[MAX_FRAME + 1];
    uint8_t wire[MAX_FRAME + 4];
    if(s->seq == INT_MAX) 
    { 
        fputs("Sequence exhausted. Reconnect.\n", stderr); 
        return -1; 
    }

    m->seq = ++s->seq;
    int len = msg_encode(m, payload, sizeof(payload));
    if(len < 0) return -1;
    ssize_t bytes = frame_encode(payload, (size_t)len, wire, sizeof(wire));
    if(bytes < 0) return -1;
    if(send_all(s->fd, wire, (size_t)bytes) < 0) 
    { 
        perror("send"); 
        return -1; 
    }
    return 0;
}

static int64_t milliseconds(const char *s)
{
    if(!s || !*s || s[strspn(s, "0123456789")]) return 0;
    errno = 0;
    intmax_t value = strtoimax(s, NULL, 10);
    return errno || value > INT64_MAX ? 0 : (int64_t)value;
}

static void show_clock(const Session *s)
{
    if(!s->ends_at) 
    { 
        puts("No active item in this room."); 
        return; 
    }

    if(!s->server_time) 
    { 
        puts("Waiting for server time."); 
        return; 
    }

    int64_t left = s->ends_at - s->server_time;
    int64_t elapsed = now_ms() - s->sync_at;
    left = left > elapsed ? left - elapsed : 0;
    printf("Time left: %" PRId64 " s\n", left / 1000 + (left % 1000 != 0));
}

static void display(const msg_t *m)
{
    if(m->kind == MSG_RES) printf("RES %d %d\n", m->seq, m->code);
    else
    {
        struct timespec now;
        struct tm local;
        if(clock_gettime(CLOCK_REALTIME, &now) == 0 && localtime_r(&now.tv_sec, &local))
        {
            printf("[%02d:%02d:%02d.%03ld] ", local.tm_hour, local.tm_min,
                   local.tm_sec, now.tv_nsec / 1000000);
        }
        printf("EVT %s\n", m->name);
    }
    for(int i = 0; i < m->nfields; ++i) 
    {
        printf("  %s=", m->fields[i].key);
        const unsigned char *p = (const unsigned char *)m->fields[i].val;
        for(; *p; ++p) 
        {
            if(*p == '\n') fputs("\\n", stdout);
            else if(*p == '\\') fputs("\\\\", stdout);
            else if(*p < 32 || *p == 127) printf("\\x%02x", (unsigned)*p);
            else putchar(*p);
        }
        putchar('\n');
    }
}

static int received(Session *s, const msg_t *m)
{
    const char *name = m->name;
    if(m->kind == MSG_RES) 
    {
        bool automatic = m->seq == s->heartbeat;
        if(automatic) 
        {
            s->heartbeat = 0;
            name = CMD_PING;
        } 
        else if(m->seq == s->pending) 
        {
            s->pending = 0;
            s->manual_deadline = 0;
            name = s->command;
        } 
        else 
        { 
            fputs("Unexpected response sequence.\n", stderr); 
            return -1; 
        }

        if(!automatic || m->code != RES_OK) display(m);
        if(m->code != RES_OK) return 0;
        if(!strcmp(name, CMD_LOGIN) || !strcmp(name, CMD_PING)) 
        {
            s->server_time = milliseconds(msg_get(m, F_SERVER_TIME));
            s->sync_at = now_ms();
        }
    } 
    else if(m->kind == MSG_EVT) 
    {
        display(m);
        if(!strcmp(name, EVT_SESSION_ENDED)) return -1;
    } 
    else 
    { 
        fputs("Expected a response or an event.\n", stderr); 
        return -1; 
    }

    if(!strcmp(name, CMD_ROOM_JOIN) || !strcmp(name, CMD_ROOM_CREATE) ||
        !strcmp(name, EVT_ITEM_STARTED) || !strcmp(name, EVT_NEW_BID) || !strcmp(name, EVT_TIME_WARNING)) 
    {
        s->ends_at = milliseconds(msg_get(m, F_ENDS_AT));
        if(s->ends_at) show_clock(s);
    } 
    else if(!strcmp(name, CMD_ROOM_LEAVE) || !strcmp(name, CMD_LOGOUT) ||
               !strcmp(name, EVT_KICKED) || !strcmp(name, EVT_ITEM_SOLD) || !strcmp(name, EVT_ITEM_UNSOLD)) 
    {
        s->ends_at = 0;
    }
    return 0;
}

/* 1 = orderly EOF, 0 = keep reading, -1 = failed session. */
static int read_socket(Session *s)
{
    char chunk[8192], payload[MAX_FRAME];
    size_t room = sizeof(s->frames.buf) - s->frames.len;
    size_t cap = room < sizeof(chunk) ? room : sizeof(chunk);
    ssize_t n = recv(s->fd, chunk, cap, 0);
    if(n < 0 && errno == EINTR) return 0;
    if(n < 0) 
    { 
        perror("recv"); 
        return -1; 
    }
    if(n == 0) return s->frames.len ? -1 : 1;
    if(frame_buf_append(&s->frames, chunk, (size_t)n)) return -1;
    for(;;) 
    {
        size_t len;
        frame_status_t status = frame_buf_pop(&s->frames, payload, sizeof(payload), &len);
        if(status == FRAME_NEED_MORE) return 0;
        msg_t m;
        if(status == FRAME_ERROR || msg_decode(payload, len, &m)) 
        {
            fputs("Invalid server frame.\n", stderr);
            return -1;
        }
        if(received(s, &m)) return -1;
    }
}

static int submit(Session *s, char *line)
{
    msg_t m;
    int action = cli_command(line, &m);
    if(action == -1) return 1;
    if(action == 2) show_clock(s);
    if(action != 1) return 0;
    if(send_command(s, &m)) return -1;
    s->pending = m.seq;
    strcpy(s->command, m.name);
    if(!strcmp(m.name, CMD_PING)) 
    {
        s->manual_deadline = now_ms() + PING_TIMEOUT_MS;
        s->next_ping = now_ms() + HEARTBEAT_MS;
    }
    return 0;
}

static int session_loop(int fd)
{
    Session s = {.fd = fd, .next_ping = now_ms() + HEARTBEAT_MS};
    frame_buf_init(&s.frames);
    char input[MAX_FRAME + 1];
    size_t used = 0;
    bool eof = false;
    int64_t drain_until = 0;
    for(;;) 
    {
        int64_t now = now_ms();
        if((s.heartbeat && now >= s.ping_deadline) ||
            (s.manual_deadline && now >= s.manual_deadline)) 
        {
            fputs("No reply to PING within 10 seconds.\n", stderr);
            return -1;
        }
        if(drain_until && now >= drain_until) return 0;
        if(!drain_until && now >= s.next_ping) 
        {
            msg_t ping = {.kind = MSG_CMD, .name = CMD_PING};
            if(send_command(&s, &ping)) return -1;
            s.heartbeat = ping.seq;
            s.ping_deadline = now + PING_TIMEOUT_MS;
            s.next_ping = now + HEARTBEAT_MS;
        }
        if(!s.pending && used) 
        {
            char *lf = memchr(input, '\n', used);
            if(lf || eof) 
            {
                size_t len = lf ? (size_t)(lf - input) : used;
                size_t consumed = len + (lf != NULL);
                if(len && input[len-1] == '\r') --len;
                input[len] = 0;
                int action = submit(&s, input);
                if(action < 0) return -1;
                if(action > 0) 
                { 
                    eof = true; 
                    used = 0; 
                }
                else 
                {
                    used -= consumed;
                    memmove(input, input + consumed, used);
                }
                continue;
            }
            if(used == MAX_FRAME) 
            { 
                fputs("Input line too long.\n", stderr); 
                return -1; 
            }
        }
        if(eof && !used && !s.pending && !drain_until) 
        {
            shutdown(fd, SHUT_WR);
            drain_until = now + 2000;
        }
        struct pollfd fds[] = {{fd, POLLIN, 0}, {-1, POLLIN, 0}};
        if(!s.pending && !eof) fds[1].fd = STDIN_FILENO;
        int64_t due = drain_until ? drain_until : s.next_ping;
        if(s.heartbeat && s.ping_deadline < due) due = s.ping_deadline;
        if(s.manual_deadline && s.manual_deadline < due) due = s.manual_deadline;
        int rc = poll(fds, 2, (int)(due > now ? due - now : 0));
        if(rc < 0 && errno == EINTR) continue;
        if(rc < 0) 
        { 
            perror("poll"); 
            return -1; 
        }
        if(fds[0].revents) 
        {
            int result = read_socket(&s);
            if(result) return result == 1 && drain_until ? 0 : -1;
        }
        if(fds[1].revents) 
        {
            ssize_t n = read(STDIN_FILENO, input + used, MAX_FRAME - used);
            if(n < 0 && errno == EINTR) continue;
            if(n < 0) 
            { 
                perror("stdin"); 
                return -1; 
            }
            if(n == 0) eof = true;
            else 
            {
                if(memchr(input + used, 0, (size_t)n)) 
                { 
                    fputs("Invalid input line.\n", stderr); 
                    return -1; 
                }
                used += (size_t)n;
            }
        }
    }
}

int main(int argc, char **argv)
{
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    const char *port = argc > 2 ? argv[2] : "9000";
    if(argc > 3 || !*port || port[strspn(port, "0123456789")] ||
        strtol(port, NULL, 10) < 1 || strtol(port, NULL, 10) > 65535) 
    {
        fprintf(stderr, "Usage: %s [host [port]]\n", argv[0]);
        return 1;
    }
    bool interactive = isatty(STDIN_FILENO);
    setvbuf(stdout, NULL, _IOLBF, 0);
    for(;;) 
    {
        int fd = connect_server(host, port);
        if(fd >= 0) 
        {
            if(interactive) puts("Connected. Type help for commands or quit to exit.");
            int rc = session_loop(fd);
            close(fd);
            if(!rc) return 0;
            fputs("Connection ended.\n", stderr);
        }
        if(!interactive) return 1;
        fputs("Press Enter to reconnect and log in again, or Ctrl-D to exit.\n", stderr);
        char answer[128];
        ssize_t n = read(STDIN_FILENO, answer, sizeof(answer));
        if(n <= 0) return 1;
    }
}
