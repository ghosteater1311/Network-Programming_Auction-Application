/* session.c - one session per account, plus the two timeout rules:
 *   - a logged-in client that sends nothing for heartbeat_timeout_ms is closed;
 *   - a connection that has not logged in within login_deadline_ms is closed.
 * Any valid frame counts as activity, so PING is just the cheapest one. */
#include <string.h>
#include <sys/random.h>

#include "internal.h"

static int g_hb_timeout = DEFAULT_HEARTBEAT_TIMEOUT_MS;
static int g_login_deadline = DEFAULT_LOGIN_DEADLINE_MS;

const char *session_end_str(session_end_reason r)
{
    switch (r) {
    case END_LOGOUT:     return "logout";
    case END_DISCONNECT: return "disconnect";
    case END_TIMEOUT:    return "timeout";
    case END_SHUTDOWN:   return "shutdown";
    }
    return "unknown";
}

static int make_token(char out[33])
{
    uint8_t raw[16];
    size_t got = 0;
    while (got < sizeof raw) {
        ssize_t n = getrandom(raw + got, sizeof raw - got, 0);
        if (n < 0)
            return -1;
        got += (size_t)n;
    }
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof raw; i++) {
        out[2 * i] = hex[raw[i] >> 4];
        out[2 * i + 1] = hex[raw[i] & 15];
    }
    out[32] = '\0';
    return 0;
}

int session_create(client_t *c, int64_t user_id, const char *username, int *err)
{
    int dummy;
    if (!err)
        err = &dummy;

    if (c->closing || user_id <= 0 || !username || !*username || strlen(username) > MAX_USERNAME) {
        *err = SESS_E_INVALID;
        return -1;
    }
    if (c->user_id != 0) {
        *err = SESS_E_ALREADY;
        return -1;
    }
    if (client_by_user(user_id)) {               /* the account is in use: refuse the newcomer */
        *err = SESS_E_DUPLICATE;
        return -1;
    }
    char token[33];
    if (make_token(token) < 0) {
        *err = SESS_E_INTERNAL;
        return -1;
    }

    c->user_id = user_id;
    strcpy(c->username, username);
    strcpy(c->token, token);                     /* the token itself is never logged */
    char u[MAX_USERNAME + 1];
    log_clean(u, sizeof u, username);
    LOG_I("session_start", "cid=%llu user_id=%lld user=%s", (unsigned long long)c->id, (long long)user_id, u);
    return 0;
}

void session_end(client_t *c, session_end_reason why)
{
    if (c->user_id == 0)
        return;
    char u[MAX_USERNAME + 1];
    log_clean(u, sizeof u, c->username);
    LOG_I("session_end", "cid=%llu user_id=%lld user=%s reason=%s room=%lld", (unsigned long long)c->id,
          (long long)c->user_id, u, session_end_str(why), (long long)c->room_id);

    if (g_hooks && g_hooks->on_session_end)
        g_hooks->on_session_end(c, why);         /* user_id and room_id are still valid here */

    c->user_id = 0;
    c->username[0] = '\0';
    c->token[0] = '\0';
    c->room_id = 0;
    c->unauth_since_ms = now_mono_ms();          /* a fresh login deadline starts after LOGOUT */
}

static void sweep_one(client_t *c, void *arg)
{
    int64_t now = *(int64_t *)arg;
    if (c->user_id != 0) {
        if (now - c->last_activity_ms >= g_hb_timeout) {
            LOG_W("heartbeat_timeout", "cid=%llu idle_ms=%lld", (unsigned long long)c->id,
                  (long long)(now - c->last_activity_ms));
            client_close(c, CLOSE_HEARTBEAT);
        }
    } else if (now - c->unauth_since_ms >= g_login_deadline) {
        LOG_W("login_deadline", "cid=%llu peer=%s waited_ms=%lld", (unsigned long long)c->id, c->peer,
              (long long)(now - c->unauth_since_ms));
        client_close(c, CLOSE_LOGIN_DEADLINE);
    }
}

static void sweep(void *arg)
{
    (void)arg;
    int64_t now = now_mono_ms();
    clients_foreach(sweep_one, &now);
}

void session_start_sweeper(const core_config_t *cfg)
{
    g_hb_timeout = cfg->heartbeat_timeout_ms > 0 ? cfg->heartbeat_timeout_ms : DEFAULT_HEARTBEAT_TIMEOUT_MS;
    g_login_deadline = cfg->login_deadline_ms > 0 ? cfg->login_deadline_ms : DEFAULT_LOGIN_DEADLINE_MS;
    int every = cfg->sweep_ms > 0 ? cfg->sweep_ms : DEFAULT_SWEEP_MS;
    if (timer_add_every(every, sweep, NULL) == 0)
        LOG_E("sweeper_failed", "every_ms=%d", every);
    LOG_I("timeouts", "heartbeat_ms=%d login_deadline_ms=%d sweep_ms=%d", g_hb_timeout, g_login_deadline, every);
}
