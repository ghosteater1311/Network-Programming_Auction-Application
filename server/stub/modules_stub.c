/* modules_stub.c - stand-in for member B's modules so the core can be run and
 * tested on its own. It is NOT the real application: no database, no real
 * authentication. Replace this file (see the Makefile) with B's modules; the
 * three things B must provide are modules_init(), modules_register() and
 * modules_hooks, exactly as declared at the end of core.h.
 *
 * Commands (all deliberately tiny):
 *   LOGIN username=<name> password=<anything but "wrong">   -> 200 token / 403 / 409
 *   LOGOUT                       (login)                    -> 200
 *   WHOAMI                       (login)                    -> 200 user_id, username, room
 *   ROOM_JOIN room=<n>           (login)                    -> 200, EVT USER_JOINED to the room
 *   BID amount=<n>               (login + room)             -> 200, EVT NEW_BID to the room
 *   ECHO text=<s>                                           -> 200 text, again (same twice)
 *   NOREPLY                                                 -> handler forgets to answer (core says 500)
 *   KICKME                                                  -> asks the core to close the connection
 */
#include <string.h>

#include "core.h"

#define MAX_STUB_USERS 256
static char g_users[MAX_STUB_USERS][MAX_USERNAME + 1];

static int64_t user_id_for(const char *name)       /* stable id per name, 1.. */
{
    for (int i = 0; i < MAX_STUB_USERS; i++) {
        if (g_users[i][0] == '\0') {
            strcpy(g_users[i], name);
            return i + 1;
        }
        if (strcmp(g_users[i], name) == 0)
            return i + 1;
    }
    return -1;
}

static void cmd_login(client_t *c, const msg_view_t *req)
{
    const char *name = msg_view_get(req, F_USERNAME);
    const char *pass = msg_view_get(req, F_PASSWORD);
    if (!name || !pass || !*name || strlen(name) > MAX_USERNAME) {
        reply_err(c, req, 400, "missing_fields");
        return;
    }
    if (strcmp(pass, "wrong") == 0) {
        reply_err(c, req, 403, "bad_credentials");
        return;
    }
    int64_t uid = user_id_for(name);
    int err = 0;
    if (uid < 0 || session_create(c, uid, name, &err) < 0) {
        reply_err(c, req, err == SESS_E_DUPLICATE || err == SESS_E_ALREADY ? 409 : 500,
                  err == SESS_E_DUPLICATE ? "already_logged_in" : err == SESS_E_ALREADY ? "session_exists"
                                                                                         : "internal_error");
        return;
    }
    wr_t w = reply_begin(c, req, 200);
    wr_kv(&w, "user_id", "%lld", (long long)c->user_id);
    wr_kv(&w, F_TOKEN, "%s", c->token);
    reply_end(c, &w);
}

static void cmd_logout(client_t *c, const msg_view_t *req)
{
    session_end(c, END_LOGOUT);
    reply_ok(c, req);
}

static void cmd_whoami(client_t *c, const msg_view_t *req)
{
    wr_t w = reply_begin(c, req, 200);
    wr_kv(&w, "user_id", "%lld", (long long)c->user_id);
    wr_kv(&w, F_USERNAME, "%s", c->username);
    wr_kv(&w, "room", "%lld", (long long)c->room_id);
    reply_end(c, &w);
}

static void cmd_room_join(client_t *c, const msg_view_t *req)
{
    int64_t room;
    if (msg_view_get_i64(req, "room", &room) < 0 || room <= 0) {
        reply_err(c, req, 400, "bad_room");
        return;
    }
    client_set_room(c, room);
    buf_t ev;
    buf_init(&ev, 0);
    wr_t w = wr_evt(&ev, EVT_USER_JOINED);
    wr_kv(&w, F_USER, "%s", c->username);
    wr_kv(&w, "room", "%lld", (long long)room);
    if (wr_end(&w) == 0)
        evt_send_room(room, &ev, c->id);
    buf_free(&ev);
    reply_ok(c, req);
}

static void cmd_bid(client_t *c, const msg_view_t *req)
{
    int64_t amount;
    if (msg_view_get_i64(req, F_AMOUNT, &amount) < 0 || amount <= 0) {
        reply_err(c, req, 400, "bad_amount");
        return;
    }
    buf_t ev;
    buf_init(&ev, 0);
    wr_t w = wr_evt(&ev, EVT_NEW_BID);
    wr_kv(&w, F_USER, "%s", c->username);
    wr_kv(&w, F_AMOUNT, "%lld", (long long)amount);
    if (wr_end(&w) == 0)
        evt_send_room(c->room_id, &ev, 0);       /* everyone in the room, the bidder included */
    buf_free(&ev);
    wr_t r = reply_begin(c, req, 200);
    wr_kv(&r, "amount", "%lld", (long long)amount);
    reply_end(c, &r);
}

static void cmd_echo(client_t *c, const msg_view_t *req)
{
    const char *t = msg_view_get(req, "text");
    if (!t) {
        reply_err(c, req, 400, "missing_text");
        return;
    }
    wr_t w = reply_begin(c, req, 200);
    wr_kv_n(&w, "text", t, strlen(t));
    wr_kv_n(&w, "again", t, strlen(t));          /* twice, so a big request can overflow the reply */
    reply_end(c, &w);
}

static void cmd_noreply(client_t *c, const msg_view_t *req) { (void)c; (void)req; }

static void cmd_kickme(client_t *c, const msg_view_t *req)
{
    reply_ok(c, req);
    client_close(c, CLOSE_REQUESTED);
}

int modules_init(const char *db_path)
{
    (void)db_path;
    memset(g_users, 0, sizeof g_users);
    return 0;
}

void modules_register(void)
{
    dispatch_register(CMD_LOGIN, 0, cmd_login);
    dispatch_register(CMD_LOGOUT, CMD_NEEDS_LOGIN, cmd_logout);
    dispatch_register("WHOAMI", CMD_NEEDS_LOGIN, cmd_whoami);
    dispatch_register(CMD_ROOM_JOIN, CMD_NEEDS_LOGIN, cmd_room_join);
    dispatch_register(CMD_BID, CMD_NEEDS_LOGIN | CMD_NEEDS_ROOM, cmd_bid);
    dispatch_register("ECHO", 0, cmd_echo);
    dispatch_register("NOREPLY", 0, cmd_noreply);
    dispatch_register("KICKME", 0, cmd_kickme);
}

static void stub_session_end(client_t *c, session_end_reason why)
{
    LOG_I("stub_session_end", "cid=%llu user_id=%lld room=%lld reason=%s", (unsigned long long)c->id,
          (long long)c->user_id, (long long)c->room_id, session_end_str(why));
}

static void stub_shutdown(void) { LOG_I("stub_shutdown", "ok=1"); }

const core_hooks_t modules_hooks = {
    .on_session_end = stub_session_end,
    .on_client_close = NULL,
    .on_shutdown = stub_shutdown,
};
